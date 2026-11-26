// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleEngineSolver.h"
#include "VehicleUtilities.h"
#include "VehicleDrivetrainMath.h"
#include "VehicleDualVolumeTurboSolver.h"
#include "VehicleTurboV15Solver.h"
#include "VehicleTurboV2Solver.h"

#include <cmath>

namespace
{
	float CalculateV15MaxTorque(const FVehicleEngineParameters& Parameters, const FVehicleEngineTurboConfig& TurboConfig,
		const FVehicleLUT<32>& TorqueLUT)
	{
		const float IdleRPM = FMath::Max(0.f, Parameters.EngineIdleRPM);
		const float MaxRPM = FMath::Max(IdleRPM, Parameters.EngineMaxRPM);
		const FVector2f CurveRPM(Parameters.EngineIdleRPM, Parameters.EngineMaxRPM);
		const bool bEnabled = VehicleTurboV15::IsEnabled(TurboConfig);
		const auto TorqueAtRPM = [&](float RPM)
		{
			const float BaseTorque = Parameters.MaxEngineTorque * TorqueLUT.FastEval(RPM, CurveRPM).Value;
			if (!bEnabled) return BaseTorque;
			const float MechanicalLoss = Parameters.StartFriction + RPM * Parameters.FrictionCoefficient;
			const float Boost = VehicleTurboV15::SteadyManifoldBoost(TurboConfig, RPM);
			return (BaseTorque + MechanicalLoss) * VehicleTurboV15::TorqueMultiplier(TurboConfig, Boost) - MechanicalLoss;
		};
		float Peak = bEnabled ? TorqueAtRPM(FMath::Clamp(TurboConfig.FullBoostRPM, IdleRPM, MaxRPM)) : 0.f;
		for (int32 Index = 0; Index < TorqueLUT.Num(); ++Index)
		{
			const float RPM = FMath::Lerp(IdleRPM, MaxRPM, static_cast<float>(Index) / (TorqueLUT.Num() - 1));
			Peak = FMath::Max(Peak, TorqueAtRPM(RPM));
		}
		if (bEnabled && TurboConfig.V15.BakedPressureCurve.IsSet())
		{
			const int32 LastSample = TurboConfig.V15.BakedPressureCurve->Num() - 1;
			for (int32 Index = 1; Index < LastSample; ++Index)
			{
				const float RPM = TurboConfig.FullBoostRPM * (static_cast<float>(Index) / LastSample);
				if (RPM > IdleRPM && RPM < MaxRPM) Peak = FMath::Max(Peak, TorqueAtRPM(RPM));
			}
		}
		return FMath::Max(0.f, Peak);
	}
}

FVehicleEngineParameters FVehicleEngineParameters::FromConfig(const FVehicleNaturallyAspiratedEngineConfig& Config)
{
	FVehicleEngineParameters Parameters;
	Parameters.MaxEngineTorque = Config.MaxEngineTorque;
	Parameters.EngineIdleRPM = Config.EngineIdleRPM;
	Parameters.EngineMaxRPM = Config.EngineMaxRPM;
	Parameters.EngineInertia = Config.EngineInertia;
	Parameters.StartFriction = Config.StartFriction;
	Parameters.FrictionCoefficient = Config.FrictionCoefficient;
	Parameters.PumpingLossCoefficient = Config.PumpingLossCoefficient;
	Parameters.IdleThrottleInterpSpeed = Config.IdleThrottleInterpSpeed;
	Parameters.RevLimiterTime = Config.RevLimiterTime;
	Parameters.MaxPowerLambda = Config.MaxPowerLambda;
	Parameters.DeceleratingLambda = Config.DeceleratingLambda;
	Parameters.UnburntFuelAccumulationRate = Config.UnburntFuelAccumulationRate;
	Parameters.bUseMechanicalIdleThrottle = Config.bUseMechanicalIdleThrottle;
	return Parameters;
}

float FVehicleEngineSolver::CalculateMaxTorque(const FVehicleEngineParameters& Parameters,
	const FVehicleEngineTurboConfig& TurboConfig)
{
	if (TurboConfig.TurboModel == EVehicleTurboModel::V15)
	{
		return CalculateV15MaxTorque(Parameters, TurboConfig, FVehicleLUT<32>(1.f));
	}
	if (TurboConfig.TurboModel == EVehicleTurboModel::DualVolume)
	{
		FVehicleDualVolumeTurboCalibration Calibration;
		return CalculateDualVolumeMaxTorque(Parameters, TurboConfig, FVehicleLUT<32>(1.f), Calibration);
	}
	if (TurboConfig.TurboModel == EVehicleTurboModel::V2)
	{
		FVehicleTurboV2Calibration Calibration;
		return CalculateMaxTorque(Parameters, TurboConfig, FVehicleLUT<32>(1.f), Calibration);
	}
	const float TurboBoost = FMath::Max(0.f, TurboConfig.MaxBoostPressure * TurboConfig.BoostEfficiency);
	return Parameters.MaxEngineTorque * (1.f + TurboBoost);
}

