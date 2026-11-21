// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleDualVolumeTurboSolver.h"

#include <tuple>

namespace
{
	auto SettingsValues(const FVehicleDualVolumeTurboConfig& C)
	{
		return std::tie(C.BoostRiseTime, C.HighFlowBoost, C.SpoolTestRPM, C.HighFlowTestRPM, C.ReferenceRotorEnergy,
			C.DisplacementLitres, C.VolumetricEfficiency, C.ChargePipeLitres, C.ManifoldLitres, C.ThrottleAreaCm2,
			C.AmbientPressureBar, C.AirTemperatureKelvin, C.CompressorShutoffRatio, C.ReferenceCompressorFlow,
			C.CompressorEfficiency, C.ExhaustEnergyKJPerKg, C.RatedBearingLossWatts, C.BlowOffAreaCm2,
			C.BlowOffCrackBar, C.BlowOffTravelBar, C.WastegateProportionalGain, C.WastegateIntegralGain);
	}
}

bool FVehicleDualVolumeTurboConfig::operator==(const FVehicleDualVolumeTurboConfig& Other) const
{
	return bCalibrateCompressorFromHighFlowBoost == Other.bCalibrateCompressorFromHighFlowBoost
		&& SettingsValues(*this) == SettingsValues(Other);
}

namespace VehicleDualVolumeTurbo
{
namespace
{
	constexpr float PascalsPerBar = 100000.f;
	constexpr float CubicMetresPerLitre = 0.001f;
	constexpr float SquareMetresPerCm2 = 0.0001f;
	constexpr float JoulesPerKilojoule = 1000.f;
	constexpr float DryAirGasConstant = 287.05f;
	constexpr float AirGamma = 1.4f;
	constexpr float AirCp = DryAirGasConstant * AirGamma / (AirGamma - 1.f);
	constexpr float CompressionExponent = (AirGamma - 1.f) / AirGamma;
	constexpr float ReferenceInletPressure = 101325.f;
	constexpr float ReferenceInletKelvin = 288.15f;
	constexpr float SecondsPerMinute = 60.f;
	constexpr float RevolutionsPerIntakeCycle = 2.f;
	constexpr float MaxSubstepSeconds = 0.001f;
	constexpr float PressureSearchTolerancePa = 1.f;
	// Bench measurement protocol. The observed pressure must settle over the last second.
	constexpr float BenchDurationSeconds = 8.f;
	constexpr float SettlingWindowSeconds = 1.f;
	constexpr float SettlingTolerancePa = 0.01f * PascalsPerBar;
	constexpr float RiseStartFraction = 0.1f;
	constexpr float RiseEndFraction = 0.9f;
	constexpr float RiseFitToleranceSeconds = 2.f * MaxSubstepSeconds;

	float NozzleFlow(float FirstPa, float SecondPa, float Area, float Temperature)
	{
		const float High = FMath::Max(FirstPa, SecondPa);
		if (Area <= 0.f || High <= 0.f || FirstPa == SecondPa) return 0.f;
		static const float CriticalRatio = FMath::Pow(2.f / (AirGamma + 1.f), AirGamma / (AirGamma - 1.f));
		const float Ratio = FMath::Max(CriticalRatio, FMath::Min(FirstPa, SecondPa) / High);
		const float FlowFactor = FMath::Max(0.f, FMath::Pow(Ratio, 2.f / AirGamma)
			- FMath::Pow(Ratio, (AirGamma + 1.f) / AirGamma));
		return FMath::Sign(FirstPa - SecondPa) * Area * High
			* FMath::Sqrt(2.f * AirGamma * FlowFactor / (DryAirGasConstant * Temperature * (AirGamma - 1.f)));
	}

	float PressureDrivenFlow(float Difference, float Resistance, float PressurePerFlow)
	{
		// Implicit solution of Δp = resistance * flow * |flow| with pressure changing as air moves.
		const float Divisor = PressurePerFlow + FMath::Sqrt(FMath::Square(PressurePerFlow) + 4.f * Resistance * FMath::Abs(Difference));
		return Divisor > 0.f ? 2.f * Difference / Divisor : 0.f;
	}

	float ValveOpening(const FVehicleDualVolumeTurboCalibration& C, float PipePa, float ManifoldPa)
	{
		return FMath::Clamp(((PipePa - ManifoldPa) / PascalsPerBar - C.Setup.BlowOffCrackBar) / C.Setup.BlowOffTravelBar, 0.f, 1.f);
	}

