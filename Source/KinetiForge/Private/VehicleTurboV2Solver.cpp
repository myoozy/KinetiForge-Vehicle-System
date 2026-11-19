// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleTurboV2Solver.h"

namespace VehicleTurboV2
{
namespace
{
	constexpr float Log20 = 2.995732274f;
	constexpr float AmbientBar = 1.f;
	constexpr float MinimumTime = 0.01f;
	constexpr float MaximumTime = 10.f;
	constexpr float MaxSubstep = 1.f / 480.f;

	float SafeRange(float Value, float Default, float Min, float Max)
	{
		return FMath::IsFinite(Value) ? FMath::Clamp(Value, Min, Max) : Default;
	}

	struct FAirPath
	{
		float ManifoldBar;
		float CylinderFlow;
	};

	FAirPath AirPath(const FVehicleTurboV2Calibration& C, float RPM, float Throttle, float ChargeBoost)
	{
		// Quasi-steady manifold: the throttle supplies the mass the cylinders draw.
		const float ThrottleConductance = FMath::Lerp(1.f / 3.f, 30.f, FMath::Square(Throttle));
		const float EngineConductance = RPM / C.FullRPM;
		const float ManifoldBar = (AmbientBar + ChargeBoost) * ThrottleConductance / (ThrottleConductance + EngineConductance);
		return {ManifoldBar, EngineConductance * ManifoldBar};
	}

	float RotorForBalancedFlow(const FVehicleTurboV2Calibration& C, float RPM, float Throttle, float ChargeBoost,
		float ValveConductance = 0.f)
	{
		const float OutletFlow = AirPath(C, RPM, Throttle, ChargeBoost).CylinderFlow + ValveConductance * ChargeBoost;
		return FMath::Sqrt((ChargeBoost + OutletFlow / C.CompressorConductance) / C.CompressorHead);
	}

	struct FRates
	{
		float ShaftAcceleration;
		float BoostRate;
		float AntiLagExhaust;
	};

	FRates Rates(const FVehicleTurboV2Calibration& C, float RPM, float Throttle, float Rotor,
		float ChargeBoost, bool bCombustion, bool bBOVOpen, float WastegateRotorTarget, const FAntiLagCommand& AntiLag = {})
	{
		const float CylinderFlow = AirPath(C, RPM, Throttle, ChargeBoost).CylinderFlow;
		const float CompressorHead = C.CompressorHead * FMath::Square(Rotor);
		const float CompressorFlow = C.CompressorConductance * FMath::Max(0.f, CompressorHead - ChargeBoost);
		const float ValveFlow = bBOVOpen ? C.ValveConductance * ChargeBoost : 0.f;

		const float Availability = FMath::Clamp((RPM - C.StartRPM) / (C.FullRPM - C.StartRPM), 0.f, 1.f);
		// Approximate the residual turbine drive from the air that the engine pumps without combustion.
		constexpr float NonCombustingExhaustEnergyRatio = 0.05f;
		const float ExhaustEnergy = CylinderFlow / C.ReferenceFlow * (bCombustion ? 1.f : NonCombustingExhaustEnergyRatio);
		const float DriveAtSpeed = C.BearingDrag + C.ReferenceCompressorDrag
			+ C.TurbineGain * FMath::Max(0.f, 1.f - Rotor);
		// A bounded exhaust-energy request tapers as the shaft approaches the target.
		// At closed throttle the remaining airflow limits how much energy can be delivered.
		const float AntiLagExhaust = FMath::Min(1.f, 4.f * CylinderFlow / C.ReferenceFlow)
			* FMath::Clamp((AntiLag.TargetRotor - Rotor) / AntiLag.SpeedDeficitForFullDrive, 0.f, 1.f);
		const float AntiLagDrive = AntiLag.MaxTurbineDrive * AntiLagExhaust;
		const float BearingDrag = C.BearingDrag * Rotor;
		const float CompressorDrag = C.CompressorDrag * CompressorFlow * ChargeBoost / FMath::Max(0.1f, Rotor);
		const float ShaftLoss = BearingDrag + CompressorDrag;
		const float AvailableDrive = Availability * ExhaustEnergy * DriveAtSpeed + AntiLagDrive;
		// Divert enough exhaust to approach the flow-balanced speed over a solver substep.
		// The gate can remove drive, so any excess shaft speed decays under the actual losses.
		const float DriveForTarget = ShaftLoss + (WastegateRotorTarget - Rotor) / C.MaximumSubstep;
		const float TurbineDrive = FMath::Clamp(DriveForTarget, 0.f, AvailableDrive);

		return {TurbineDrive - ShaftLoss,
			(CompressorFlow - CylinderFlow - ValveFlow) / C.PipeCapacity, AntiLagExhaust};
	}