float FVehicleEngineSolver::CalculateMaxTorque(const FVehicleEngineParameters& Parameters,
	const FVehicleEngineTurboConfig& TurboConfig, const FVehicleLUT<32>& TorqueLUT,
	FVehicleTurboV2Calibration& TurboCalibration)
{
	if (TurboConfig.TurboModel == EVehicleTurboModel::V15)
	{
		return CalculateV15MaxTorque(Parameters, TurboConfig, TorqueLUT);
	}
	if (TurboConfig.TurboModel == EVehicleTurboModel::DualVolume)
	{
		FVehicleDualVolumeTurboCalibration Calibration;
		return CalculateDualVolumeMaxTorque(Parameters, TurboConfig, TorqueLUT, Calibration);
	}
	if (TurboConfig.TurboModel != EVehicleTurboModel::V2) return CalculateMaxTorque(Parameters, TurboConfig);
	const auto& Calibration = VehicleTurboV2::Calibrate(TurboConfig, Parameters.EngineIdleRPM, TurboCalibration);
	const float IdleRPM = FMath::Max(0.f, Parameters.EngineIdleRPM);
	const float MaxRPM = FMath::Max(IdleRPM, Parameters.EngineMaxRPM);
	const FVector2f CurveRPM(Parameters.EngineIdleRPM, Parameters.EngineMaxRPM);
	const auto TorqueAtRPM = [&](float RPM)
	{
		const float ChargeBoost = VehicleTurboV2::SteadyChargeBoost(Calibration, RPM);
		const float BoostGain = VehicleTurboV2::TorqueGain(Calibration, TurboConfig, RPM, 1.f, ChargeBoost);
		return Parameters.MaxEngineTorque * TorqueLUT.FastEval(RPM, CurveRPM).Value * (1.f + BoostGain);
	};
	float Peak = TorqueAtRPM(FMath::Clamp(Calibration.FullRPM, IdleRPM, MaxRPM));
	for (int32 Index = 0; Index < TorqueLUT.Num(); ++Index)
	{
		const float RPM = FMath::Lerp(IdleRPM, MaxRPM, static_cast<float>(Index) / (TorqueLUT.Num() - 1));
		Peak = FMath::Max(Peak, TorqueAtRPM(RPM));
	}
	return FMath::Max(0.f, Peak);
}

float FVehicleEngineSolver::CalculateDualVolumeMaxTorque(const FVehicleEngineParameters& Parameters,
	const FVehicleEngineTurboConfig& TurboConfig, const FVehicleLUT<32>& TorqueLUT,
	FVehicleDualVolumeTurboCalibration& TurboCalibration)
{
	const auto& Calibration = VehicleDualVolumeTurbo::Calibrate(TurboConfig, Parameters.EngineIdleRPM,
		TurboCalibration);
	const float IdleRPM = FMath::Max(0.f, Parameters.EngineIdleRPM);
	const float MaxRPM = FMath::Max(IdleRPM, Parameters.EngineMaxRPM);
	const FVector2f CurveRPM(Parameters.EngineIdleRPM, Parameters.EngineMaxRPM);
	float Peak = 0.f;
	for (int32 Index = 0; Index < TorqueLUT.Num(); ++Index)
	{
		const float RPM = FMath::Lerp(IdleRPM, MaxRPM, static_cast<float>(Index) / (TorqueLUT.Num() - 1));
		const auto Point = VehicleDualVolumeTurbo::SteadyOperatingPoint(Calibration, RPM);
		const float Charge = Point.ChargeRatio;
		const float Torque = Parameters.MaxEngineTorque * TorqueLUT.FastEval(RPM, CurveRPM).Value;
		const float MechFriction = Parameters.StartFriction + Parameters.FrictionCoefficient * RPM;
		const float Net = (Torque + MechFriction) * FMath::Min(Charge, 1.f) - MechFriction - Point.PumpingTorque
			+ Torque * TurboConfig.BoostEfficiency * FMath::Max(0.f, Charge - 1.f);
		Peak = FMath::Max(Peak, Net);
	}
	return Peak;
}