	float ValveFlow(const FVehicleDualVolumeTurboCalibration& C, float PipePa, float Opening)
	{
		return FMath::Max(0.f, NozzleFlow(PipePa, C.AmbientPa,
			Opening * C.Setup.BlowOffAreaCm2 * SquareMetresPerCm2, C.Setup.AirTemperatureKelvin));
	}

	float CompressorWorkPerKg(const FVehicleDualVolumeTurboCalibration& C, float PipePa)
	{
		const float Ratio = FMath::Max(1.f, PipePa / C.AmbientPa);
		return AirCp * C.Setup.AirTemperatureKelvin * (FMath::Pow(Ratio, CompressionExponent) - 1.f) / C.Setup.CompressorEfficiency;
	}

	void Step(const FVehicleDualVolumeTurboCalibration& C, FVehicleDualVolumeTurboState& S, float RPM,
		float Throttle, float DriverThrottle, bool bCombustion, float Dt, bool& bValveEvent)
	{
		const auto& Setup = C.Setup;
		const float CylinderFlow = C.CylinderFlowPerRpmPa * RPM * S.ManifoldPa;
		const float Opening = ValveOpening(C, S.PipePa, S.ManifoldPa);
		const float VentFlow = ValveFlow(C, S.PipePa, Opening);
		const float VentingOpening = VentFlow > 0.f ? Opening : 0.f;
		bValveEvent |= VentingOpening > 0.f && S.ValveOpening == 0.f;
		S.ValveOpening = VentingOpening;

		const float EnergyFraction = S.RotorEnergy / C.RatedRotorEnergy;
		const float Head = C.RatedHeadPa * EnergyFraction;
		const float CompressorFlow = PressureDrivenFlow(C.AmbientPa + Head - S.PipePa, C.CompressorResistance, Dt * C.PipePaPerKg);
		const float CompressorPower = FMath::Max(0.f, CompressorFlow) * CompressorWorkPerKg(C, S.PipePa);
		const float ErrorBar = C.TargetBoost * DriverThrottle - (S.ManifoldPa - C.AmbientPa) / PascalsPerBar;
		if (DriverThrottle <= 0.f) S.WastegateIntegral = 0.f;
		const float Command = S.WastegateIntegral + Setup.WastegateProportionalGain * ErrorBar;
		const float GateClosed = DriverThrottle > 0.f ? FMath::Clamp(Command, 0.f, 1.f) : 0.f;
		if (DriverThrottle > 0.f && bCombustion &&
			((ErrorBar > 0.f && Command < 1.f && EnergyFraction < 1.f) || (ErrorBar < 0.f && Command > 0.f)))
		{
			S.WastegateIntegral = FMath::Clamp(S.WastegateIntegral + Dt * Setup.WastegateIntegralGain * ErrorBar, 0.f, 1.f);
		}
		const float TurbinePower = bCombustion ? CylinderFlow * Setup.ExhaustEnergyKJPerKg * JoulesPerKilojoule * GateClosed : 0.f;
		S.RotorEnergy = FMath::Clamp(S.RotorEnergy + Dt * (TurbinePower - CompressorPower - Setup.RatedBearingLossWatts * EnergyFraction),
			0.f, C.RatedRotorEnergy);

		S.PipePa = FMath::Max(0.f, S.PipePa + Dt * C.PipePaPerKg * (CompressorFlow - VentFlow));
		S.ManifoldPa = FMath::Max(0.f, S.ManifoldPa - Dt * C.ManifoldPaPerKg * CylinderFlow);
		const float Difference = S.PipePa - S.ManifoldPa;
		const float Area = FMath::Lerp(C.IdleArea, C.ThrottleArea, Throttle);
		const float Flow = NozzleFlow(S.PipePa, S.ManifoldPa, Area, Setup.AirTemperatureKelvin);
		if (Flow != 0.f)
		{
			const float Resistance = FMath::Abs(Difference) / FMath::Square(Flow);
			const float TransferredKg = Dt * PressureDrivenFlow(Difference, Resistance, Dt * (C.PipePaPerKg + C.ManifoldPaPerKg));
			S.PipePa -= C.PipePaPerKg * TransferredKg;
			S.ManifoldPa += C.ManifoldPaPerKg * TransferredKg;
		}
	}

	FVehicleDualVolumeTurboState AmbientState(float AmbientPa)
	{
		FVehicleDualVolumeTurboState S;
		S.PipePa = S.ManifoldPa = AmbientPa;
		S.bActive = true;
		return S;
	}

