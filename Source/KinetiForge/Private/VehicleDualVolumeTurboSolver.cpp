// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleDualVolumeTurboSolver.h"
#include "VehicleTurboAirflow.h"

#include <cmath>
#include <tuple>

namespace
{
	auto SettingsValues(const FVehicleDualVolumeTurboConfig& C)
	{
		return std::tie(C.RatedRotorEnergyKJ, C.CompressorFlowKgPerSec,
			C.DisplacementLitres, C.VolumetricEfficiency, C.ChargePipeLitres,
			C.AmbientPressureBar, C.AirTemperatureKelvin, C.CompressorShutoffRatio, C.CompressorEfficiency,
			C.ExhaustManifoldLitres, C.TurbineEfficiency, C.FiredExhaustTemperatureKelvin, C.BlowOffCrackBar,
			C.ThrottleEquivalentDiameterMm, C.TurbineEquivalentDiameterMm, C.WastegateEquivalentDiameterMm,
			C.RotorCoastTimeSeconds, C.BlowOffVentTimeSeconds, C.WastegateFullClosureErrorBar, C.WastegateIntegralTimeSeconds);
	}
}

bool FVehicleDualVolumeTurboConfig::operator==(const FVehicleDualVolumeTurboConfig& Other) const
{
	return SettingsValues(*this) == SettingsValues(Other);
}

namespace VehicleDualVolumeTurbo
{
namespace
{
	using namespace VehicleTurboAirflow;
	constexpr float JoulesPerKilojoule = 1000.f;
	constexpr float AirCv = DryAirGasConstant / (AirGamma - 1.f);
	constexpr float AirCp = AirCv + DryAirGasConstant;
	constexpr float CompressionExponent = (AirGamma - 1.f) / AirGamma;
	constexpr float ReferenceInletPressure = 101325.f;
	constexpr float ReferenceInletKelvin = 288.15f;
	constexpr float MaxSubstepSeconds = 0.001f;
	constexpr float PressureSearchTolerancePa = 1.f;
	constexpr float FractionRemainingAfter95PercentLoss = 0.05f;
	constexpr int32 VentSizingIntegrationSteps = 32;

	float BlowOffAreaForVentTime(const FVehicleDualVolumeTurboCalibration& C)
	{
		if (C.TargetBoost <= 0.f || C.Setup.BlowOffVentTimeSeconds <= 0.f) return 0.f;
		const float Temperature = C.Setup.AirTemperatureKelvin;
		const float InitialGaugePa = C.TargetBoost * PascalsPerBar;
		// In an isolated pipe, dp/dt = -PipePaPerKg * area * flow per area.
		// Integrate in sqrt(gauge pressure) to keep the integrand smooth near ambient.
		const float Start = FMath::Sqrt(FractionRemainingAfter95PercentLoss * InitialGaugePa);
		const float Step = (FMath::Sqrt(InitialGaugePa) - Start) / VentSizingIntegrationSteps;
		float Integral = 0.f;
		for (int32 Index = 0; Index < VentSizingIntegrationSteps; ++Index)
		{
			const float RootGauge = Start + (Index + 0.5f) * Step;
			const float GaugePa = FMath::Square(RootGauge);
			float FlowPerArea = NozzleFlow(C.AmbientPa + GaugePa, C.AmbientPa, 1.f, Temperature);
			if (FlowPerArea == 0.f)
			{
				// Use the low-pressure-drop limit if absolute pressure rounds to ambient.
				FlowPerArea = FMath::Sqrt(2.f * C.AmbientPa * GaugePa / (DryAirGasConstant * Temperature));
			}
			Integral += 2.f * RootGauge / FlowPerArea;
		}
		return Integral * Step / C.PipePaPerKg / C.Setup.BlowOffVentTimeSeconds;
	}