void FVehicleEngineSolver::EngineAcceleration(const FVehicleEngineParameters& Parameters,
	const FVehicleEngineTurboConfig& TurboConfig, const FVehicleLUT<32>& TorqueLUT,
	FVehicleEngineSimState& State, const float DeltaTime, bool& bShouldTriggerTurboBlowOffCallback)
{
	// absolut engine rpm
	float AbsolutRPM = FMath::Abs(State.EngineRPM);

	// internal friction of the engine
	float MechFriction = Parameters.StartFriction + Parameters.FrictionCoefficient * AbsolutRPM;
	float PumpingLoss = Parameters.PumpingLossCoefficient * AbsolutRPM * FMath::Clamp(1.0f - State.RealThrottle, 0.f, 1.f);
	float FrictionTorque = MechFriction + PumpingLoss;

	// check if there is combustion
	bool bCombustion = State.bFuelInjection && State.bSpark;

	// torque generated inside of the engine
	const float TorqueLUT_Value = TorqueLUT.FastEval(
		AbsolutRPM,
		FVector2f(Parameters.EngineIdleRPM, Parameters.EngineMaxRPM)
	).Value;

	float IndicatedTorque =
		State.RealThrottle * (FrictionTorque + Parameters.MaxEngineTorque * TorqueLUT_Value);

	// no combustion, no torque
	IndicatedTorque *= bCombustion;

	/********************* Turbo Charging Logic *********************/

	if (TurboConfig.TurboModel != EVehicleTurboModel::DualVolume) State.DualVolumeTurbo.bActive = false;
	if (TurboConfig.TurboModel != EVehicleTurboModel::V15 && State.TurboV15.bActive)
	{
		State.TurboV15 = {};
		State.bIsTurboBlowingOff = false;
	}
	if (TurboConfig.TurboModel == EVehicleTurboModel::DualVolume)
	{
		State.TurboV2.bActive = false;
		State.bIsAntiLagTriggered = false;
		auto& Turbo = State.DualVolumeTurbo;
		if (TurboConfig.MaxBoostPressure > 0.f && FMath::IsFinite(TurboConfig.MaxBoostPressure)
			&& VehicleDualVolumeTurbo::Calibrate(TurboConfig, Parameters.EngineIdleRPM, Turbo.Calibration).bValid)
		{
			// The calibrated idle bypass supplies air with the main throttle shut. The idle
			// controller's torque request can jump as RPM crosses idle and is not pedal travel.
			VehicleDualVolumeTurbo::Advance(Turbo, AbsolutRPM, State.RawThrottleInput, bCombustion, DeltaTime,
				bShouldTriggerTurboBlowOffCallback);
			State.bIsTurboBlowingOff = Turbo.bVenting;
			State.TurboPressure = VehicleDualVolumeTurbo::ManifoldBoost(Turbo);
			State.TurboSpool = VehicleDualVolumeTurbo::RatedSpeedFraction(Turbo);
			const float Charge = VehicleDualVolumeTurbo::ChargeRatio(Turbo);
			const float Torque = Parameters.MaxEngineTorque * TorqueLUT_Value;
			FrictionTorque = MechFriction + Turbo.PumpingTorque;
			IndicatedTorque = bCombustion ? (MechFriction + Torque) * FMath::Min(Charge, 1.f)
				+ Torque * TurboConfig.BoostEfficiency * FMath::Max(0.f, Charge - 1.f) : 0.f;
		}
		else
		{
			Turbo.bActive = false;
			State.TurboPressure = State.TurboSpool = 0.f;
			State.bIsTurboBlowingOff = false;
		}
	}
	else if (TurboConfig.TurboModel == EVehicleTurboModel::V15)
	{
		State.TurboV2.bActive = false;
		State.bIsAntiLagTriggered = false;
		auto& Turbo = State.TurboV15;
		if (VehicleTurboV15::IsEnabled(TurboConfig))
		{
			Turbo.bActive = true;
			VehicleTurboV15::Advance(TurboConfig, Turbo, Parameters.EngineIdleRPM, AbsolutRPM,
				State.RawThrottleInput, bCombustion, DeltaTime);
			IndicatedTorque *= VehicleTurboV15::TorqueMultiplier(TurboConfig, Turbo.ManifoldBoost);
		}
		else
		{
			Turbo = {};
		}
		State.TurboSpool = Turbo.Rotor;
		State.TurboPressure = Turbo.ManifoldBoost;
		State.bIsTurboBlowingOff = false;
	}
	else if (TurboConfig.TurboModel == EVehicleTurboModel::V2)
	{
		FVehicleTurboV2State& Turbo = State.TurboV2;
		State.bIsAntiLagTriggered = false;
		if (TurboConfig.MaxBoostPressure > SMALL_NUMBER && FMath::IsFinite(TurboConfig.MaxBoostPressure))
		{
			const auto& Calibration = VehicleTurboV2::Calibrate(TurboConfig, Parameters.EngineIdleRPM, Turbo.Calibration);
			const float Throttle = VehicleTurboV2::EffectiveThrottle(State);
			if (!Turbo.bActive)
			{
				// Start a different model with bounded values from the current published state.
				Turbo.Rotor = FMath::Clamp(State.TurboSpool, 0.f, 1.f);
				Turbo.ChargeBoost = FMath::Clamp(State.TurboPressure, 0.f, Calibration.TargetBoost);
				Turbo.AntiLagTimeRemaining = 0.f;
				Turbo.PreviousThrottle = Throttle;
				Turbo.ThrottleBeforeLift = Throttle;
				State.bIsTurboBlowingOff = false;
				Turbo.bActive = true;
			}
			const auto AntiLag = VehicleTurboV2::UpdateAntiLag(TurboConfig, State, AbsolutRPM, DeltaTime);
			State.bIsAntiLagTriggered = AntiLag.TargetRotor > 0.f;
			VehicleTurboV2::Advance(Calibration, Turbo, AbsolutRPM, Throttle, bCombustion, DeltaTime,
				State.bIsTurboBlowingOff, bShouldTriggerTurboBlowOffCallback, AntiLag);
			State.TurboSpool = FMath::Clamp(Turbo.Rotor, 0.f, 1.f);
			State.TurboPressure = VehicleTurboV2::ManifoldPressure(Calibration, AbsolutRPM, Throttle, Turbo.ChargeBoost);
			const float BoostGain = VehicleTurboV2::TorqueGain(Calibration, TurboConfig, AbsolutRPM, Throttle, Turbo.ChargeBoost);
			IndicatedTorque += bCombustion * Parameters.MaxEngineTorque * TorqueLUT_Value * BoostGain;
		}
		else
		{
			Turbo.bActive = false;
			State.TurboSpool = 0.f;
			State.TurboPressure = 0.f;
			State.bIsTurboBlowingOff = false;
		}
	}
	else if (TurboConfig.MaxBoostPressure > SMALL_NUMBER && Parameters.EngineIdleRPM > 0.f)
	{
		State.TurboV2.bActive = false;
		float RPMFactor = FMath::GetMappedRangeValueClamped(
			FVector2f(0.f, TurboConfig.FullBoostRPM),
			FVector2f(0.0f, 1.0f),
			AbsolutRPM
		);

		float TargetSpool = RPMFactor * State.RealThrottle;

		float MinSpoolForPositiveBoost = (TurboConfig.FullBoostRPM > SMALL_NUMBER) ? TurboConfig.SpoolStartRPM / TurboConfig.FullBoostRPM : 0.f;

		// if blow off valve closed or antt-lag triggered, interp speed = 3.f / TurboConfig.SpoolUpDuration;
		// else, interp speed = 3.f / TurboConfig.PressureDecayDuration
		float SpoolInterpSpeed = 0.f;

		// if throttle is released, blow off valve is open, target vacuum will be 0.0
		// other wise it will be related to throttle input(smaller imput -> more vacuum)
		float ManifoldVacuum = 0.f;

		State.bIsAntiLagTriggered = TurboConfig.bEnableAntiLag
			&& State.OperationMode == EVehicleEngineOperationMode::On && State.bSpark
			&& TargetSpool < State.TurboSpool
			&& AbsolutRPM > TurboConfig.AntiLagMinRPM
			&& State.TurboSpool > MinSpoolForPositiveBoost;

		// if throttle input is too small, blow off valve will be opened
		// if anti-lag is triggered, the valve should not be open
		bool bIsBlowOffValveOpen = State.RawThrottleInput <= SMALL_NUMBER && !State.bIsAntiLagTriggered;

		if (bIsBlowOffValveOpen)
		{
			SpoolInterpSpeed = (TurboConfig.PressureDecayDuration > SMALL_NUMBER) ? 3.f / TurboConfig.PressureDecayDuration : 0.f;

			// if blowing off not marked and turbo spinning fast
			if (!State.bIsTurboBlowingOff && State.TurboSpool > MinSpoolForPositiveBoost)
			{
				// trigger blow off callbacks in next game tick
				State.bIsTurboBlowingOff = true;
				bShouldTriggerTurboBlowOffCallback = true;
			}
		}
		else
		{
			State.bIsTurboBlowingOff = false;

			// if throttle is hit, blow off valve close
			SpoolInterpSpeed = (TurboConfig.SpoolUpDuration > SMALL_NUMBER) ? 3.f / TurboConfig.SpoolUpDuration : 0.f;

			const float StaticIntakeRestriction = FMath::GetMappedRangeValueClamped(
				FVector2f(0.f, Parameters.EngineIdleRPM),
				FVector2f(0.f, TurboConfig.StaticIntakeRestriction),
				State.EngineRPM
			);

			if (State.bIsAntiLagTriggered)
			{
				float ALS_TargetSpool = FMath::Sqrt(TurboConfig.AntiLagTargetPressureRatio);
				TargetSpool = FMath::Min(State.TurboSpool, ALS_TargetSpool);
			}
			else
			{
				// if the turbo rpm is too low, the intake will have restriction
				// we estimate the max restriction as vacuum pressure
				float CurrentIntakeRestriction = FMath::GetMappedRangeValueClamped(
					FVector2f(0.f, MinSpoolForPositiveBoost),
					FVector2f(StaticIntakeRestriction, 0.f),
					State.TurboSpool
				);

				ManifoldVacuum = FMath::Lerp(StaticIntakeRestriction, CurrentIntakeRestriction, State.RawThrottleInput);
			}
		}

		// get spool
		State.TurboSpool = FMath::FInterpTo(
			State.TurboSpool,
			TargetSpool,
			DeltaTime,
			SpoolInterpSpeed
		);

		// get turbo boost
		State.TurboSpool = FMath::Clamp(State.TurboSpool, 0.f, 1.f);
		float SpoolSqr = State.TurboSpool * State.TurboSpool;
		float CurrentBoost = FMath::GetMappedRangeValueClamped(
			FVector2f(MinSpoolForPositiveBoost * MinSpoolForPositiveBoost, 1.f),
			FVector2f(0.0f, TurboConfig.MaxBoostPressure),
			SpoolSqr
		);

		// get target pressure and get current pressure
		float TargetPressure = CurrentBoost + ManifoldVacuum;
		float PressureBuildSpeed = 3.f / 0.1f; // 3 / PressureBuildTime
		State.TurboPressure = FMath::FInterpTo(
			State.TurboPressure,
			TargetPressure,
			DeltaTime,
			PressureBuildSpeed
		);

		//get indicated torque
		float TorqueMultiplier = 1.f + State.TurboPressure * TurboConfig.BoostEfficiency;
		IndicatedTorque *= FMath::Max(SMALL_NUMBER, TorqueMultiplier);
	}
	else
	{
		State.TurboV2.bActive = false;
		// clear all cache if not turbo charged
		State.bIsTurboBlowingOff = false;
		State.bIsAntiLagTriggered = false;
		State.TurboPressure *= 0.9f;
		State.TurboSpool *= 0.9f;
	}

	/*************** Calculation of Angular Velocity ***************/

	// consider P1 motor
	IndicatedTorque += State.P1MotorTorque;

	// accelerate engine
	State.EngineAngularVelocity += VehicleDrivetrainMath::DivideOrDefault(DeltaTime, Parameters.EngineInertia) * (IndicatedTorque - State.LoadTorque + State.StarterMotorTorque);

	// get the direction of friction torque
	float AngVelSignWithoutFriction = FMath::Sign(State.EngineAngularVelocity);
	FrictionTorque = FrictionTorque * AngVelSignWithoutFriction;
	State.EngineAngularVelocity -= VehicleDrivetrainMath::DivideOrDefault(DeltaTime, Parameters.EngineInertia) * FrictionTorque;

	// zero cross check
	bool bCrossZero = FMath::Sign(State.EngineAngularVelocity) != AngVelSignWithoutFriction;
	if (bCrossZero)State.EngineAngularVelocity = 0.f;

	// get engine rpm
	const float RadToRPM = 30 / PI;
	State.EngineRPM = RadToRPM * State.EngineAngularVelocity;

	// get the effective engine torque (the power)
	State.EffectiveTorque = IndicatedTorque - FrictionTorque;
}

