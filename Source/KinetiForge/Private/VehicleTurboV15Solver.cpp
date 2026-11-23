// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleTurboV15Solver.h"
#include "VehicleTurboAirflow.h"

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
	using namespace VehicleTurboAirflow;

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

	struct FAirPath
	{
		float AmbientBar;
		float IdlePressureBar;
		float ManifoldRatio;
		float FullThrottleRatio;

		float ManifoldGaugePressure(float CompressorBoost) const
		{
			return FMath::Max(IdlePressureBar, (AmbientBar + CompressorBoost) * ManifoldRatio) - AmbientBar;
		}
	};

	FAirPath AirPath(const FVehicleEngineTurboConfig& Config, float IdleRPM, float RPM, float Throttle)
	{
		const auto& Setup = Config.V15;
		const float CylinderDemand = Setup.VolumetricEfficiency * Setup.DisplacementLitres * CubicMetresPerLitre * RPM
			/ (SecondsPerMinute * RevolutionsPerIntakeCycle * DryAirGasConstant * Setup.AirTemperatureKelvin);
		const float OpenArea = CircularOpeningArea(Setup.ThrottleEquivalentDiameterMm);
		const float Temperature = Setup.AirTemperatureKelvin;
		const float Ratio = ManifoldPressureRatio(CylinderDemand, OpenArea * Throttle, Temperature);
		const float FullThrottleRatio = Throttle > 0.f && Throttle < 1.f ?
			ManifoldPressureRatio(CylinderDemand, OpenArea, Temperature) : Ratio;
		// Ambient-fed idle bypass sets a vacuum floor.
		const float IdlePressure = IdleRPM > 0.f ?
			Setup.AmbientPressureBar + FMath::Clamp(Config.StaticIntakeRestriction, -Setup.AmbientPressureBar, 0.f)
				* FMath::Min(1.f, RPM / IdleRPM) : 0.f;
		return {Setup.AmbientPressureBar, IdlePressure, Ratio, FullThrottleRatio};
	}

	float RotorTarget(const FVehicleEngineTurboConfig& Config, const FAirPath& Path, float RPM, float Throttle)
	{
		const float AirflowSpeed = FMath::Min(1.f, RPM / Config.FullBoostRPM) * (Path.ManifoldRatio / Path.FullThrottleRatio);
		// Pedal limits drive power. Assume steady shaft losses scale with speed squared.
		return FMath::Min(AirflowSpeed, FMath::Sqrt(Throttle));
	}

}

bool IsEnabled(const FVehicleEngineTurboConfig& Config)
{
	const auto& Setup = Config.V15;
	return FMath::IsFinite(Config.MaxBoostPressure) && Config.MaxBoostPressure > 0.f
		&& FMath::IsFinite(Config.FullBoostRPM) && Config.FullBoostRPM > 0.f
		&& FMath::IsFinite(Config.StaticIntakeRestriction)
		&& FMath::IsFinite(Config.SpoolUpDuration) && FMath::IsFinite(Config.RotorCoastDuration)
		&& FMath::IsFinite(Config.PressureBuildDuration)
		&& FMath::IsFinite(Setup.AmbientPressureBar) && Setup.AmbientPressureBar > 0.f
		&& FMath::IsFinite(Setup.AirTemperatureKelvin) && Setup.AirTemperatureKelvin > 0.f
		&& FMath::IsFinite(Setup.ThrottleEquivalentDiameterMm) && Setup.ThrottleEquivalentDiameterMm > 0.f
		&& FMath::IsFinite(Setup.DisplacementLitres) && Setup.DisplacementLitres > 0.f
		&& FMath::IsFinite(Setup.VolumetricEfficiency) && Setup.VolumetricEfficiency > 0.f;
}

void Advance(const FVehicleEngineTurboConfig& Config, FVehicleTurboV15State& State, float IdleRPM,
	float RPM, float Throttle, bool bCombustion, float DeltaTime)
{
	if (!FMath::IsFinite(DeltaTime) || DeltaTime <= 0.f) return;
	const FAirPath Path = AirPath(Config, IdleRPM, RPM, Throttle);
	const float Target = bCombustion && Throttle > 0.f ? RotorTarget(Config, Path, RPM, Throttle) : 0.f;
	const int32 Steps = FMath::CeilToInt(DeltaTime / MaxSubstepSeconds);
	const float Step = DeltaTime / Steps;
	const float RotorResponse = ResponseFraction(Target > State.Rotor ? Config.SpoolUpDuration : Config.RotorCoastDuration, Step);
	const float ManifoldResponse = ResponseFraction(FMath::Max(Config.PressureBuildDuration, MaxSubstepSeconds), Step);
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		State.Rotor = FMath::Lerp(State.Rotor, Target, RotorResponse);
		State.CompressorBoost = Config.MaxBoostPressure * PressureFraction(Config, State.Rotor);
		const float ManifoldTarget = Path.ManifoldGaugePressure(State.CompressorBoost);
		State.ManifoldBoost = FMath::Lerp(State.ManifoldBoost, ManifoldTarget, ManifoldResponse);
	}
}

float SteadyManifoldBoost(const FVehicleEngineTurboConfig& Config, float IdleRPM, float RPM)
{
	const FAirPath Path = AirPath(Config, IdleRPM, RPM, 1.f);
	const float CompressorBoost = Config.MaxBoostPressure * PressureFraction(Config, RotorTarget(Config, Path, RPM, 1.f));
	return Path.ManifoldGaugePressure(CompressorBoost);
}

float TorqueMultiplier(const FVehicleEngineTurboConfig& Config, float ManifoldBoost)
{
	const float Efficiency = FMath::IsFinite(Config.BoostEfficiency) ? FMath::Clamp(Config.BoostEfficiency, 0.f, 1.f) : 0.f;
	return FMath::Max(0.f, 1.f + ManifoldBoost * Efficiency);
}
}
