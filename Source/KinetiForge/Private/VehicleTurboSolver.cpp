// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleTurboSolver.h"
#include "VehicleDrivetrainStructs.h"

#include <cmath>

void FVehicleEngineTurboConfig::PostSerialize(const FArchive& Ar)
{
	if (!Ar.IsLoading()) return;
	if (SpoolStartRPM_DEPRECATED >= 0.f) BoostStartRPM = SpoolStartRPM_DEPRECATED;
	if (PressureBuildDuration_DEPRECATED >= 0.f) PressureResponseTime = PressureBuildDuration_DEPRECATED;
	SpoolStartRPM_DEPRECATED = PressureBuildDuration_DEPRECATED = -1.f;
}

void FVehicleEngineTurboConfig::BakePressureCurve()
{
	check(IsInGameThread());
	const FRichCurve* Curve = PressureCurve.GetRichCurveConst();
	BakedPressureCurve.Reset();
	if (!Curve || Curve->GetNumKeys() == 0) return;

	FRichCurve NormalizedCurve = *Curve;
	NormalizedCurve.UpdateOrAddKey(0.f, 0.f, false, 0.f);
	NormalizedCurve.UpdateOrAddKey(1.f, 1.f, false, 0.f);
	BakedPressureCurve.Emplace(NormalizedCurve, FVector2f(0.f, 1.f));
}

namespace VehicleTurbo
{
namespace
{
	constexpr float MaxSubstepSeconds = 0.001f;
	constexpr double FractionRemainingAfter95Percent = 0.05;

	float UpdateAntiLagRequest(const FVehicleEngineTurboConfig& Config, const FVehicleEngineSimState& Engine,
		FVehicleTurboAntiLagState& State, float Rotor, float RPM, float DeltaTime, bool& bCutDrive)
	{
		const float Ratio = FMath::IsFinite(Config.AntiLagTargetPressureRatio)
			? FMath::Clamp(Config.AntiLagTargetPressureRatio, 0.f, 1.f) : 0.f;
		const float Duration = Config.AntiLagMaxDuration;
		const float MinRPM = FMath::IsFinite(Config.AntiLagMinRPM)
			? FMath::Clamp(Config.AntiLagMinRPM, 0.f, 100000.f) : 2000.f;
		if (!Config.bEnableAntiLag || Ratio <= SMALL_NUMBER || !FMath::IsFinite(Duration) || Duration <= 0.f
			|| Engine.OperationMode != EVehicleEngineOperationMode::On || RPM <= MinRPM)
		{
			State = {};
			return 0.f;
		}

		const float ArmingPedal = FMath::IsFinite(Config.AntiLagArmingThrottle)
			? FMath::Clamp(Config.AntiLagArmingThrottle, 0.f, 1.f) : 1.f;
		if (Engine.bSpark && Engine.bFuelInjection && Engine.RawThrottleInput >= ArmingPedal)
		{
			State = {};
			State.bArmed = true;
			return 0.f;
		}

		const float ActivationPedal = FMath::IsFinite(Config.AntiLagActivationThrottle)
			? FMath::Clamp(Config.AntiLagActivationThrottle, 0.f, ArmingPedal) : 0.f;
		// A shift or limiter spark cut can use the exhaust drive while cylinder torque is cut.
		bCutDrive = Engine.RawThrottleInput > ActivationPedal && !Engine.bSpark && Engine.bFuelInjection;
		if (Engine.RawThrottleInput > ActivationPedal && !bCutDrive)
		{
			// A gradual lift can stay armed here. Reapplying pedal interrupts an active hold.
			State.TimeRemaining = 0.f;
			return 0.f;
		}

		if (State.bArmed)
		{
			State.bArmed = false;
			State.TimeRemaining = Duration;
			State.RotorAtActivation = Rotor;
		}
		const float Remaining = FMath::Min(State.TimeRemaining, Duration);
		State.TimeRemaining = FMath::Max(0.f, Remaining - DeltaTime);
		return Remaining > 0.f ? Ratio : 0.f;
	}

	float ResponseFraction(float Duration, float DeltaTime)
	{
		if (Duration <= 0.f) return 1.f;
		return static_cast<float>(-std::expm1(std::log(FractionRemainingAfter95Percent) * DeltaTime / Duration));
	}