void FVehicleEngineSolver::UpdateExhaust(const FVehicleEngineParameters& Parameters,
	const FVehicleEngineExhaustConfig& ExhaustConfig, FVehicleEngineSimState& State,
	const float DeltaTime, bool& bShouldTriggerBackfiringCallback)
{
	State.BackfireIntensity = 0.f;
	if (DeltaTime <= 0.f) return;

	const float AbsoluteRPM = FMath::Abs(State.EngineRPM);
	const float NormalizedRPM = VehicleDrivetrainMath::DivideOrDefault(AbsoluteRPM, FMath::Max(0.f, Parameters.EngineMaxRPM));
	const float CylinderLoad = NormalizedRPM * FMath::Clamp(State.RealThrottle, 0.f, 1.f);
	const bool bLegacyAntiLag = State.bIsAntiLagTriggered && !State.TurboV2.bActive;
	const bool bCylinderCombustion = State.bFuelInjection && State.bSpark;

	// Legacy ALS contributes directly to the exhaust, independently of cylinder injection.
	float UnburntFuelFlow = bLegacyAntiLag ? FMath::Square(State.TurboSpool) : 0.f;
	if (State.bFuelInjection)
	{
		const bool bIsDecelerating = State.EffectiveTorque < 0.f
			&& AbsoluteRPM > Parameters.EngineIdleRPM * 1.5f
			&& AbsoluteRPM < Parameters.EngineMaxRPM;
		const float TargetLambda = bIsDecelerating ? Parameters.DeceleratingLambda
			: FMath::GetMappedRangeValueClamped(FVector2f(0.8f, 0.9f),
				FVector2f(1.f, Parameters.MaxPowerLambda), State.RawThrottleInput);
		const float UnburntFraction = bCylinderCombustion ? FMath::Clamp(1.f - TargetLambda, 0.f, 1.f) : 1.f;
		UnburntFuelFlow += CylinderLoad * UnburntFraction;
	}
	const float UnburntFuelRate = FMath::Max(0.f, Parameters.UnburntFuelAccumulationRate) * UnburntFuelFlow;

	// Turning cylinders can clear residual fuel with the injectors off. RPM is a flow proxy for the effect.
	const float ScavengingRate = FMath::Max(0.f, ExhaustConfig.ExhaustScavengingStrength) * NormalizedRPM;
	const float PurgedFraction = -std::expm1(-ScavengingRate * DeltaTime);
	const float FuelFillTime = ScavengingRate > 0.f ? PurgedFraction / ScavengingRate : DeltaTime;
	State.UnburntFuelBuffer = FMath::Max(0.f, State.UnburntFuelBuffer) * (1.f - PurgedFraction)
		+ UnburntFuelRate * FuelFillTime;

	const float CylinderHeat = bCylinderCombustion ? CylinderLoad : 0.f;
	const float AntiLagHeat = State.TurboV2.bActive ? State.TurboV2.AntiLagExhaust : 0.f;
	const float TargetHeat = FMath::Clamp(CylinderHeat + AntiLagHeat, 0.f, 1.f);
	const float HeatRate = TargetHeat > State.ExhaustHeat ? ExhaustConfig.HeatUpRate : ExhaustConfig.CoolDownRate;
	const float HeatAlpha = HeatRate > 0.f ? -std::expm1(-HeatRate * DeltaTime) : 1.f;
	State.ExhaustHeat = FMath::Lerp(State.ExhaustHeat, TargetHeat, HeatAlpha);

	if (State.ExhaustHeat > ExhaustConfig.FlashPoint && State.UnburntFuelBuffer > ExhaustConfig.PopFuelThreshold)
	{
		const float FlameFuel = FMath::Max(ExhaustConfig.PopFuelThreshold, ExhaustConfig.FlameFuelThreshold);
		const float FuelAbovePop = State.UnburntFuelBuffer - ExhaustConfig.PopFuelThreshold;
		const float BurnFraction = FMath::Clamp(
			VehicleDrivetrainMath::DivideOrDefault(FuelAbovePop, FlameFuel - ExhaustConfig.PopFuelThreshold, 1.f),
			0.f, 1.f);
		const float BurnedFuel = State.UnburntFuelBuffer * BurnFraction;
		const float Intensity = VehicleDrivetrainMath::DivideOrDefault(BurnedFuel, FlameFuel, BurnFraction);

		// Keep the authored chance at the sample project's original physics rate.
		constexpr float IgnitionReferenceHz = 30.f;
		const float ReferenceChance = FMath::Clamp(ExhaustConfig.IgnitionProbability * Intensity, 0.f, 1.f);
		const float Chance = ReferenceChance < 1.f
			? -std::expm1(std::log1p(-ReferenceChance) * (DeltaTime * IgnitionReferenceHz)) : 1.f;
		if (Chance > 0.f && FMath::FRand() < Chance)
		{
			State.BackfireIntensity = Intensity;
			State.UnburntFuelBuffer -= BurnedFuel;
			State.ExhaustHeat += ExhaustConfig.BackfireHeatSpike * Intensity;
			bShouldTriggerBackfiringCallback = true;
		}
	}

	State.ExhaustHeat = FMath::Clamp(State.ExhaustHeat, 0.f, 1.f);
}