	float PressureDrivenFlow(float Difference, float Resistance, float PressurePerFlow)
	{
		// Implicit solution of Δp = resistance * flow * |flow| with pressure changing as air moves.
		const float Divisor = PressurePerFlow + FMath::Sqrt(FMath::Square(PressurePerFlow) + 4.f * Resistance * FMath::Abs(Difference));
		return Divisor > 0.f ? 2.f * Difference / Divisor : 0.f;
	}

	float BlowOffLimitPa(const FVehicleDualVolumeTurboCalibration& C, float ManifoldRatio)
	{
		if (ManifoldRatio >= 1.f) return TNumericLimits<float>::Max();
		return FMath::Max(C.AmbientPa, C.Setup.BlowOffCrackBar * PascalsPerBar / (1.f - ManifoldRatio));
	}

	float MaxBlowOffFlow(const FVehicleDualVolumeTurboCalibration& C, float PipePa)
	{
		return FMath::Max(0.f, NozzleFlow(PipePa, C.AmbientPa,
			C.BlowOffArea, C.Setup.AirTemperatureKelvin));
	}

	float VentPipe(const FVehicleDualVolumeTurboCalibration& C, float PipePa, float LimitPa, float PipePaPerFlow)
	{
		if (PipePa <= LimitPa || C.BlowOffArea <= 0.f) return PipePa;

		// The ideal valve vents just enough to reach its opening pressure, up to the flow
		// supported by its area at the pressure that remains in the pipe.
		if (PipePa - LimitPa <= PipePaPerFlow * MaxBlowOffFlow(C, LimitPa)) return LimitPa;

		float Low = LimitPa;
		float High = PipePa;
		while (High - Low > PressureSearchTolerancePa)
		{
			const float Middle = (Low + High) * 0.5f;
			if (Middle == Low || Middle == High) break;
			if (Middle + PipePaPerFlow * MaxBlowOffFlow(C, Middle) < PipePa) Low = Middle;
			else High = Middle;
		}
		return (Low + High) * 0.5f;
	}

	float CompressorWorkPerKg(const FVehicleDualVolumeTurboCalibration& C, float PipePa)
	{
		const float Ratio = FMath::Max(1.f, PipePa / C.AmbientPa);
		return AirCp * C.Setup.AirTemperatureKelvin * (FMath::Pow(Ratio, CompressionExponent) - 1.f) / C.Setup.CompressorEfficiency;
	}

	float TurbineWorkPerKg(const FVehicleDualVolumeTurboCalibration& C, float ExhaustPa, float ExhaustKelvin)
	{
		return AirCp * ExhaustKelvin * C.Setup.TurbineEfficiency
			* (1.f - FMath::Pow(FMath::Min(1.f, C.AmbientPa / ExhaustPa), CompressionExponent));
	}

	float PumpingTorque(const FVehicleDualVolumeTurboCalibration& C, float IntakePa, float ExhaustPa)
	{
		// Mean pumping loop work per four-stroke cycle, divided by the crank angle per cycle.
		return (ExhaustPa - IntakePa) * C.Setup.DisplacementLitres * CubicMetresPerLitre / (RevolutionsPerIntakeCycle * 2.f * PI);
	}

