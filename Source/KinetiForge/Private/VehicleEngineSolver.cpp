// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleEngineSolver.h"
#include "VehicleUtilities.h"
#include "VehicleDrivetrainMath.h"
#include "VehicleTurboSolver.h"

#include <cmath>

namespace
{
	template <typename FEvaluate>
	float FindTorquePeakOnSegment(const FEvaluate& Evaluate)
	{
		const double Left = Evaluate(0.);
		const double First = Evaluate(1. / 3.);
		const double Second = Evaluate(2. / 3.);
		const double Right = Evaluate(1.);
		float Peak = static_cast<float>(FMath::Max(Left, Right));

		// In this segment torque is at most cubic. Fit its derivative using four
		// equally spaced evaluations, then check any stationary points inside it.
		const double FirstDifference = First - Left;
		const double SecondDifference = Second - First - FirstDifference;
		const double ThirdDifference = Right - Second - (Second - First) - SecondDifference;
		const double A = ThirdDifference / 2.;
		const double B = SecondDifference - ThirdDifference;
		const double C = FirstDifference - SecondDifference / 2. + ThirdDifference / 3.;
		const auto Check = [&](double Sample)
		{
			if (Sample > 0. && Sample < 3.) Peak = FMath::Max(Peak, Evaluate(Sample / 3.));
		};
		if (FMath::IsNearlyZero(A))
		{
			if (!FMath::IsNearlyZero(B)) Check(-C / B);
		}
		else
		{
			const double Discriminant = B * B - 4. * A * C;
			if (Discriminant >= 0.)
			{
				const double Root = std::sqrt(Discriminant);
				Check((-B - Root) / (2. * A));
				Check((-B + Root) / (2. * A));
			}
		}
		return Peak;
	}

