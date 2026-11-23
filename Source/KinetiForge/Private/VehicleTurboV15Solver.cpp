// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleTurboV15Solver.h"
#include "VehicleTurboAirflow.h"

#include <cmath>

namespace VehicleTurboV15
{
namespace
{
	using namespace VehicleTurboAirflow;

	constexpr float MaxSubstepSeconds = 0.001f;
	constexpr float PressureToleranceBar = 1.f / PascalsPerBar;
	constexpr double FractionRemainingAfter95Percent = 0.05;

	float ResponseFraction(float Duration, float DeltaTime)
	{
		if (Duration <= 0.f) return 1.f;
		return static_cast<float>(-std::expm1(std::log(FractionRemainingAfter95Percent) * DeltaTime / Duration));
	}

	float PressureFraction(const FVehicleEngineTurboConfig& Config, float Rotor)
	{
		if (Config.V15.PressureCurve.IsEmpty())
		{
			const float Threshold = FMath::Square(FMath::Max(0.f, Config.SpoolStartRPM) / Config.FullBoostRPM);
			return Threshold < 1.f ? FMath::Clamp((FMath::Square(Rotor) - Threshold) / (1.f - Threshold), 0.f, 1.f) : 0.f;
		}

		// Bracket the shaft speed without sorting the user-authored points on the physics thread.
		FVector2f Lower(0.f, 0.f);
		FVector2f Upper(1.f, 1.f);
		for (const FVector2D& Point : Config.V15.PressureCurve)
		{
			const float Speed = static_cast<float>(Point.X);
			if (!(Speed > 0.f && Speed < 1.f) || !FMath::IsFinite(Point.Y)) continue;
			const float Pressure = static_cast<float>(FMath::Clamp(Point.Y, 0.0, 1.0));
			if (Speed < Rotor && Speed >= Lower.X) Lower = FVector2f(Speed, Pressure);
			if (Speed >= Rotor && Speed <= Upper.X) Upper = FVector2f(Speed, Pressure);
		}
		return FMath::Lerp(Lower.Y, Upper.Y, (Rotor - Lower.X) / (Upper.X - Lower.X));
	}

	struct FAirPath
	{
		float AmbientBar;
		float IdlePressureBar;
		float ManifoldRatio;
		float FullThrottleRatio;