	template <typename MeasureType>
	float FitResponse(float Initial, float Target, MeasureType Measure)
	{
		if (Measure(0.f) >= Target) return 0.f;
		float Low = 0.f;
		float High = Initial;
		for (int32 Iteration = 0; Iteration < 10 && Measure(High) < Target; ++Iteration)
		{
			Low = High;
			High *= 2.f;
		}
		for (int32 Iteration = 0; Iteration < 14; ++Iteration)
		{
			const float Midpoint = (Low + High) * 0.5f;
			if (Measure(Midpoint) < Target) Low = Midpoint;
			else High = Midpoint;
		}
		return High;
	}
}

FAntiLagCommand UpdateAntiLag(const FVehicleEngineTurboConfig& Config, FVehicleEngineSimState& State, float RPM, float DeltaTime)
{
	auto& Turbo = State.TurboV2;
	const auto& C = Turbo.Calibration;
	const float TargetRatio = SafeRange(Config.AntiLagTargetPressureRatio, 0.f, 0.f, 1.f);
	const float MaxDuration = Config.AntiLagMaxDuration;
	const float MaxDriveRatio = SafeRange(Config.AntiLagMaxTurbineDriveRatio, 0.f, 0.f, 4.f);
	if (!Config.bEnableAntiLag || TargetRatio <= SMALL_NUMBER || MaxDriveRatio <= 0.f
		|| State.OperationMode != EVehicleEngineOperationMode::On
		|| !FMath::IsFinite(MaxDuration) || MaxDuration <= 0.f
		|| !State.bSpark || RPM <= SafeRange(Config.AntiLagMinRPM, 2000.f, 0.f, 100000.f))
	{
		Turbo.AntiLagTimeRemaining = 0.f;
		return {};
	}
	const float ArmingThrottle = SafeRange(Config.AntiLagArmingThrottle, 1.f, 0.f, 1.f);
	if (State.bFuelInjection && State.RawThrottleInput >= ArmingThrottle)
	{
		const float ArmingBoost = FMath::Min(0.02f, 0.05f * C.TargetBoost);
		Turbo.AntiLagTimeRemaining = Turbo.ChargeBoost > ArmingBoost ? MaxDuration : 0.f;
		Turbo.AntiLagArmedRotor = Turbo.Rotor;
		return {};
	}

	const float ActivationThrottle = SafeRange(Config.AntiLagActivationThrottle, 0.f, 0.f, ArmingThrottle);
	const float TimeRemaining = FMath::Min(Turbo.AntiLagTimeRemaining, MaxDuration);
	const bool bRequested = TimeRemaining > 0.f && State.RawThrottleInput <= ActivationThrottle;
	Turbo.AntiLagTimeRemaining = FMath::Max(0.f, TimeRemaining - DeltaTime);
	if (!bRequested) return {};

	// Convert the requested boost at full airflow to compressor head and shaft speed.
	const float TargetBoost = C.TargetBoost * TargetRatio;
	const float TargetRotor = RotorForBalancedFlow(C, C.FullRPM, 1.f, TargetBoost);
	// Preserve the shaft speed already earned under load, especially on an early lift.
	const float SpeedDeficit = SafeRange(Config.AntiLagRotorSpeedDeficitForFullDrive, 0.15f, 0.05f, 1.f);
	return {FMath::Min(TargetRotor, Turbo.AntiLagArmedRotor), SpeedDeficit,
		MaxDriveRatio * (C.BearingDrag + C.ReferenceCompressorDrag)};
}

void Advance(const FVehicleTurboV2Calibration& C, FVehicleTurboV2State& State, float RPM, float Throttle,
	bool bCombustion, float DeltaTime, bool& bBOVOpen, bool& bBOVEvent, const FAntiLagCommand& AntiLag)
{
	State.AntiLagExhaust = 0.f;
	if (DeltaTime <= 0.f) return;
	RPM = FMath::Clamp(RPM, 0.f, 4.f * C.FullRPM);
	const float ValveConductance = Throttle < 0.1f ? C.ValveConductance : 0.f;
	const float PressureRate = (C.CompressorConductance + RPM / C.FullRPM + ValveConductance) / C.PipeCapacity;
	const float AntiLagRate = AntiLag.MaxTurbineDrive / AntiLag.SpeedDeficitForFullDrive;
	const float ShaftRate = C.BearingDrag + C.TurbineGain + AntiLagRate;
	const float StepLimit = FMath::Min(C.MaximumSubstep, 0.15f / FMath::Max(PressureRate, ShaftRate));
	const int32 NumSteps = FMath::Max(1, FMath::CeilToInt(DeltaTime / StepLimit));
	const float Step = DeltaTime / NumSteps;
	const float OpeningBoost = FMath::Min(0.02f, 0.05f * C.TargetBoost);
	const float ClosedValveTarget = RotorForBalancedFlow(C, RPM, Throttle, C.TargetBoost);
	const float OpenValveTarget = ValveConductance > 0.f
		? RotorForBalancedFlow(C, RPM, Throttle, C.TargetBoost, ValveConductance) : ClosedValveTarget;
	for (int32 Index = 0; Index < NumSteps; ++Index)
	{
		const float ManifoldBar = AirPath(C, RPM, Throttle, State.ChargeBoost).ManifoldBar;
		const float ValveDrop = AmbientBar + State.ChargeBoost - ManifoldBar;
		const bool bKeepOpen = bBOVOpen && Throttle < 0.10f;
		const bool bOpen = Throttle <= 0.05f && State.ChargeBoost > OpeningBoost && ValveDrop > 0.10f;
		bBOVEvent |= bOpen && !bBOVOpen;
		bBOVOpen = bKeepOpen || bOpen;
		const float WastegateRotorTarget = bBOVOpen ? OpenValveTarget : ClosedValveTarget;

		// Midpoint integration. The pressure floor supplies ambient makeup air,
		// so a stationary compressor preserves the naturally aspirated baseline.
		const FRates Start = Rates(C, RPM, Throttle, State.Rotor, State.ChargeBoost,
			bCombustion, bBOVOpen, WastegateRotorTarget, AntiLag);
		const float HalfRotor = FMath::Max(0.f, State.Rotor + 0.5f * Step * Start.ShaftAcceleration);
		const float HalfBoost = FMath::Max(0.f, State.ChargeBoost + 0.5f * Step * Start.BoostRate);
		const FRates Middle = Rates(C, RPM, Throttle, HalfRotor, HalfBoost,
			bCombustion, bBOVOpen, WastegateRotorTarget, AntiLag);
		State.Rotor = FMath::Max(0.f, State.Rotor + Step * Middle.ShaftAcceleration);
		State.ChargeBoost = FMath::Max(0.f, State.ChargeBoost + Step * Middle.BoostRate);
		State.AntiLagExhaust += Middle.AntiLagExhaust;
	}
	State.AntiLagExhaust /= NumSteps;
}

const FVehicleTurboV2Calibration& Calibrate(const FVehicleEngineTurboConfig& Config, FVehicleTurboV2Calibration& C)
{
	// An invalid reference RPM should not turn ordinary engine speeds into four
	// times the reference airflow when the runtime RPM is bounded.
	const float FullRPM = FMath::IsFinite(Config.FullBoostRPM) && Config.FullBoostRPM >= 1.f
		? FMath::Min(Config.FullBoostRPM, 100000.f) : FVehicleEngineTurboConfig{}.FullBoostRPM;
	const float StartRPM = SafeRange(Config.SpoolStartRPM, FMath::Min(1200.f, FullRPM - 1.f), 0.f, FullRPM - 1.f);
	const float TargetBoost = SafeRange(Config.MaxBoostPressure, 0.f, 0.f, 10.f);
	const float Rise = SafeRange(Config.SpoolUpDuration, 0.5f, MinimumTime, MaximumTime);
	const float Fill = SafeRange(Config.PressureBuildDuration, 0.1f, MinimumTime, MaximumTime);
	const float Vent = SafeRange(Config.PressureDecayDuration, 0.2f, MinimumTime, MaximumTime);
	const float Coast = SafeRange(Config.RotorCoastDuration, 1.2f, MinimumTime, MaximumTime);
	if (C.FullRPM == FullRPM && C.StartRPM == StartRPM && C.TargetBoost == TargetBoost
		&& C.RiseTime == Rise && C.FillTime == Fill && C.VentTime == Vent && C.CoastTime == Coast) return C;

	C.FullRPM = FullRPM;
	C.StartRPM = StartRPM;
	C.TargetBoost = TargetBoost;
	C.RiseTime = Rise;
	C.FillTime = Fill;
	C.VentTime = Vent;
	C.CoastTime = Coast;
	C.MaximumSubstep = FMath::Min(MaxSubstep, FMath::Min(FMath::Min(Rise, Fill), FMath::Min(Vent, Coast)) / 16.f);
	C.ReferenceFlow = AirPath(C, FullRPM, 1.f, TargetBoost).CylinderFlow;
	const float Headroom = FMath::Max(0.35f, 0.4f * TargetBoost);
	C.CompressorHead = TargetBoost + Headroom;
	C.CompressorConductance = C.ReferenceFlow / Headroom;
	const float EngineConductance = C.ReferenceFlow / (AmbientBar + TargetBoost);
	C.PipeCapacity = (C.CompressorConductance + EngineConductance) * Fill / Log20;
	C.ValveConductance = C.PipeCapacity * Log20 / Vent;
	C.BearingDrag = Log20 / Coast;
	C.TurbineGain = Log20 / Rise;
	C.CompressorDrag = 1.f / (C.ReferenceFlow * FMath::Max(0.35f, TargetBoost));
	C.ReferenceCompressorDrag = C.CompressorDrag * C.ReferenceFlow * TargetBoost;
	if (TargetBoost <= SMALL_NUMBER) return C;

	// Fit one gain with the valve closed, then one with the valve open.
	C.TurbineGain = FitResponse(C.TurbineGain, 0.95f, [&C, FullRPM, Rise](float Gain)
	{
		C.TurbineGain = Gain;
		FVehicleTurboV2State Trial;
		bool bOpen = false;
		bool bEvent = false;
		Advance(C, Trial, FullRPM, 1.f, true, Rise, bOpen, bEvent);
		return Trial.Rotor;
	});
	C.ValveConductance = FitResponse(C.ValveConductance, 0.95f * TargetBoost, [&C, FullRPM, TargetBoost, Vent](float Conductance)
	{
		C.ValveConductance = Conductance;
		FVehicleTurboV2State Trial;
		Trial.Rotor = 1.f;
		Trial.ChargeBoost = TargetBoost;
		bool bOpen = true;
		bool bEvent = false;
		Advance(C, Trial, FullRPM, 0.f, false, Vent, bOpen, bEvent);
		return TargetBoost - Trial.ChargeBoost;
	});
	return C;
}

float ManifoldPressure(const FVehicleTurboV2Calibration& C, float RPM, float Throttle, float ChargeBoost)
{
	const float AbsolutePressure = AirPath(C, FMath::Clamp(RPM, 0.f, 4.f * C.FullRPM), Throttle, ChargeBoost).ManifoldBar;
	return FMath::Max(0.f, AbsolutePressure) - AmbientBar;
}

float SteadyChargeBoost(const FVehicleTurboV2Calibration& C, float RPM)
{
	RPM = FMath::Clamp(RPM, 0.f, 4.f * C.FullRPM);
	if (RPM <= C.StartRPM || C.TargetBoost <= SMALL_NUMBER) return 0.f;
	const float WastegateRotorTarget = RotorForBalancedFlow(C, RPM, 1.f, C.TargetBoost);
	const auto AccelerationAtBalancedFlow = [&C, RPM, WastegateRotorTarget](float ChargeBoost)
	{
		const float Rotor = RotorForBalancedFlow(C, RPM, 1.f, ChargeBoost);
		return Rates(C, RPM, 1.f, Rotor, ChargeBoost, true, false, WastegateRotorTarget).ShaftAcceleration;
	};
	if (AccelerationAtBalancedFlow(0.f) <= 0.f) return 0.f;
	if (AccelerationAtBalancedFlow(C.TargetBoost) >= 0.f) return C.TargetBoost;
	float Low = 0.f;
	float High = C.TargetBoost;
	for (int32 Index = 0; Index < 16; ++Index)
	{
		const float Middle = 0.5f * (Low + High);
		if (AccelerationAtBalancedFlow(Middle) > 0.f) Low = Middle;
		else High = Middle;
	}
	return 0.5f * (Low + High);
}

float EffectiveThrottle(const FVehicleEngineSimState& State)
{
	// The engine's internal throttle includes the idle compensation even when
	// the driver is fully off the pedal. The air path has its own idle bypass.
	return FMath::Clamp((State.RealThrottle - State.IdleThrottle) / FMath::Max(0.001f, 1.f - State.IdleThrottle), 0.f, 1.f);
}

float TorqueGain(const FVehicleTurboV2Calibration& C, const FVehicleEngineTurboConfig& Config,
	float RPM, float Throttle, float ChargeBoost)
{
	const float Map = ManifoldPressure(C, RPM, Throttle, ChargeBoost);
	const float Baseline = ManifoldPressure(C, RPM, Throttle, 0.f);
	return SafeRange(Config.BoostEfficiency, 0.7f, 0.f, 1.f) * (Map - Baseline) / AmbientBar;
}
}