	void AdvanceExhaust(const FVehicleDualVolumeTurboCalibration& C, FVehicleDualVolumeTurboState& S,
		float CylinderFlow, float GateClosed, bool bCombustion, float Dt)
	{
		const auto& Setup = C.Setup;
		float InletKelvin = Setup.FiredExhaustTemperatureKelvin;
		if (!bCombustion && CylinderFlow > 0.f)
		{
			// Motored cylinders compress intake air against backpressure. The ideal temperature rise
			// takes only part of the crank pumping work when the exhaust pressure exceeds intake pressure.
			const float CompressionRatio = FMath::Max(1.f, S.ExhaustPa / S.ManifoldPa);
			InletKelvin = Setup.AirTemperatureKelvin * FMath::Pow(CompressionRatio, CompressionExponent);
		}
		const float AddedMass = Dt * CylinderFlow;
		S.ExhaustMassKg += AddedMass;
		S.ExhaustEnergyJ += AddedMass * AirCp * InletKelvin;

		const float AfterInflowPa = (AirGamma - 1.f) * S.ExhaustEnergyJ / C.ExhaustVolume;
		const float AfterInflowKelvin = S.ExhaustEnergyJ / (AirCv * S.ExhaustMassKg);
		const float TotalArea = C.TurbineArea + (1.f - GateClosed) * C.WastegateArea;
		float Flow = 0.f;
		if (AfterInflowPa > C.AmbientPa)
		{
			const float PressurePerFlow = Dt * AirGamma * DryAirGasConstant * AfterInflowKelvin / C.ExhaustVolume;
			const float ChokingPa = C.AmbientPa / CriticalPressureRatio();
			const float ReferencePa = FMath::Min(AfterInflowPa, ChokingPa);
			const float ReferenceFlow = NozzleFlow(ReferencePa, C.AmbientPa, TotalArea, AfterInflowKelvin);
			if (ReferenceFlow > 0.f)
			{
				// At choke the nozzle flow is proportional to upstream absolute pressure. Below
				// choke, freeze the orifice resistance and integrate its pressure-drop relation.
				const float ChokedFlow = AfterInflowPa / (ChokingPa / ReferenceFlow + PressurePerFlow);
				Flow = AfterInflowPa - PressurePerFlow * ChokedFlow >= ChokingPa ? ChokedFlow :
					PressureDrivenFlow(AfterInflowPa - C.AmbientPa,
						(ReferencePa - C.AmbientPa) / FMath::Square(ReferenceFlow), PressurePerFlow);
			}
			S.ExhaustMassKg -= Dt * Flow;
			S.ExhaustEnergyJ -= Dt * Flow * AirCp * AfterInflowKelvin;
		}
		S.ExhaustPa = (AirGamma - 1.f) * S.ExhaustEnergyJ / C.ExhaustVolume;
		S.ExhaustKelvin = S.ExhaustEnergyJ / (AirCv * S.ExhaustMassKg);
		// The turbine receives the same stream whose enthalpy was removed from the reservoir.
		S.TurbinePowerWatts = Flow * (C.TurbineArea / TotalArea) * TurbineWorkPerKg(C, S.ExhaustPa, AfterInflowKelvin);
		S.PumpingTorque = PumpingTorque(C, S.ManifoldPa, S.ExhaustPa);
	}