	float CalculateBoostedMaxTorque(const FVehicleEngineParameters& Parameters, const FVehicleEngineTurboConfig& TurboConfig,
		const FVehicleLUT<32>& TorqueLUT)
	{
		const float IdleRPM = FMath::Max(0.f, Parameters.EngineIdleRPM);
		const float MaxRPM = FMath::Max(IdleRPM, Parameters.EngineMaxRPM);
		const FVector2f CurveRPM(Parameters.EngineIdleRPM, Parameters.EngineMaxRPM);
		const auto TorqueAtRPM = [&](float RPM)
		{
			const float BaseTorque = Parameters.MaxEngineTorque * TorqueLUT.FastEval(RPM, CurveRPM).Value;
			const float MechanicalLoss = Parameters.StartFriction + RPM * Parameters.FrictionCoefficient;
			const float Boost = VehicleTurbo::SteadyManifoldBoost(TurboConfig, RPM);
			return VehicleTurbo::ApplyBoostToTorque(TurboConfig, BaseTorque + MechanicalLoss, Boost) - MechanicalLoss;
		};

		TArray<float, TInlineAllocator<128>> Breakpoints;
		for (int32 Index = 0; Index < TorqueLUT.Num(); ++Index)
		{
			Breakpoints.Add(FMath::Lerp(IdleRPM, MaxRPM, static_cast<float>(Index) / (TorqueLUT.Num() - 1)));
		}
		const auto AddBreakpoint = [&](float RPM)
		{
			if (RPM > IdleRPM && RPM < MaxRPM) Breakpoints.Add(RPM);
		};
		const float BoostStartRPM = VehicleTurbo::RPMForFullPedalCurveInput(TurboConfig, 0.f);
		AddBreakpoint(BoostStartRPM);
		AddBreakpoint(TurboConfig.FullBoostRPM);

		const auto& PressureCurve = TurboConfig.BakedPressureCurve;
		if (PressureCurve.IsSet())
		{
			const int32 Last = PressureCurve->Num() - 1;
			for (int32 Index = 1; Index <= Last; ++Index)
			{
				const auto AddRotorBreakpoint = [&](float Sample)
				{
					AddBreakpoint(VehicleTurbo::RPMForFullPedalCurveInput(TurboConfig, Sample / Last));
				};
				AddRotorBreakpoint(static_cast<float>(Index));
				const float Left = PressureCurve->GetSample(Index - 1);
				const float Right = PressureCurve->GetSample(Index);
				for (const float Limit : {0.f, 1.f})
				{
					if (Limit > FMath::Min(Left, Right) && Limit < FMath::Max(Left, Right))
					{
						AddRotorBreakpoint(Index - 1 + (Limit - Left) / (Right - Left));
					}
				}
			}
		}
		Breakpoints.Sort();

		float Peak = TorqueAtRPM(IdleRPM);
		for (int32 Index = 1; Index < Breakpoints.Num(); ++Index)
		{
			const float Low = Breakpoints[Index - 1];
			const float High = Breakpoints[Index];
			if (Low == High) continue;

			// A custom pressure segment is linear in effective shaft speed. The engine
			// torque ramp on that same interval is quadratic in effective shaft speed.
			const bool bUseCurveInput = PressureCurve.IsSet() && Low >= BoostStartRPM && High <= TurboConfig.FullBoostRPM
				&& FMath::IsFinite(PressureCurve->FastEval(
					VehicleTurbo::FullPedalCurveInput(TurboConfig, (Low + High) * 0.5f)).Value);
			const double Start = bUseCurveInput ? VehicleTurbo::FullPedalCurveInput(TurboConfig, Low) : Low;
			const double End = bUseCurveInput ? VehicleTurbo::FullPedalCurveInput(TurboConfig, High) : High;
			Peak = FMath::Max(Peak, FindTorquePeakOnSegment([&](double Alpha)
			{
				if (Alpha == 0.) return TorqueAtRPM(Low);
				if (Alpha == 1.) return TorqueAtRPM(High);
				const float Sample = static_cast<float>(FMath::Lerp(Start, End, Alpha));
				return TorqueAtRPM(bUseCurveInput ? VehicleTurbo::RPMForFullPedalCurveInput(TurboConfig, Sample) : Sample);
			}));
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
	const FVehicleEngineTurboConfig& TurboConfig, const FVehicleLUT<32>& TorqueLUT)
{
	if (!VehicleTurbo::IsEnabled(TurboConfig)) return FMath::Max(0.f, Parameters.MaxEngineTorque);
	return CalculateBoostedMaxTorque(Parameters, TurboConfig, TorqueLUT);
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

	auto& Turbo = State.Turbo;
	State.bIsAntiLagTriggered = false;
	if (VehicleTurbo::IsEnabled(TurboConfig))
	{
		VehicleTurbo::Advance(TurboConfig, State, Parameters.EngineIdleRPM, AbsolutRPM,
			bCombustion, DeltaTime, bShouldTriggerTurboBlowOffCallback);
		IndicatedTorque = VehicleTurbo::ApplyBoostToTorque(TurboConfig, IndicatedTorque, Turbo.ManifoldBoost);
	}
	else
	{
		Turbo = {};
	}
	State.TurboSpool = Turbo.Rotor;
	State.TurboPressure = Turbo.ManifoldBoost;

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
	const bool bCylinderCombustion = State.bFuelInjection && State.bSpark;

	float UnburntFuelFlow = State.Turbo.AntiLagExhaust;
	if (State.bFuelInjection)
	{
		const bool bIsDecelerating = State.EffectiveTorque < 0.f
			&& AbsoluteRPM > Parameters.EngineIdleRPM * 1.5f
			&& AbsoluteRPM < Parameters.EngineMaxRPM;
		const float TargetLambda = bIsDecelerating ? Parameters.DeceleratingLambda
			: FMath::GetMappedRangeValueClamped(FVector2f(0.8f, 0.9f),
				FVector2f(1.f, Parameters.MaxPowerLambda), State.RawThrottleInput);
		const float UnburntFraction = bCylinderCombustion ? FMath::Clamp(1.f - TargetLambda, 0.f, 1.f) : 1.f;
		// During a fueled spark cut, ALS uses the fuel already passing through the cylinders.
		const float CylinderFuel = CylinderLoad * UnburntFraction;
		UnburntFuelFlow = State.bSpark ? UnburntFuelFlow + CylinderFuel : FMath::Max(UnburntFuelFlow, CylinderFuel);
	}
	const float UnburntFuelRate = FMath::Max(0.f, Parameters.UnburntFuelAccumulationRate) * UnburntFuelFlow;

	// Turning cylinders can clear residual fuel with the injectors off. RPM is a flow proxy for the effect.
	const float ScavengingRate = FMath::Max(0.f, ExhaustConfig.ExhaustScavengingStrength) * NormalizedRPM;
	const float PurgedFraction = -std::expm1(-ScavengingRate * DeltaTime);
	const float FuelFillTime = ScavengingRate > 0.f ? PurgedFraction / ScavengingRate : DeltaTime;
	State.UnburntFuelBuffer = FMath::Max(0.f, State.UnburntFuelBuffer) * (1.f - PurgedFraction)
		+ UnburntFuelRate * FuelFillTime;

	const float CylinderHeat = bCylinderCombustion ? CylinderLoad : 0.f;
	const float TargetHeat = FMath::Clamp(CylinderHeat + State.Turbo.AntiLagExhaust, 0.f, 1.f);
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