		float ManifoldPressure(float PipeBoost) const
		{
			return FMath::Max(IdlePressureBar, (AmbientBar + PipeBoost) * ManifoldRatio);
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
		// Ambient-fed idle bypass sets a vacuum floor even while the charge pipe is pressurized.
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

	float StepPipe(const FAirPath& Path, float CrackBar, float PipeBoost, float Target, float Fill, float Vent, bool& bVenting)
	{
		const float FilledBoost = FMath::Lerp(PipeBoost, Target, Fill);
		const float PressureDrop = Path.AmbientBar + FilledBoost - Path.ManifoldPressure(FilledBoost);
		const float VentableBoost = FMath::Clamp(PressureDrop - CrackBar, 0.f, FilledBoost);
		bVenting = VentableBoost > 0.f;
		return FilledBoost - VentableBoost * Vent;
	}
}

bool IsEnabled(const FVehicleEngineTurboConfig& Config)
{
	const auto& Setup = Config.V15;
	return FMath::IsFinite(Config.MaxBoostPressure) && Config.MaxBoostPressure > 0.f
		&& FMath::IsFinite(Config.FullBoostRPM) && Config.FullBoostRPM > 0.f
		&& FMath::IsFinite(Config.SpoolStartRPM) && FMath::IsFinite(Config.StaticIntakeRestriction)
		&& FMath::IsFinite(Config.SpoolUpDuration) && FMath::IsFinite(Config.RotorCoastDuration)
		&& FMath::IsFinite(Config.PressureBuildDuration) && FMath::IsFinite(Setup.BlowOffVentTimeSeconds)
		&& FMath::IsFinite(Setup.BlowOffCrackBar) && Setup.BlowOffCrackBar >= 0.f
		&& FMath::IsFinite(Setup.AmbientPressureBar) && Setup.AmbientPressureBar > 0.f
		&& FMath::IsFinite(Setup.AirTemperatureKelvin) && Setup.AirTemperatureKelvin > 0.f
		&& FMath::IsFinite(Setup.ThrottleEquivalentDiameterMm) && Setup.ThrottleEquivalentDiameterMm > 0.f
		&& FMath::IsFinite(Setup.DisplacementLitres) && Setup.DisplacementLitres > 0.f
		&& FMath::IsFinite(Setup.VolumetricEfficiency) && Setup.VolumetricEfficiency > 0.f;
}

void Advance(const FVehicleEngineTurboConfig& Config, FVehicleTurboV15State& State, float IdleRPM,
	float RPM, float Throttle, bool bCombustion, float DeltaTime, bool& bValveEvent)
{
	if (!FMath::IsFinite(DeltaTime) || DeltaTime <= 0.f) return;
	const FAirPath Path = AirPath(Config, IdleRPM, RPM, Throttle);
	const float Target = bCombustion && Throttle > 0.f ? RotorTarget(Config, Path, RPM, Throttle) : 0.f;
	const int32 Steps = FMath::CeilToInt(DeltaTime / MaxSubstepSeconds);
	const float Step = DeltaTime / Steps;
	const float RotorResponse = ResponseFraction(Target > State.Rotor ? Config.SpoolUpDuration : Config.RotorCoastDuration, Step);
	const float Fill = ResponseFraction(Config.PressureBuildDuration, Step);
	const float Vent = ResponseFraction(Config.V15.BlowOffVentTimeSeconds, Step);
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		State.Rotor = FMath::Lerp(State.Rotor, Target, RotorResponse);
		const float PipeTarget = Config.MaxBoostPressure * PressureFraction(Config, State.Rotor);
		const bool bWasVenting = State.bVenting;
		State.ChargeBoost = StepPipe(Path, Config.V15.BlowOffCrackBar, State.ChargeBoost, PipeTarget, Fill, Vent, State.bVenting);
		bValveEvent |= State.bVenting && !bWasVenting;
	}
	State.ManifoldBoost = Path.ManifoldPressure(State.ChargeBoost) - Path.AmbientBar;
}

float SteadyManifoldBoost(const FVehicleEngineTurboConfig& Config, float IdleRPM, float RPM)
{
	const FAirPath Path = AirPath(Config, IdleRPM, RPM, 1.f);
	const float Target = Config.MaxBoostPressure * PressureFraction(Config, RotorTarget(Config, Path, RPM, 1.f));
	const float Fill = ResponseFraction(Config.PressureBuildDuration, MaxSubstepSeconds);
	const float Vent = ResponseFraction(Config.V15.BlowOffVentTimeSeconds, MaxSubstepSeconds);
	bool bVenting;
	StepPipe(Path, Config.V15.BlowOffCrackBar, Target, Target, Fill, Vent, bVenting);
	if (!bVenting) return Path.ManifoldPressure(Target) - Path.AmbientBar;

	// Solve the pressure where compression balances venting when the throttle itself is restrictive.
	float Low = 0.f;
	float High = Target;
	while (High - Low > PressureToleranceBar)
	{
		const float Middle = (Low + High) * 0.5f;
		if (Middle <= Low || Middle >= High) break;
		if (StepPipe(Path, Config.V15.BlowOffCrackBar, Middle, Target, Fill, Vent, bVenting) > Middle) Low = Middle;
		else High = Middle;
	}
	return Path.ManifoldPressure((Low + High) * 0.5f) - Path.AmbientBar;
}

float TorqueMultiplier(const FVehicleEngineTurboConfig& Config, float ManifoldBoost)
{
	const float Efficiency = FMath::IsFinite(Config.BoostEfficiency) ? FMath::Clamp(Config.BoostEfficiency, 0.f, 1.f) : 0.f;
	return FMath::Max(0.f, 1.f + ManifoldBoost * Efficiency);
}
}