	void Step(const FVehicleDualVolumeTurboCalibration& C, FVehicleDualVolumeTurboState& S, float ManifoldRatio,
		float CylinderFlowPerPipePa, float BlowOffLimit, float DriverThrottle, bool bCombustion, float Dt, bool& bValveEvent)
	{
		const float EnergyFraction = S.RotorEnergy / C.RatedRotorEnergy;
		const float Head = C.RatedHeadPa * EnergyFraction;
		const float PipePaPerFlow = Dt * C.PipePaPerKg;
		// Solve compressor and cylinder flow together, then vent the excess pipe air.
		const float OutflowFactor = 1.f + PipePaPerFlow * CylinderFlowPerPipePa;
		const float PressurePerCompressorFlow = PipePaPerFlow / OutflowFactor;
		const float UnfedPressure = S.PipePa / OutflowFactor;
		const float CompressorFlow = PressureDrivenFlow(C.AmbientPa + Head - UnfedPressure,
			C.CompressorResistance, PressurePerCompressorFlow);
		const float ErrorBar = C.TargetBoost * DriverThrottle - (S.ManifoldPa - C.AmbientPa) / PascalsPerBar;
		if (DriverThrottle <= 0.f) S.WastegateIntegral = 0.f;
		const float Command = S.WastegateIntegral + C.WastegateProportionalGain * ErrorBar;
		const float GateClosed = DriverThrottle > 0.f ? FMath::Clamp(Command, 0.f, 1.f) : 0.f;
		if (DriverThrottle > 0.f && bCombustion &&
			((ErrorBar > 0.f && Command < 1.f && EnergyFraction < 1.f) || (ErrorBar < 0.f && Command > 0.f)))
		{
			S.WastegateIntegral = FMath::Clamp(S.WastegateIntegral + Dt * C.WastegateIntegralGain * ErrorBar, 0.f, 1.f);
		}
		S.PipePa = FMath::Max(0.f, UnfedPressure + PressurePerCompressorFlow * CompressorFlow);
		S.ManifoldPa = S.PipePa * ManifoldRatio;
		const float CylinderFlow = S.PipePa * CylinderFlowPerPipePa;
		AdvanceExhaust(C, S, CylinderFlow, GateClosed, bCombustion, Dt);
		const float CompressorPower = FMath::Max(0.f, CompressorFlow) * CompressorWorkPerKg(C, S.PipePa);
		const float NetPower = S.TurbinePowerWatts - CompressorPower;
		// Integrate linear bearing loss with the other shaft power fixed during the substep.
		const double DecayExponent = static_cast<double>(C.RatedBearingLossWatts) / C.RatedRotorEnergy * Dt;
		const double EnergyLostFraction = -std::expm1(-DecayExponent);
		const float EnergyChange = static_cast<float>(NetPower * Dt * (EnergyLostFraction / DecayExponent)
			- S.RotorEnergy * EnergyLostFraction);
		S.RotorEnergy = FMath::Clamp(S.RotorEnergy + EnergyChange, 0.f, C.RatedRotorEnergy);

		const float VentedPipePa = VentPipe(C, S.PipePa, BlowOffLimit, PipePaPerFlow);
		const bool bVenting = VentedPipePa < S.PipePa;
		bValveEvent |= bVenting && !S.bVenting;
		S.bVenting = bVenting;
		S.PipePa = VentedPipePa;
		S.ManifoldPa = S.PipePa * ManifoldRatio;
	}

	struct FFullThrottleAirPath
	{
		float PipePa = 0.f;
		float CylinderFlow = 0.f;
		float CompressorFlow = 0.f;
	};

	FFullThrottleAirPath FullThrottleAirPath(const FVehicleDualVolumeTurboCalibration& C,
		float CylinderDemand, float ManifoldRatio, float ManifoldPa)
	{
		const float PipePa = ManifoldPa / ManifoldRatio;
		const float CylinderFlow = CylinderDemand * ManifoldPa;
		const float VentFlow = PipePa > BlowOffLimitPa(C, ManifoldRatio) ? MaxBlowOffFlow(C, PipePa) : 0.f;
		return {PipePa, CylinderFlow, CylinderFlow + VentFlow};
	}

	float SteadyExhaustPressure(const FVehicleDualVolumeTurboCalibration& C, float Flow, float Area)
	{
		const float Temperature = C.Setup.FiredExhaustTemperatureKelvin;
		const float ChokingPressure = C.AmbientPa / CriticalPressureRatio();
		const float ChokedFlow = NozzleFlow(ChokingPressure, C.AmbientPa, Area, Temperature);
		if (Flow >= ChokedFlow) return ChokingPressure * Flow / ChokedFlow;
		float Low = C.AmbientPa;
		float High = ChokingPressure;
		while (High - Low > PressureSearchTolerancePa)
		{
			const float Middle = (Low + High) * 0.5f;
			if (Middle == Low || Middle == High) break;
			if (NozzleFlow(Middle, C.AmbientPa, Area, Temperature) < Flow) Low = Middle;
			else High = Middle;
		}
		return (Low + High) * 0.5f;
	}

	float SteadyTurbinePower(const FVehicleDualVolumeTurboCalibration& C, float ExhaustPa)
	{
		const float Temperature = C.Setup.FiredExhaustTemperatureKelvin;
		return NozzleFlow(ExhaustPa, C.AmbientPa, C.TurbineArea, Temperature) * TurbineWorkPerKg(C, ExhaustPa, Temperature);
	}

