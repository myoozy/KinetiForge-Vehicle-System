// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleTurboV15Solver.h"

#include <cmath>

void FVehicleTurboV15Config::BakePressureCurve()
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

namespace VehicleTurboV15
{
namespace
{
	constexpr float MaxSubstepSeconds = 0.001f;
	constexpr double FractionRemainingAfter95Percent = 0.05;

	float ResponseFraction(float Duration, float DeltaTime)
	{
		if (Duration <= 0.f) return 1.f;
		return static_cast<float>(-std::expm1(std::log(FractionRemainingAfter95Percent) * DeltaTime / Duration));
	}

	float PressureFraction(const FVehicleEngineTurboConfig& Config, float Rotor)
	{
		const auto& Curve = Config.V15.BakedPressureCurve;
		if (!Curve.IsSet()) return FMath::Square(Rotor);
		const float Fraction = Curve->FastEval(Rotor).Value;
		return FMath::IsFinite(Fraction) ? FMath::Clamp(Fraction, 0.f, 1.f) : FMath::Square(Rotor);
	}

	float FullPedalRotorTarget(const FVehicleEngineTurboConfig& Config, float RPM)
	{
		// The default square pressure curve then gives boost proportional to RPM at steady full pedal.
		return FMath::Sqrt(FMath::Clamp(RPM / Config.FullBoostRPM, 0.f, 1.f));
	}

}

bool IsEnabled(const FVehicleEngineTurboConfig& Config)
{
	return FMath::IsFinite(Config.MaxBoostPressure) && Config.MaxBoostPressure > 0.f
		&& FMath::IsFinite(Config.FullBoostRPM) && Config.FullBoostRPM > 0.f
		&& FMath::IsFinite(Config.StaticIntakeRestriction)
		&& FMath::IsFinite(Config.SpoolUpDuration) && FMath::IsFinite(Config.RotorCoastDuration)
		&& FMath::IsFinite(Config.PressureBuildDuration)
		&& FMath::IsFinite(Config.V15.ExhaustDriveResponseTime);
}

void Advance(const FVehicleEngineTurboConfig& Config, FVehicleTurboV15State& State, float IdleRPM,
	float RPM, float Throttle, bool bCombustion, float DeltaTime)
{
	if (!FMath::IsFinite(DeltaTime) || DeltaTime <= 0.f) return;
	// Pedal scales available drive power, with steady shaft losses proportional to speed squared.
	const float PedalSpeed = FMath::Sqrt(Throttle);
	const float FullDriveTarget = FullPedalRotorTarget(Config, RPM) * PedalSpeed;
	const float ExhaustDriveTarget = bCombustion ? 1.f : 0.f;
	const float VacuumScale = IdleRPM > 0.f ? FMath::Min(1.f, RPM / IdleRPM) : 0.f;
	const float Vacuum = FMath::Clamp(Config.StaticIntakeRestriction, -1.f, 0.f) * VacuumScale * (1.f - Throttle);
	const int32 Steps = FMath::CeilToInt(DeltaTime / MaxSubstepSeconds);
	const float Step = DeltaTime / Steps;
	const float ExhaustDriveResponse = ResponseFraction(Config.V15.ExhaustDriveResponseTime, Step);
	const float RotorRiseResponse = ResponseFraction(Config.SpoolUpDuration, Step);
	const float RotorCoastResponse = ResponseFraction(Config.RotorCoastDuration, Step);
	const float ManifoldResponse = ResponseFraction(FMath::Max(Config.PressureBuildDuration, MaxSubstepSeconds), Step);
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		State.ExhaustDriveFraction = FMath::Lerp(State.ExhaustDriveFraction, ExhaustDriveTarget, ExhaustDriveResponse);
		const float Target = FullDriveTarget * FMath::Sqrt(State.ExhaustDriveFraction);
		const float RotorResponse = Target > State.Rotor ? RotorRiseResponse : RotorCoastResponse;
		State.Rotor = FMath::Lerp(State.Rotor, Target, RotorResponse);
		// Limit manifold boost after a lift while allowing the actual shaft to coast.
		const float ManifoldTarget = Vacuum + Config.MaxBoostPressure * PressureFraction(Config, FMath::Min(State.Rotor, PedalSpeed));
		State.ManifoldBoost = FMath::Lerp(State.ManifoldBoost, ManifoldTarget, ManifoldResponse);
	}
	State.CompressorBoost = Config.MaxBoostPressure * PressureFraction(Config, State.Rotor);
}

float SteadyManifoldBoost(const FVehicleEngineTurboConfig& Config, float RPM)
{
	return Config.MaxBoostPressure * PressureFraction(Config, FullPedalRotorTarget(Config, RPM));
}

float TorqueMultiplier(const FVehicleEngineTurboConfig& Config, float ManifoldBoost)
{
	const float Efficiency = FMath::IsFinite(Config.BoostEfficiency) ? FMath::Clamp(Config.BoostEfficiency, 0.f, 1.f) : 0.f;
	return FMath::Max(0.f, 1.f + ManifoldBoost * Efficiency);
}
}