float FVehicleEngineSolver::EstimateThrottleForTorque(const FVehicleEngineParameters& Parameters,
	const FVehicleEngineSimState& State, const FVehicleLUT<32>& TorqueLUT,
	const float TargetEffectiveTorque)
{
	const float RPM = FMath::Abs(State.EngineRPM);

	const float MechFriction = Parameters.StartFriction + Parameters.FrictionCoefficient * RPM;
	const float PumpingLossAtClosedThrottle = Parameters.PumpingLossCoefficient * RPM;
	const float TorqueCurveValue = TorqueLUT.FastEval(RPM,
		FVector2f(Parameters.EngineIdleRPM, Parameters.EngineMaxRPM)).Value;
	const float CurveTorque = Parameters.MaxEngineTorque * TorqueCurveValue;

	// We want:
	// EffectiveTorque = IndicatedTorque - FrictionTorque = TargetEffectiveTorque
	//
	// FrictionTorque(t) = MechFriction + PumpingLossAtClosedThrottle * (1 - t)
	// IndicatedTorque(t) = t * (FrictionTorque(t) + CurveTorque)
	//
	// Solve:
	// t * (MechFriction + PumpingLossAtClosedThrottle * (1 - t) + CurveTorque)
	// - (MechFriction + PumpingLossAtClosedThrottle * (1 - t))
	// = TargetEffectiveTorque

	const float P = PumpingLossAtClosedThrottle;
	const float B = MechFriction + CurveTorque + 2.f * P;
	const float C = TargetEffectiveTorque + MechFriction + P;
	float RequiredThrottle = 1.f;

	if (P > SMALL_NUMBER)
	{
		const float Discriminant = B * B - 4.f * P * C;
		if (Discriminant > 0.f)
		{
			// smaller root is the physically useful one in [0, 1]
			RequiredThrottle = (B - FMath::Sqrt(Discriminant)) / (2.f * P);
		}
	}
	else
	{
		// no pumping-loss dependency on throttle
		RequiredThrottle = VehicleDrivetrainMath::DivideOrDefault(C, MechFriction + CurveTorque, 1.f);
	}

	return FMath::Clamp(RequiredThrottle, 0.f, 1.f);
}

