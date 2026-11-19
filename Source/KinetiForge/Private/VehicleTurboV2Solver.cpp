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
	constexpr float MaximumModeledBoostBar = 10.f;

	float SafeRange(float Value, float Default, float Min, float Max)
	{
		return FMath::IsFinite(Value) ? FMath::Clamp(Value, Min, Max) : Default;
	}

	float AirflowRPM(float RPM)
	{
		return FMath::IsFinite(RPM) ? FMath::Max(0.f, RPM) : 0.f;
	}

	struct FAirPath
	{
		float ManifoldBar;
		float CylinderConductance;
	};

	FAirPath AirPath(const FVehicleTurboV2Calibration& C, float RPM, float Throttle, float ChargeBoost)
	{
		// Quasi-steady manifold: the throttle supplies the mass the cylinders draw.
		const float PipeBar = AmbientBar + ChargeBoost;
		if (RPM <= 0.f) return {PipeBar, 0.f};
		const float EngineConductance = RPM / C.FullRPM;
		// Scale the vacuum fraction with the square of the remaining throttle travel at the calibration RPM.
		const float VacuumFraction = C.ClosedThrottleVacuumFraction * FMath::Square(1.f - Throttle);
		const float OpenFraction = 1.f - VacuumFraction;
		const double Inlet = static_cast<double>(C.IntakeReferenceRPM) * OpenFraction;
		const double Outlet = static_cast<double>(RPM) * VacuumFraction;
		const float ThrottleTransmission = static_cast<float>(Inlet / (Inlet + Outlet));
		return {PipeBar * ThrottleTransmission, EngineConductance * ThrottleTransmission};
	}

	float CompressorFlowAboveAmbient(const FVehicleTurboV2Calibration& C, float AmbientFlow, float RotorHead, float ChargeBoost)
	{
		// The engine already draws ambient air through the intake at zero boost. Shaft head
		// adds flow above that baseline, and backpressure can reduce flow down to zero.
		return FMath::Max(-AmbientFlow, C.CompressorConductance * (RotorHead - ChargeBoost));
	}

	bool ShouldOpenBlowOffValve(const FVehicleTurboV2Calibration& C, const FVehicleTurboV2State& State,
		float RPM, float Throttle)
	{
		if (Throttle >= State.ThrottleBeforeLift || State.ChargeBoost <= KINDA_SMALL_NUMBER || C.ValveConductance <= 0.f) return false;
		const FAirPath Current = AirPath(C, RPM, Throttle, State.ChargeBoost);
		const float RotorHead = C.CompressorHead * FMath::Square(State.Rotor);
		const float AddedCompressorFlow = CompressorFlowAboveAmbient(C, Current.CylinderConductance * AmbientBar, RotorHead, State.ChargeBoost);
		if (AddedCompressorFlow <= Current.CylinderConductance * State.ChargeBoost) return false;

		const float PressureBeforeLift = AirPath(C, RPM, State.ThrottleBeforeLift, State.ChargeBoost).ManifoldBar;
		// Use the calibrated idle vacuum as the reference valve preload. Evaluate both throttle positions
		// at the current RPM and pipe pressure to isolate the pressure drop added by the whole lift.
		return PressureBeforeLift - Current.ManifoldBar > C.ClosedThrottleVacuumFraction * AmbientBar;
	}

	float RotorForBalancedFlow(const FVehicleTurboV2Calibration& C, float RPM, float Throttle, float ChargeBoost,
		float ValveConductance = 0.f)
	{
		const float CylinderConductance = AirPath(C, RPM, Throttle, ChargeBoost).CylinderConductance;
		const float AddedOutletFlow = (CylinderConductance + ValveConductance) * ChargeBoost;
		return FMath::Sqrt((ChargeBoost + AddedOutletFlow / C.CompressorConductance) / C.CompressorHead);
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
		const float CylinderConductance = AirPath(C, RPM, Throttle, ChargeBoost).CylinderConductance;
		const float AmbientFlow = CylinderConductance * AmbientBar;
		const float AddedCylinderFlow = CylinderConductance * ChargeBoost;
		const float RotorHead = C.CompressorHead * FMath::Square(Rotor);
		const float AddedCompressorFlow = CompressorFlowAboveAmbient(C, AmbientFlow, RotorHead, ChargeBoost);
		const float CompressorFlow = AmbientFlow + AddedCompressorFlow;
		const float ValveFlow = bBOVOpen ? C.ValveConductance * ChargeBoost : 0.f;

		const float Availability = FMath::Clamp((RPM - C.StartRPM) / (C.FullRPM - C.StartRPM), 0.f, 1.f);
		const float RelativeAirflow = (AmbientFlow + AddedCylinderFlow) / C.ReferenceFlow;
		// This estimates combustion drive. Motored exhaust flow still moves through the air path.
		const float CombustionDrive = bCombustion ? RelativeAirflow : 0.f;
		const float DriveAtSpeed = C.BearingDrag + C.ReferenceCompressorDrag
			+ C.TurbineGain * FMath::Max(0.f, 1.f - Rotor);
		// A bounded exhaust-energy request tapers as the shaft approaches the target.
		// At closed throttle the remaining airflow limits how much energy can be delivered.
		const float AntiLagExhaust = FMath::Min(1.f, RelativeAirflow)
			* FMath::Clamp((AntiLag.TargetRotor - Rotor) / AntiLag.SpeedDeficitForFullDrive, 0.f, 1.f);
		const float AntiLagDrive = AntiLag.MaxTurbineDrive * AntiLagExhaust;
		const float BearingDrag = C.BearingDrag * Rotor;
		// The shaft only does compression work against pressure it can produce.
		const float CompressorDrag = Rotor > 0.f
			? C.CompressorDrag * CompressorFlow * FMath::Min(ChargeBoost, RotorHead) / Rotor : 0.f;
		const float ShaftLoss = BearingDrag + CompressorDrag;
		const float AvailableDrive = Availability * CombustionDrive * DriveAtSpeed + AntiLagDrive;
		// Divert enough exhaust to approach the flow-balanced speed over a solver substep.
		// The gate can remove drive, so any excess shaft speed decays under the actual losses.
		const float DriveForTarget = ShaftLoss + (WastegateRotorTarget - Rotor) / C.MaximumSubstep;
		const float TurbineDrive = FMath::Clamp(DriveForTarget, 0.f, AvailableDrive);

		return {TurbineDrive - ShaftLoss,
			(AddedCompressorFlow - AddedCylinderFlow - ValveFlow) / C.PipeCapacity, AntiLagExhaust};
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
		Turbo.AntiLagTimeRemaining = MaxDuration;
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
	RPM = AirflowRPM(RPM);
	if (Throttle > State.PreviousThrottle) State.ThrottleBeforeLift = Throttle;
	const bool bOpenOnLift = !bBOVOpen && ShouldOpenBlowOffValve(C, State, RPM, Throttle);
	bBOVEvent |= bOpenOnLift;
	bBOVOpen = (bBOVOpen && Throttle <= State.PreviousThrottle) || bOpenOnLift;
	State.PreviousThrottle = Throttle;

	const float ValveConductance = bBOVOpen ? C.ValveConductance : 0.f;
	const float CylinderConductance = AirPath(C, RPM, Throttle, 0.f).CylinderConductance;
	const float PressureRate = (C.CompressorConductance + CylinderConductance + ValveConductance) / C.PipeCapacity;
	const float AntiLagRate = AntiLag.MaxTurbineDrive / AntiLag.SpeedDeficitForFullDrive;
	const float ShaftRate = C.BearingDrag + C.TurbineGain + AntiLagRate;
	const float StepLimit = FMath::Min(C.MaximumSubstep, 0.15f / FMath::Max(PressureRate, ShaftRate));
	const int32 NumSteps = FMath::Max(1, FMath::CeilToInt(DeltaTime / StepLimit));
	const float Step = DeltaTime / NumSteps;
	const float WastegateRotorTarget = RotorForBalancedFlow(C, RPM, Throttle, C.TargetBoost, ValveConductance);
	for (int32 Index = 0; Index < NumSteps; ++Index)
	{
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

const FVehicleTurboV2Calibration& Calibrate(const FVehicleEngineTurboConfig& Config, float EngineIdleRPM,
	FVehicleTurboV2Calibration& C)
{
	const float FullRPM = FMath::IsFinite(Config.FullBoostRPM) && Config.FullBoostRPM >= 1.f
		? FMath::Min(Config.FullBoostRPM, 100000.f) : FVehicleEngineTurboConfig{}.FullBoostRPM;
	const float StartRPM = SafeRange(Config.SpoolStartRPM, FMath::Min(1200.f, FullRPM - 1.f), 0.f, FullRPM - 1.f);
	const float TargetBoost = SafeRange(Config.MaxBoostPressure, 0.f, 0.f, MaximumModeledBoostBar);
	const float Rise = SafeRange(Config.SpoolUpDuration, 0.5f, MinimumTime, MaximumTime);
	const float Fill = SafeRange(Config.PressureBuildDuration, 0.1f, MinimumTime, MaximumTime);
	const float Vent = SafeRange(Config.PressureDecayDuration, 0.2f, MinimumTime, MaximumTime);
	const float Coast = SafeRange(Config.RotorCoastDuration, 1.2f, MinimumTime, MaximumTime);
	const float IdleVacuum = SafeRange(-Config.StaticIntakeRestriction, -FVehicleEngineTurboConfig{}.StaticIntakeRestriction, 0.f, AmbientBar);
	const float IntakeReferenceRPM = AirflowRPM(EngineIdleRPM) > 0.f ? EngineIdleRPM : FullRPM;
	const float ClosedThrottleVacuumFraction = IdleVacuum / AmbientBar;
	// The reference settings do not identify a compressor map. Use the historical
	// estimate unless the asset supplies its own pressure margin.
	constexpr float MinimumAutomaticHeadroomBar = 0.35f;
	constexpr float AutomaticHeadroomToTargetRatio = 0.4f;
	constexpr float MinimumManualHeadroomBar = 0.01f;
	const float RequestedHeadroom = Config.CompressorHeadroomBar;
	const float Headroom = FMath::IsFinite(RequestedHeadroom) && RequestedHeadroom > 0.f
		? FMath::Clamp(RequestedHeadroom, MinimumManualHeadroomBar, MaximumModeledBoostBar)
		: FMath::Max(MinimumAutomaticHeadroomBar, AutomaticHeadroomToTargetRatio * TargetBoost);
	if (C.FullRPM == FullRPM && C.StartRPM == StartRPM && C.TargetBoost == TargetBoost
		&& C.RiseTime == Rise && C.FillTime == Fill && C.VentTime == Vent && C.CoastTime == Coast
		&& C.IntakeReferenceRPM == IntakeReferenceRPM && C.ClosedThrottleVacuumFraction == ClosedThrottleVacuumFraction
		&& C.CompressorHeadroomBar == Headroom) return C;

	C.FullRPM = FullRPM;
	C.StartRPM = StartRPM;
	C.TargetBoost = TargetBoost;
	C.RiseTime = Rise;
	C.FillTime = Fill;
	C.VentTime = Vent;
	C.CoastTime = Coast;
	C.IntakeReferenceRPM = IntakeReferenceRPM;
	C.ClosedThrottleVacuumFraction = ClosedThrottleVacuumFraction;
	C.CompressorHeadroomBar = Headroom;
	C.MaximumSubstep = FMath::Min(MaxSubstep, FMath::Min(FMath::Min(Rise, Fill), FMath::Min(Vent, Coast)) / 16.f);
	const float EngineConductance = AirPath(C, FullRPM, 1.f, TargetBoost).CylinderConductance;
	C.ReferenceFlow = EngineConductance * (AmbientBar + TargetBoost);
	// Match the flow added above ambient at the full-boost reference point.
	C.CompressorHead = TargetBoost + Headroom;
	C.CompressorConductance = EngineConductance * FMath::Max(TargetBoost, SMALL_NUMBER) / Headroom;
	C.PipeCapacity = (C.CompressorConductance + EngineConductance) * Fill / Log20;
	C.ValveConductance = C.PipeCapacity * Log20 / Vent;
	C.BearingDrag = Log20 / Coast;
	C.TurbineGain = Log20 / Rise;
	// Normalize drag at the reference point, with a separate scale for low-boost setups.
	constexpr float MinimumCompressorDragReferenceBar = 0.35f;
	C.CompressorDrag = 1.f / (C.ReferenceFlow * FMath::Max(MinimumCompressorDragReferenceBar, TargetBoost));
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
	const float AbsolutePressure = AirPath(C, AirflowRPM(RPM), Throttle, ChargeBoost).ManifoldBar;
	return FMath::Max(0.f, AbsolutePressure) - AmbientBar;
}

float SteadyChargeBoost(const FVehicleTurboV2Calibration& C, float RPM)
{
	RPM = AirflowRPM(RPM);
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
