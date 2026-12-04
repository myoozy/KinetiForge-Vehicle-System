// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleTurboSolver.h"
#include "VehicleDrivetrainStructs.h"

#include <cmath>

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
		FVehicleTurboAntiLagState& State, float Rotor, float RPM, float DeltaTime)
	{
		const float Ratio = FMath::IsFinite(Config.AntiLagTargetPressureRatio)
			? FMath::Clamp(Config.AntiLagTargetPressureRatio, 0.f, 1.f) : 0.f;
		const float Duration = Config.AntiLagMaxDuration;
		const float MinRPM = FMath::IsFinite(Config.AntiLagMinRPM)
			? FMath::Clamp(Config.AntiLagMinRPM, 0.f, 100000.f) : 2000.f;
		if (!Config.bEnableAntiLag || Ratio <= SMALL_NUMBER || !FMath::IsFinite(Duration) || Duration <= 0.f
			|| Engine.OperationMode != EVehicleEngineOperationMode::On || !Engine.bSpark || RPM <= MinRPM)
		{
			State = {};
			return 0.f;
		}

		const float ArmingPedal = FMath::IsFinite(Config.AntiLagArmingThrottle)
			? FMath::Clamp(Config.AntiLagArmingThrottle, 0.f, 1.f) : 1.f;
		if (Engine.bFuelInjection && Engine.RawThrottleInput >= ArmingPedal)
		{
			State = {};
			State.bArmed = true;
			return 0.f;
		}

		const float ActivationPedal = FMath::IsFinite(Config.AntiLagActivationThrottle)
			? FMath::Clamp(Config.AntiLagActivationThrottle, 0.f, ArmingPedal) : 0.f;
		if (Engine.RawThrottleInput > ActivationPedal)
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

	float PressureFraction(const FVehicleEngineTurboConfig& Config, float Rotor)
	{
		const auto& Curve = Config.BakedPressureCurve;
		if (!Curve.IsSet()) return FMath::Square(Rotor);
		const float Fraction = Curve->FastEval(Rotor).Value;
		return FMath::IsFinite(Fraction) ? FMath::Clamp(Fraction, 0.f, 1.f) : FMath::Square(Rotor);
	}

	float RotorForPressureFraction(const FVehicleEngineTurboConfig& Config, float Fraction)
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

float FullPedalRotorTarget(const FVehicleEngineTurboConfig& Config, float RPM)
{
	// With the default square pressure curve, steady full-pedal boost is proportional to RPM.
	return FMath::Sqrt(FMath::Clamp(RPM / Config.FullBoostRPM, 0.f, 1.f));
}

float RPMForFullPedalRotor(const FVehicleEngineTurboConfig& Config, float Rotor)
{
	return Config.FullBoostRPM * FMath::Square(Rotor);
}

bool IsEnabled(const FVehicleEngineTurboConfig& Config)
{
	return FMath::IsFinite(Config.MaxBoostPressure) && Config.MaxBoostPressure > 0.f
		&& FMath::IsFinite(Config.FullBoostRPM) && Config.FullBoostRPM > 0.f
		&& FMath::IsFinite(Config.StaticIntakeRestriction)
		&& FMath::IsFinite(Config.SpoolUpDuration) && FMath::IsFinite(Config.RotorCoastDuration)
		&& FMath::IsFinite(Config.PressureBuildDuration)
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

	const float AntiLagRatio = UpdateAntiLagRequest(Config, Engine, State.AntiLag, State.Rotor, RPM, DeltaTime);
	const float AntiLagTarget = AntiLagRatio > 0.f
		? FMath::Min(State.AntiLag.RotorAtActivation, RotorForPressureFraction(Config, AntiLagRatio)) : 0.f;
	Engine.bIsAntiLagTriggered = AntiLagTarget > 0.f;
	State.AntiLagExhaust = 0.f;

	// Pedal scales available drive power, with steady shaft losses proportional to speed squared.
	const float PedalSpeed = FMath::Sqrt(Throttle);
	const float FullDriveTarget = FullPedalRotorTarget(Config, RPM) * PedalSpeed;
	const float ExhaustDriveTarget = bCombustion ? 1.f : 0.f;
	const float VacuumScale = IdleRPM > 0.f ? FMath::Min(1.f, RPM / IdleRPM) : 0.f;
	const float Vacuum = FMath::Clamp(Config.StaticIntakeRestriction, -1.f, 0.f) * VacuumScale * (1.f - Throttle);
	const int32 Steps = FMath::CeilToInt(DeltaTime / MaxSubstepSeconds);
	const float Step = DeltaTime / Steps;
	const float ExhaustDriveResponse = ResponseFraction(Config.ExhaustDriveResponseTime, Step);
	const float RotorRiseResponse = ResponseFraction(Config.SpoolUpDuration, Step);
	const float RotorCoastResponse = ResponseFraction(Config.RotorCoastDuration, Step);
	const float ManifoldResponse = ResponseFraction(FMath::Max(Config.PressureBuildDuration, MaxSubstepSeconds), Step);
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		State.ExhaustDriveFraction = FMath::Lerp(State.ExhaustDriveFraction, ExhaustDriveTarget, ExhaustDriveResponse);
		const float CombustionTarget = FullDriveTarget * FMath::Sqrt(State.ExhaustDriveFraction);
		const float Target = FMath::Max(CombustionTarget, AntiLagTarget);
		State.AntiLagExhaust += FMath::Square(Target) - FMath::Square(CombustionTarget);
		const float RotorResponse = Target > State.Rotor ? RotorRiseResponse : RotorCoastResponse;
		State.Rotor = FMath::Lerp(State.Rotor, Target, RotorResponse);
		// Limit manifold boost after a lift while allowing the actual shaft to coast.
		const float ManifoldTarget = Vacuum + Config.MaxBoostPressure * PressureFraction(Config, FMath::Min(State.Rotor, PedalSpeed));
		State.ManifoldBoost = FMath::Lerp(State.ManifoldBoost, ManifoldTarget, ManifoldResponse);
	}
	State.AntiLagExhaust /= Steps;
	State.CompressorBoost = Config.MaxBoostPressure * PressureFraction(Config, State.Rotor);
}

float SteadyManifoldBoost(const FVehicleEngineTurboConfig& Config, float RPM)
{
	return Config.MaxBoostPressure * PressureFraction(Config, FullPedalRotorTarget(Config, RPM));
}

float ApplyBoostToTorque(const FVehicleEngineTurboConfig& Config, float IndicatedTorque, float ManifoldBoost)
{
	const float Efficiency = FMath::IsFinite(Config.BoostEfficiency) ? FMath::Clamp(Config.BoostEfficiency, 0.f, 1.f) : 0.f;
	return IndicatedTorque * FMath::Max(0.f, 1.f + ManifoldBoost * Efficiency);
}
}