void FVehicleEngineSolver::UpdatePhysics(const FVehicleEngineParameters& Parameters,
	const FVehicleEngineTurboConfig& TurboConfig, const FVehicleEngineExhaustConfig& ExhaustConfig,
	const FVehicleLUT<32>& TorqueLUT, FVehicleEngineSimState& State,
	const float DeltaTime, const float Throttle, const float LoadTorque, const bool bDisableSpark,
	bool& bShouldTriggerTurboBlowOffCallback, bool& bShouldTriggerBackfiringCallback)
{
	State.RawThrottleInput = FMath::Clamp(Throttle, 0.f, 1.f);
	State.LoadTorque = LoadTorque;

	// get torque required to start engine
	State.TorqueRequiredToStartEngine = Parameters.StartFriction + Parameters.EngineIdleRPM * Parameters.FrictionCoefficient;

	//check if idle rpm is valid
	if (Parameters.EngineIdleRPM > 0)
	{
		// 0.7 is a magic number
		State.EngineOffRPM = 0.7f * Parameters.EngineIdleRPM;

		State.IdleThrottle = Parameters.bUseMechanicalIdleThrottle ? FMath::Clamp(
			VehicleDrivetrainMath::DivideOrDefault(State.TorqueRequiredToStartEngine,
				State.TorqueRequiredToStartEngine + Parameters.MaxEngineTorque * TorqueLUT.FastEval(0.f).Value),
			0.f, 1.f) : 0.f;
	}
	else
	{
		State.IdleThrottle = 0;
		State.EngineOffRPM = -BIG_NUMBER;
	}

	// true if rpm > max rpm
	const bool bOverRedline = State.EngineRPM > Parameters.EngineMaxRPM;

	switch (State.OperationMode)
	{
	case EVehicleEngineOperationMode::On:
		// enable fuel injection and spark if there's throttle input
		// the fuel injection and spark might be disabled in certain conditions
		State.bFuelInjection = State.RawThrottleInput > SMALL_NUMBER;

		if (bOverRedline && !State.bRevLimiterActive)
		{
			State.RevLimiterTimer = 0.f;
		}
		// The timer records completed cut time. Allow for float rounding at the substep boundary.
		State.bRevLimiterActive = bOverRedline || (State.bRevLimiterActive
			&& State.RevLimiterTimer + SMALL_NUMBER < Parameters.RevLimiterTime);
		if (State.bRevLimiterActive)
		{
			State.RevLimiterTimer = FMath::Min(State.RevLimiterTimer + DeltaTime, Parameters.RevLimiterTime);
		}
		State.bSpark = !State.bRevLimiterActive;

		//check if engine is idling
		if (State.EngineRPM < Parameters.EngineIdleRPM && Parameters.EngineIdleRPM > 0.f)
		{
			// if rpm is too low
			// interp the throttle to 1
			// and request spark and fuel
			// to maintain the rpm
			State.RealThrottle = FMath::FInterpTo(State.RealThrottle, 1.f, DeltaTime,
				Parameters.IdleThrottleInterpSpeed);

			const float PositiveLoadTorque = FMath::Max(0.f, State.LoadTorque);
			const float RequiredThrottleByLoad = EstimateThrottleForTorque(
				Parameters, State, TorqueLUT, PositiveLoadTorque);
			State.RealThrottle = FMath::Max(RequiredThrottleByLoad, State.RealThrottle);
			if (!Parameters.bUseMechanicalIdleThrottle)
			{
				State.RealThrottle = FMath::Max(State.RawThrottleInput, State.RealThrottle);
			}
			State.bFuelInjection = State.bSpark = true;
		}
		else
		{
			const float FloatingErrorTolerance = 1e-3f;
			State.RealThrottle = Parameters.bUseMechanicalIdleThrottle
				? FMath::Lerp(State.IdleThrottle - FloatingErrorTolerance, 1.f, State.RawThrottleInput)
				: State.RawThrottleInput;
		}

		// check if engine is off
		if (State.EngineRPM <= State.EngineOffRPM)
		{
			State.OperationMode = EVehicleEngineOperationMode::Off;
			State.bFuelInjection = State.bSpark = false;
		}
		break;
	case EVehicleEngineOperationMode::Off:
		State.bFuelInjection = State.bSpark = false;
		if (State.EngineRPM > State.EngineOffRPM)
		{
			State.OperationMode = EVehicleEngineOperationMode::On;
			State.bFuelInjection = State.bSpark = true;
		}
		break;
	case EVehicleEngineOperationMode::Starting:
		State.RealThrottle = FMath::Lerp(State.IdleThrottle, 1.f, State.RawThrottleInput);
		State.bFuelInjection = State.bSpark = true;
		//check if engine is started
		if (State.EngineRPM > FMath::Min(1.5 * Parameters.EngineIdleRPM, 0.9 * Parameters.EngineMaxRPM))
		{
			State.OperationMode = EVehicleEngineOperationMode::On;
			State.StarterMotorTorque = 0.f;
		}
		else
		{
			State.StarterMotorTorque += DeltaTime * State.TorqueRequiredToStartEngine * 10;
		}
		break;
	case EVehicleEngineOperationMode::Shutting:
		State.StarterMotorTorque = 0.f;
		State.bFuelInjection = false;
		if (State.EngineRPM <= State.EngineOffRPM)
		{
			State.OperationMode = EVehicleEngineOperationMode::Off;
		}
		break;
	default:
		State.OperationMode = EVehicleEngineOperationMode::On;
		break;
	}

	if (State.OperationMode != EVehicleEngineOperationMode::On)
	{
		State.bRevLimiterActive = false;
	}
	// Apply the cuts after startup and idle have made their requests.
	State.bSpark = State.bSpark && !bDisableSpark && !State.bRevLimiterActive;
	EngineAcceleration(Parameters, TurboConfig, TorqueLUT, State, DeltaTime, bShouldTriggerTurboBlowOffCallback);
	UpdateExhaust(Parameters, ExhaustConfig, State, DeltaTime, bShouldTriggerBackfiringCallback);
}

EVehicleEngineOperationMode FVehicleEngineSolver::StartVehicleEngine(FVehicleEngineSimState& State)
{
	switch (State.OperationMode)
	{
	case EVehicleEngineOperationMode::On:
		break;
	case EVehicleEngineOperationMode::Off:State.OperationMode = EVehicleEngineOperationMode::Starting;
		break;
	case EVehicleEngineOperationMode::Starting:
		break;
	case EVehicleEngineOperationMode::Shutting://State = EVehicleEngineState::Starting;
		break;
	default:
		break;
	}
	return State.OperationMode;
}

EVehicleEngineOperationMode FVehicleEngineSolver::ShutdownVehicleEngine(FVehicleEngineSimState& State)
{
	switch (State.OperationMode)
	{
	case EVehicleEngineOperationMode::On:State.OperationMode = EVehicleEngineOperationMode::Shutting;
		break;
	case EVehicleEngineOperationMode::Off:
		break;
	case EVehicleEngineOperationMode::Starting://State = EVehicleEngineState::Shutting;
		break;
	case EVehicleEngineOperationMode::Shutting:
		break;
	default:
		break;
	}
	return State.OperationMode;
}