	float StartRPM(const FVehicleEngineTurboConfig& Config)
	{
		// Inverted thresholds fall back to the original V1.5 ramp from zero.
		return Config.BoostStartRPM < Config.FullBoostRPM ? FMath::Max(0.f, Config.BoostStartRPM) : 0.f;
	}

	// Squared shaft speed tracks drive. Only the portion above onset contributes to boost.
	float BoostFraction(const FVehicleEngineTurboConfig& Config, float Drive)
	{
		const float Onset = StartRPM(Config) / Config.FullBoostRPM;
		return FMath::Clamp((Drive - Onset) / (1.f - Onset), 0.f, 1.f);
	}

	float PressureFraction(const FVehicleEngineTurboConfig& Config, float Rotor)
	{
		const auto& Curve = Config.BakedPressureCurve;
		const float EffectiveDrive = BoostFraction(Config, FMath::Square(Rotor));
		if (!Curve.IsSet() || EffectiveDrive <= 0.f) return EffectiveDrive;
		const float Fraction = Curve->FastEval(FMath::Sqrt(EffectiveDrive)).Value;
		return FMath::IsFinite(Fraction) ? FMath::Clamp(Fraction, 0.f, 1.f) : EffectiveDrive;
	}

	float CurveInputForPressureFraction(const FVehicleEngineTurboConfig& Config, float Fraction)
	{
		const auto& Curve = Config.BakedPressureCurve;
		if (!Curve.IsSet()) return FMath::Sqrt(Fraction);
		const int32 Last = Curve->Num() - 1;
		for (int32 Index = 1; Index <= Last; ++Index)
		{
			const float Below = Curve->GetSample(Index - 1);
			const float Above = Curve->GetSample(Index);
			if (FMath::IsFinite(Below) && FMath::IsFinite(Above) && Below < Fraction && Above >= Fraction)
			{
				return (Index - 1 + (Fraction - Below) / (Above - Below)) / Last;
			}
		}
		return FMath::Sqrt(Fraction);
	}

}

float FullPedalCurveInput(const FVehicleEngineTurboConfig& Config, float RPM)
{
	return FMath::Sqrt(BoostFraction(Config, RPM / Config.FullBoostRPM));
}

float RPMForFullPedalCurveInput(const FVehicleEngineTurboConfig& Config, float Rotor)
{
	return FMath::Lerp(StartRPM(Config), Config.FullBoostRPM, FMath::Square(Rotor));
}

bool IsEnabled(const FVehicleEngineTurboConfig& Config)
{
	return FMath::IsFinite(Config.MaxBoostPressure) && Config.MaxBoostPressure > 0.f
		&& FMath::IsFinite(Config.FullBoostRPM) && Config.FullBoostRPM > 0.f
		&& FMath::IsFinite(Config.StaticIntakeRestriction)
		&& FMath::IsFinite(Config.SpoolUpDuration) && FMath::IsFinite(Config.RotorCoastDuration)
		&& FMath::IsFinite(Config.PressureResponseTime)
		&& FMath::IsFinite(Config.ExhaustDriveResponseTime);
}

void Advance(const FVehicleEngineTurboConfig& Config, FVehicleEngineSimState& Engine, float IdleRPM,
	float RPM, bool bCombustion, float DeltaTime, bool& bBlowOffEvent)
{
	if (!FMath::IsFinite(DeltaTime) || DeltaTime <= 0.f) return;
	auto& State = Engine.Turbo;
	const float Throttle = Engine.RawThrottleInput;
	const float ReleasePedal = FMath::Clamp(Config.BlowOffReleasePedal, 0.f, 1.f);
	const float MinimumPressure = FMath::Max(0.f, Config.BlowOffMinimumChargePressure);
	bBlowOffEvent |= Config.bEnableBlowOffEvent && State.PreviousPedal > ReleasePedal && Throttle <= ReleasePedal
		&& State.CompressorBoost > 0.f && State.CompressorBoost >= MinimumPressure;
	State.PreviousPedal = Throttle;

	bool bCutDrive = false;
	const float AntiLagRatio = UpdateAntiLagRequest(Config, Engine, State.AntiLag, State.Rotor, RPM, DeltaTime, bCutDrive);
	// Pedal scales available drive power, with steady shaft losses proportional to speed squared.
	const float PedalSpeed = FMath::Sqrt(Throttle);
	const float Drive = FMath::Max(0.f, RPM / Config.FullBoostRPM);
	const float FullDriveTarget = FMath::Sqrt(FMath::Min(1.f, Drive)) * PedalSpeed;
	const float RequestedRotor = AntiLagRatio > 0.f
		? FMath::Sqrt(RPMForFullPedalCurveInput(Config, CurveInputForPressureFraction(Config, AntiLagRatio)) / Config.FullBoostRPM)
		: 0.f;
	bCutDrive = bCutDrive && RequestedRotor > 0.f && FullDriveTarget > 0.f;
	// Feed both sources through the same exhaust response so firing can resume without a drive gap.
	const float CutTarget = bCutDrive ? FMath::Min(RequestedRotor, FullDriveTarget) : 0.f;
	// Filter the uncapped RPM ratio so short cuts can use surplus drive. ALS supplies only its requested target.
	const bool bStopped = RPM <= 0.f || Engine.OperationMode == EVehicleEngineOperationMode::Off
		|| Engine.OperationMode == EVehicleEngineOperationMode::Shutting;
	if (bStopped) State.ExhaustDriveRatio = 0.f;
	float ExhaustDriveTarget = bCombustion && !bStopped ? Drive : 0.f;
	if (bCutDrive) ExhaustDriveTarget = FMath::Square(CutTarget / PedalSpeed);
	const float LiftTarget = bCutDrive ? 0.f : FMath::Min(State.AntiLag.RotorAtActivation, RequestedRotor);
	Engine.bIsAntiLagTriggered = bCutDrive || LiftTarget > 0.f;
	State.AntiLagExhaust = 0.f;
	const float VacuumScale = IdleRPM > 0.f ? FMath::Min(1.f, RPM / IdleRPM) : 0.f;
	const float Vacuum = FMath::Clamp(Config.StaticIntakeRestriction, -1.f, 0.f) * VacuumScale * (1.f - Throttle);
	const int32 Steps = FMath::CeilToInt(DeltaTime / MaxSubstepSeconds);
	const float Step = DeltaTime / Steps;
	const float ExhaustDriveResponse = ResponseFraction(Config.ExhaustDriveResponseTime, Step);
	const float RotorRiseResponse = ResponseFraction(Config.SpoolUpDuration, Step);
	const float RotorCoastResponse = ResponseFraction(Config.RotorCoastDuration, Step);
	const float ManifoldResponse = ResponseFraction(FMath::Max(Config.PressureResponseTime, MaxSubstepSeconds), Step);
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		State.ExhaustDriveRatio = FMath::Lerp(State.ExhaustDriveRatio, ExhaustDriveTarget, ExhaustDriveResponse);
		const float DrivenRotor = PedalSpeed * FMath::Sqrt(FMath::Clamp(State.ExhaustDriveRatio, 0.f, 1.f));
		const float Target = FMath::Max(DrivenRotor, LiftTarget);
		State.AntiLagExhaust += FMath::Square(Target) - FMath::Square(DrivenRotor);
		const float RotorResponse = Target > State.Rotor ? RotorRiseResponse : RotorCoastResponse;
		State.Rotor = FMath::Lerp(State.Rotor, Target, RotorResponse);
		// Limit manifold boost after a lift while allowing the actual shaft to coast.
		const float ManifoldTarget = Vacuum + Config.MaxBoostPressure * PressureFraction(Config, FMath::Min(State.Rotor, PedalSpeed));
		State.ManifoldBoost = FMath::Lerp(State.ManifoldBoost, ManifoldTarget, ManifoldResponse);
	}
	State.AntiLagExhaust = bCutDrive ? FMath::Square(CutTarget) : State.AntiLagExhaust / Steps;
	if (bCutDrive) State.AntiLag.RotorAtActivation = State.Rotor;
	State.CompressorBoost = Config.MaxBoostPressure * PressureFraction(Config, State.Rotor);
}

float SteadyManifoldBoost(const FVehicleEngineTurboConfig& Config, float RPM)
{
	return Config.MaxBoostPressure * PressureFraction(Config, FMath::Sqrt(FMath::Clamp(RPM / Config.FullBoostRPM, 0.f, 1.f)));
}

float ApplyBoostToTorque(const FVehicleEngineTurboConfig& Config, float IndicatedTorque, float ManifoldBoost)
{
	const float Efficiency = FMath::IsFinite(Config.BoostEfficiency) ? FMath::Clamp(Config.BoostEfficiency, 0.f, 1.f) : 0.f;
	return IndicatedTorque * FMath::Max(0.f, 1.f + ManifoldBoost * Efficiency);
}
}