	struct FFullThrottleAirPath
	{
		float PipePa = 0.f;
		float CylinderFlow = 0.f;
		float CompressorFlow = 0.f;
	};

	bool FullThrottleAirPath(const FVehicleDualVolumeTurboCalibration& C, float RPM, float ManifoldPa, FFullThrottleAirPath& Out)
	{
		const auto AtThrottle = [&](float PipePa)
		{
			return NozzleFlow(PipePa, ManifoldPa, C.ThrottleArea, C.Setup.AirTemperatureKelvin);
		};
		Out.CylinderFlow = C.CylinderFlowPerRpmPa * RPM * ManifoldPa;
		float Low = ManifoldPa;
		float High = C.AmbientPa + C.RatedHeadPa;
		if (Low >= High || AtThrottle(High) < Out.CylinderFlow) return false;
		while (High - Low > PressureSearchTolerancePa)
		{
			const float Middle = (Low + High) * 0.5f;
			if (Middle == Low || Middle == High) break;
			if (AtThrottle(Middle) < Out.CylinderFlow) Low = Middle;
			else High = Middle;
		}
		Out.PipePa = (Low + High) * 0.5f;
		Out.CompressorFlow = Out.CylinderFlow + ValveFlow(C, Out.PipePa, ValveOpening(C, Out.PipePa, ManifoldPa));
		return true;
	}

	float MeasureRise(const FVehicleDualVolumeTurboCalibration& C)
	{
		const int32 Samples = FMath::RoundToInt(BenchDurationSeconds / MaxSubstepSeconds);
		const int32 SettledFrom = Samples - FMath::RoundToInt(SettlingWindowSeconds / MaxSubstepSeconds);
		const float RPM = FMath::Min(C.Setup.SpoolTestRPM, C.RedlineRPM);
		FVehicleDualVolumeTurboState S = AmbientState(C.AmbientPa);
		bool bUnusedValveEvent = false;
		for (int32 Index = 0; Index < Samples; ++Index)
		{
			Step(C, S, RPM, 0.f, 0.f, false, MaxSubstepSeconds, bUnusedValveEvent);
		}
		const float Start = FMath::Max(C.AmbientPa, S.ManifoldPa);
		TArray<float> Pressure;
		Pressure.SetNumUninitialized(Samples);
		float Low = TNumericLimits<float>::Max();
		float High = 0.f;
		for (int32 Index = 0; Index < Samples; ++Index)
		{
			Step(C, S, RPM, 1.f, 1.f, true, MaxSubstepSeconds, bUnusedValveEvent);
			Pressure[Index] = S.ManifoldPa;
			if (Index >= SettledFrom)
			{
				Low = FMath::Min(Low, S.ManifoldPa);
				High = FMath::Max(High, S.ManifoldPa);
			}
		}
		const float Span = S.ManifoldPa - Start;
		if (Span <= SettlingTolerancePa || High - Low > SettlingTolerancePa) return 0.f;
		const auto CrossingTime = [&](float Fraction)
		{
			const float Threshold = Start + Span * Fraction;
			float Previous = Start;
			for (int32 Index = 0; Index < Samples; ++Index)
			{
				if (Pressure[Index] >= Threshold)
				{
					return (Index + (Threshold - Previous) / (Pressure[Index] - Previous)) * MaxSubstepSeconds;
				}
				Previous = Pressure[Index];
			}
			return BenchDurationSeconds;
		};
		return CrossingTime(RiseEndFraction) - CrossingTime(RiseStartFraction);
	}