	float CompressorLoad(const FVehicleDualVolumeTurboCalibration& C, const FFullThrottleAirPath& Path, float EnergyFraction)
	{
		return CompressorWorkPerKg(C, Path.PipePa) * Path.CompressorFlow + C.RatedBearingLossWatts * EnergyFraction;
	}

	float ShaftEnergyFraction(const FVehicleDualVolumeTurboCalibration& C, const FFullThrottleAirPath& Path)
	{
		const float Head = Path.PipePa - C.AmbientPa + C.CompressorResistance * FMath::Square(Path.CompressorFlow);
		return FMath::Max(0.f, Head / C.RatedHeadPa);
	}

}

const FVehicleDualVolumeTurboCalibration& Calibrate(const FVehicleEngineTurboConfig& Config,
	float IdleRPM, FVehicleDualVolumeTurboCalibration& C)
{
	if (C.bValid && C.Setup == Config.DualVolume && C.TargetBoost == Config.MaxBoostPressure
		&& C.IdleRPM == IdleRPM && C.IdleVacuum == Config.StaticIntakeRestriction) return C;

	C.Setup = Config.DualVolume;
	const auto& S = C.Setup;
	C.TargetBoost = Config.MaxBoostPressure;
	C.IdleRPM = IdleRPM;
	C.IdleVacuum = Config.StaticIntakeRestriction;
	C.bValid = false;
	const auto AllFinite = [](auto... Value) { return (FMath::IsFinite(Value) && ...); };
	if (!std::apply(AllFinite, SettingsValues(S)) || !AllFinite(C.TargetBoost, C.IdleVacuum, IdleRPM)) return C;
	if (!(S.VolumetricEfficiency > 0.f && S.DisplacementLitres > 0.f && S.ChargePipeLitres > 0.f
		&& S.AmbientPressureBar > 0.f && S.AirTemperatureKelvin > 0.f
		&& S.CompressorShutoffRatio > 1.f && S.CompressorEfficiency > 0.f && S.CompressorEfficiency <= 1.f
		&& S.CompressorFlowKgPerSec > 0.f && S.RatedRotorEnergyKJ > 0.f
		&& S.ExhaustManifoldLitres > 0.f
		&& S.FiredExhaustTemperatureKelvin > 0.f && S.TurbineEfficiency >= 0.f && S.TurbineEfficiency <= 1.f
		&& S.ThrottleEquivalentDiameterMm > 0.f && S.TurbineEquivalentDiameterMm > 0.f && S.WastegateEquivalentDiameterMm >= 0.f
		&& S.BlowOffCrackBar >= 0.f && S.BlowOffVentTimeSeconds >= 0.f && S.RotorCoastTimeSeconds > 0.f
		&& S.WastegateFullClosureErrorBar > 0.f && S.WastegateIntegralTimeSeconds >= 0.f)) return C;

	C.AmbientPa = S.AmbientPressureBar * PascalsPerBar;
	const float Gas = DryAirGasConstant * S.AirTemperatureKelvin;
	C.CylinderFlowPerRpmPa = S.VolumetricEfficiency * S.DisplacementLitres * CubicMetresPerLitre
		/ (RevolutionsPerIntakeCycle * SecondsPerMinute * Gas);
	C.ThrottleArea = CircularOpeningArea(S.ThrottleEquivalentDiameterMm);
	C.TurbineArea = CircularOpeningArea(S.TurbineEquivalentDiameterMm);
	C.WastegateArea = CircularOpeningArea(S.WastegateEquivalentDiameterMm);
	const float IdleManifold = FMath::Clamp(C.AmbientPa + C.IdleVacuum * PascalsPerBar, 0.f, C.AmbientPa);
	const float IdleFlow = C.CylinderFlowPerRpmPa * FMath::Max(0.f, IdleRPM) * IdleManifold;
	const float FlowAtOpenArea = NozzleFlow(C.AmbientPa, IdleManifold, C.ThrottleArea, S.AirTemperatureKelvin);
	C.IdleArea = FlowAtOpenArea > 0.f ? FMath::Clamp(IdleFlow / FlowAtOpenArea, 0.f, 1.f) * C.ThrottleArea : C.ThrottleArea;
	C.PipePaPerKg = Gas / (S.ChargePipeLitres * CubicMetresPerLitre);
	C.ExhaustVolume = S.ExhaustManifoldLitres * CubicMetresPerLitre;
	const float TemperatureRatio = ReferenceInletKelvin / S.AirTemperatureKelvin;
	const float ShutoffHead = C.AmbientPa * (S.CompressorShutoffRatio - 1.f);
	C.RatedHeadPa = ShutoffHead * TemperatureRatio;
	const float FlowScale = C.AmbientPa / ReferenceInletPressure * FMath::Sqrt(TemperatureRatio);
	C.CompressorResistance = ShutoffHead / FMath::Square(S.CompressorFlowKgPerSec * FlowScale);
	C.RatedRotorEnergy = S.RatedRotorEnergyKJ * JoulesPerKilojoule;
	// Shaft speed is proportional to the square root of stored energy.
	C.RatedBearingLossWatts = -2.f * FMath::Loge(FractionRemainingAfter95PercentLoss) * C.RatedRotorEnergy / S.RotorCoastTimeSeconds;
	C.BlowOffArea = BlowOffAreaForVentTime(C);
	C.WastegateProportionalGain = 1.f / S.WastegateFullClosureErrorBar;
	C.WastegateIntegralGain = S.WastegateIntegralTimeSeconds > 0.f
		? C.WastegateProportionalGain / S.WastegateIntegralTimeSeconds : 0.f;
	C.bValid = AllFinite(C.AmbientPa, C.CylinderFlowPerRpmPa, C.CompressorResistance, C.PipePaPerKg,
		C.RatedHeadPa, C.RatedRotorEnergy, C.ExhaustVolume, C.ThrottleArea, C.TurbineArea + C.WastegateArea,
		C.RatedBearingLossWatts, C.BlowOffArea, C.WastegateProportionalGain, C.WastegateIntegralGain)
		&& C.ThrottleArea > 0.f && C.TurbineArea > 0.f && C.ExhaustVolume > 0.f
		&& C.RatedRotorEnergy > 0.f && C.RatedBearingLossWatts > 0.f && C.RatedHeadPa > 0.f;
	return C;
}

void Advance(FVehicleDualVolumeTurboState& S, float RPM, float DriverThrottle,
	bool bCombustion, float DeltaTime, bool& bValveEvent)
{
	const auto& C = S.Calibration;
	if (!S.bActive)
	{
		S.PipePa = C.AmbientPa;
		S.ExhaustPa = C.AmbientPa;
		S.ExhaustKelvin = C.Setup.AirTemperatureKelvin;
		S.ExhaustMassKg = C.ExhaustVolume * S.ExhaustPa / (DryAirGasConstant * S.ExhaustKelvin);
		S.ExhaustEnergyJ = S.ExhaustMassKg * AirCv * S.ExhaustKelvin;
		S.TurbinePowerWatts = S.PumpingTorque = 0.f;
		S.RotorEnergy = S.WastegateIntegral = 0.f;
		S.bVenting = false;
		S.bActive = true;
	}
	S.RotorEnergy = FMath::Min(S.RotorEnergy, C.RatedRotorEnergy);
	const float CylinderDemand = C.CylinderFlowPerRpmPa * RPM;
	const float Area = FMath::Lerp(C.IdleArea, C.ThrottleArea, DriverThrottle);
	const float ManifoldRatio = ManifoldPressureRatio(CylinderDemand, Area, C.Setup.AirTemperatureKelvin);
	const float CylinderFlowPerPipePa = CylinderDemand * ManifoldRatio;
	const float BlowOffLimit = BlowOffLimitPa(C, ManifoldRatio);
	S.ManifoldPa = S.PipePa * ManifoldRatio;
	const int32 Steps = FMath::Max(1, FMath::CeilToInt(DeltaTime / MaxSubstepSeconds));
	const float Dt = DeltaTime / Steps;
	float StepPumpingTorque = 0.f;
	for (int32 Index = 0; Index < Steps && Dt > 0.f; ++Index)
	{
		Step(C, S, ManifoldRatio, CylinderFlowPerPipePa, BlowOffLimit, DriverThrottle, bCombustion, Dt, bValveEvent);
		StepPumpingTorque += S.PumpingTorque;
	}
	if (Dt > 0.f) S.PumpingTorque = StepPumpingTorque / Steps;
	S.ChargeBoost = (S.PipePa - C.AmbientPa) / PascalsPerBar;
}

float ChargeRatio(const FVehicleDualVolumeTurboState& S) { return S.ManifoldPa / S.Calibration.AmbientPa; }
float RatedSpeedFraction(const FVehicleDualVolumeTurboState& S) { return FMath::Sqrt(S.RotorEnergy / S.Calibration.RatedRotorEnergy); }
float ManifoldBoost(const FVehicleDualVolumeTurboState& S) { return (S.ManifoldPa - S.Calibration.AmbientPa) / PascalsPerBar; }

FSteadyPoint SteadyOperatingPoint(const FVehicleDualVolumeTurboCalibration& C, float RPM)
{
	if (!C.bValid || C.TargetBoost <= 0.f) return {};
	const float CylinderDemand = C.CylinderFlowPerRpmPa * RPM;
	const float ManifoldRatio = ManifoldPressureRatio(CylinderDemand, C.ThrottleArea, C.Setup.AirTemperatureKelvin);
	// Upper bound from the target and from the rotor's rated head. At equilibrium the turbine
	// must also cover compressor work and bearing loss with the wastegate fully closed.
	float Low = 0.f;
	float High = FMath::Min(C.AmbientPa + C.TargetBoost * PascalsPerBar, ManifoldRatio * (C.AmbientPa + C.RatedHeadPa));
	while (High - Low > PressureSearchTolerancePa)
	{
		const float Middle = (High + Low) * 0.5f;
		if (Middle == Low || Middle == High) break;
		const auto Point = FullThrottleAirPath(C, CylinderDemand, ManifoldRatio, Middle);
		const float EnergyFraction = ShaftEnergyFraction(C, Point);
		const float ClosedGatePa = SteadyExhaustPressure(C, Point.CylinderFlow, C.TurbineArea);
		const bool bSupported = EnergyFraction <= 1.f && CompressorLoad(C, Point, EnergyFraction) <= SteadyTurbinePower(C, ClosedGatePa);
		if (bSupported) Low = Middle;
		else High = Middle;
	}
	const float IntakePa = (Low + High) * 0.5f;
	const auto Point = FullThrottleAirPath(C, CylinderDemand, ManifoldRatio, IntakePa);
	const float Losses = CompressorLoad(C, Point, ShaftEnergyFraction(C, Point));
	Low = SteadyExhaustPressure(C, Point.CylinderFlow, C.TurbineArea + C.WastegateArea);
	High = SteadyExhaustPressure(C, Point.CylinderFlow, C.TurbineArea);
	while (High - Low > PressureSearchTolerancePa)
	{
		const float Middle = (Low + High) * 0.5f;
		if (Middle == Low || Middle == High) break;
		if (SteadyTurbinePower(C, Middle) < Losses) Low = Middle;
		else High = Middle;
	}
	return { IntakePa / C.AmbientPa, PumpingTorque(C, IntakePa, (Low + High) * 0.5f) };
}
}