	void FitRotorEnergy(FVehicleDualVolumeTurboCalibration& C)
	{
		const float ReferenceEnergy = C.RatedRotorEnergy;
		const float Target = C.Setup.BoostRiseTime;
		if (Target <= 0.f || C.TargetBoost <= 0.f || C.RedlineRPM <= 0.f) return;
		const float ReferenceRise = MeasureRise(C);
		if (ReferenceRise <= 0.f || FMath::Abs(Target - ReferenceRise) <= RiseFitToleranceSeconds) return;

		// Derive the search interval from the time resolution and duration of the bench test.
		const bool bSlower = Target > ReferenceRise;
		float Low = bSlower ? ReferenceEnergy : ReferenceEnergy * MaxSubstepSeconds / ReferenceRise;
		float High = bSlower ? ReferenceEnergy * BenchDurationSeconds / ReferenceRise : ReferenceEnergy;
		float BestEnergy = ReferenceEnergy;
		float BestError = FMath::Abs(ReferenceRise - Target);
		while (High - Low > UE_SMALL_NUMBER * ReferenceEnergy && BestError > RiseFitToleranceSeconds)
		{
			const float Middle = (Low + High) * 0.5f;
			if (Middle == Low || Middle == High) break;
			C.RatedRotorEnergy = Middle;
			const float Rise = MeasureRise(C);
			if (Rise > 0.f && FMath::Abs(Rise - Target) < BestError)
			{
				BestError = FMath::Abs(Rise - Target);
				BestEnergy = Middle;
			}
			if (Rise > 0.f && Rise < Target) Low = Middle;
			else High = Middle;
		}
		C.RatedRotorEnergy = BestEnergy;
	}
}

const FVehicleDualVolumeTurboCalibration& Calibrate(const FVehicleEngineTurboConfig& Config,
	float IdleRPM, float RedlineRPM, FVehicleDualVolumeTurboCalibration& C)
{
	if (C.bValid && C.Setup == Config.DualVolume && C.TargetBoost == Config.MaxBoostPressure
		&& C.IdleRPM == IdleRPM && C.RedlineRPM == RedlineRPM && C.IdleVacuum == Config.StaticIntakeRestriction) return C;

	C.Setup = Config.DualVolume;
	const auto& S = C.Setup;
	C.TargetBoost = Config.MaxBoostPressure;
	C.IdleRPM = IdleRPM;
	C.RedlineRPM = RedlineRPM;
	C.IdleVacuum = Config.StaticIntakeRestriction;
	C.bValid = false;
	const auto AllFinite = [](auto... Value) { return (FMath::IsFinite(Value) && ...); };
	if (!std::apply(AllFinite, SettingsValues(S)) || !AllFinite(C.TargetBoost, C.IdleVacuum, IdleRPM, RedlineRPM)) return C;
	if (!(S.VolumetricEfficiency > 0.f && S.DisplacementLitres > 0.f && S.ChargePipeLitres > 0.f && S.ManifoldLitres > 0.f
		&& S.AmbientPressureBar > 0.f && S.AirTemperatureKelvin > 0.f && S.ThrottleAreaCm2 > 0.f && S.BlowOffTravelBar > 0.f
		&& S.CompressorShutoffRatio > 1.f && S.CompressorEfficiency > 0.f && S.ReferenceCompressorFlow > 0.f
		&& S.ReferenceRotorEnergy > 0.f && S.SpoolTestRPM > 0.f && S.HighFlowTestRPM > 0.f
		&& S.ExhaustEnergyKJPerKg >= 0.f && S.RatedBearingLossWatts >= 0.f && S.BlowOffAreaCm2 >= 0.f
		&& S.BlowOffCrackBar >= 0.f && S.WastegateProportionalGain >= 0.f && S.WastegateIntegralGain >= 0.f)) return C;

	C.AmbientPa = S.AmbientPressureBar * PascalsPerBar;
	const float Gas = DryAirGasConstant * S.AirTemperatureKelvin;
	C.CylinderFlowPerRpmPa = S.VolumetricEfficiency * S.DisplacementLitres * CubicMetresPerLitre
		/ (RevolutionsPerIntakeCycle * SecondsPerMinute * Gas);
	C.ThrottleArea = S.ThrottleAreaCm2 * SquareMetresPerCm2;
	const float IdleManifold = FMath::Clamp(C.AmbientPa + C.IdleVacuum * PascalsPerBar, 0.f, C.AmbientPa);
	const float IdleFlow = C.CylinderFlowPerRpmPa * FMath::Max(0.f, IdleRPM) * IdleManifold;
	const float FlowAtOpenArea = NozzleFlow(C.AmbientPa, IdleManifold, C.ThrottleArea, S.AirTemperatureKelvin);
	C.IdleArea = FlowAtOpenArea > 0.f ? FMath::Clamp(IdleFlow / FlowAtOpenArea, 0.f, 1.f) * C.ThrottleArea : C.ThrottleArea;
	C.PipePaPerKg = Gas / (S.ChargePipeLitres * CubicMetresPerLitre);
	C.ManifoldPaPerKg = Gas / (S.ManifoldLitres * CubicMetresPerLitre);
	const float TemperatureRatio = ReferenceInletKelvin / S.AirTemperatureKelvin;
	const float ShutoffHead = C.AmbientPa * (S.CompressorShutoffRatio - 1.f);
	C.RatedHeadPa = ShutoffHead * TemperatureRatio;
	const float FlowScale = C.AmbientPa / ReferenceInletPressure * FMath::Sqrt(TemperatureRatio);
	C.CompressorResistance = ShutoffHead / FMath::Square(S.ReferenceCompressorFlow * FlowScale);
	FFullThrottleAirPath Point;
	if (S.bCalibrateCompressorFromHighFlowBoost && S.HighFlowBoost >= 0.f
		&& FullThrottleAirPath(C, S.HighFlowTestRPM, C.AmbientPa + S.HighFlowBoost * PascalsPerBar, Point)
		&& Point.CompressorFlow > 0.f && C.AmbientPa + C.RatedHeadPa - Point.PipePa > PressureSearchTolerancePa)
	{
		C.CompressorResistance = (C.AmbientPa + C.RatedHeadPa - Point.PipePa) / FMath::Square(Point.CompressorFlow);
	}
	C.RatedRotorEnergy = S.ReferenceRotorEnergy;
	C.bValid = FMath::IsFinite(C.CompressorResistance) && FMath::IsFinite(C.PipePaPerKg) && FMath::IsFinite(C.ManifoldPaPerKg)
		&& FMath::IsFinite(C.RatedHeadPa) && FMath::IsFinite(C.RatedRotorEnergy);
	if (C.bValid) FitRotorEnergy(C);
	return C;
}

void Advance(FVehicleDualVolumeTurboState& S, float RPM, float PhysicalThrottle, float DriverThrottle,
	bool bCombustion, float DeltaTime, bool& bValveEvent)
{
	const auto& C = S.Calibration;
	if (!S.bActive)
	{
		S.PipePa = S.ManifoldPa = C.AmbientPa;
		S.RotorEnergy = S.WastegateIntegral = S.ValveOpening = 0.f;
		S.bActive = true;
	}
	S.RotorEnergy = FMath::Min(S.RotorEnergy, C.RatedRotorEnergy);
	const int32 Steps = FMath::Max(1, FMath::CeilToInt(DeltaTime / MaxSubstepSeconds));
	const float Dt = DeltaTime / Steps;
	for (int32 Index = 0; Index < Steps && Dt > 0.f; ++Index)
	{
		Step(C, S, RPM, PhysicalThrottle, DriverThrottle, bCombustion, Dt, bValveEvent);
	}
	S.ChargeBoost = (S.PipePa - C.AmbientPa) / PascalsPerBar;
}

float ChargeRatio(const FVehicleDualVolumeTurboState& S) { return S.ManifoldPa / S.Calibration.AmbientPa; }
float RatedSpeedFraction(const FVehicleDualVolumeTurboState& S) { return FMath::Sqrt(S.RotorEnergy / S.Calibration.RatedRotorEnergy); }
float ManifoldBoost(const FVehicleDualVolumeTurboState& S) { return (S.ManifoldPa - S.Calibration.AmbientPa) / PascalsPerBar; }

float SteadyChargeRatio(const FVehicleDualVolumeTurboCalibration& C, float RPM)
{
	if (!C.bValid || C.TargetBoost <= 0.f) return 1.f;
	// Upper bound from the target and from the rotor's rated head. At equilibrium the turbine
	// must also cover compressor work and bearing loss with the wastegate fully closed.
	float Low = 0.f;
	float High = C.AmbientPa + FMath::Min(C.TargetBoost * PascalsPerBar, C.RatedHeadPa);
	while (High - Low > PressureSearchTolerancePa)
	{
		const float Middle = (High + Low) * 0.5f;
		if (Middle == Low || Middle == High) break;
		FFullThrottleAirPath Point;
		bool bSupported = FullThrottleAirPath(C, RPM, Middle, Point);
		if (bSupported)
		{
			const float Head = Point.PipePa - C.AmbientPa + C.CompressorResistance * FMath::Square(Point.CompressorFlow);
			const float EnergyFraction = FMath::Max(0.f, Head / C.RatedHeadPa);
			const float Losses = CompressorWorkPerKg(C, Point.PipePa) * Point.CompressorFlow + C.Setup.RatedBearingLossWatts * EnergyFraction;
			bSupported = EnergyFraction <= 1.f && Losses <= Point.CylinderFlow * C.Setup.ExhaustEnergyKJPerKg * JoulesPerKilojoule;
		}
		if (bSupported) Low = Middle;
		else High = Middle;
	}
	return (Low + High) * 0.5f / C.AmbientPa;
}
}
