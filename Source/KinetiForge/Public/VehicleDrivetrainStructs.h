// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "VehicleUtilities.h"
#include "VehicleDrivetrainStructs.generated.h"

/*****************************ENGINE******************************/

UENUM(BlueprintType)
enum class EVehicleEngineOperationMode : uint8
{
	On  UMETA(DisplayName = "EngineON"),
	Off UMETA(DisplayName = "EngineOFF"),
	Starting    UMETA(DisplayName = "EngineSTARTING"),
	Shutting    UMETA(DisplayName = "EngineSHUTTING")
};

USTRUCT(BlueprintType, Blueprintable)
struct KINETIFORGE_API FVehicleNaturallyAspiratedEngineConfig
{
	GENERATED_USTRUCT_BODY()

	/** Naturally aspirated torque scale in Nm. Higher values give more torque across the torque curve. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0"))
	float MaxEngineTorque = 400.f;

	/**
	* X is engine RPM. Y is the multiplier on MaxEngineTorque at full throttle before turbo boost.
	* The engine samples the curve between EngineIdleRPM and EngineMaxRPM.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0"))
	UCurveFloat* EngineTorqueCurve = nullptr;

	/** RPM below which idle control helps the engine recover. Zero disables idle control. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0"))
	float EngineIdleRPM = 900.f;

	/** Engine redline in RPM. Raising it lets the engine rev higher before spark cut. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0"))
	float EngineMaxRPM = 6000.f;

	/** Rotational inertia in kg m². More inertia slows changes in RPM. Less makes the engine rev and drop RPM faster. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0"))
	float EngineInertia = 0.2f;

	/**
	* Mechanical friction torque at zero RPM, in Nm. Raising it increases the torque needed to start the engine.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0"))
	float StartFriction = 50.f;

	/**
	* Additional mechanical friction torque per RPM. Raising it increases drag, especially at high RPM.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0"))
	float FrictionCoefficient = 0.005f;

	/**
	* Pumping loss in Nm per RPM with the throttle closed. Raising it increases engine braking on lift.
	* The loss fades as the throttle opens.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0"))
	float PumpingLossCoefficient = 0.005f;

	/** Throttle opening response below idle. Larger positive values react faster. Zero applies the target immediately. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0", AdvancedDisplay))
	float IdleThrottleInterpSpeed = 1.f;

	/** Minimum spark cut in seconds from the first step above redline. Spark also requires RPM to return to redline or below. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0", AdvancedDisplay))
	float RevLimiterTime = 0.05f;

	/**
	* Mixture setting at high throttle. Below 1 is richer.
	* Lower values send more unburnt fuel into the exhaust during high-throttle combustion.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0", AdvancedDisplay))
	float MaxPowerLambda = 0.85f;

	/**
	* Mixture setting when the engine is slowing the vehicle. Below 1 is richer.
	* Lower values leave more unburnt fuel in the exhaust when fuel is still being injected.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0", AdvancedDisplay))
	float DeceleratingLambda = 0.9f;

	/** How quickly unburnt fuel builds up in the exhaust. Raise it to fill the buffer faster. Zero stops accumulation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EngineSetup", meta = (ClampMin = "0.0", AdvancedDisplay))
	float UnburntFuelAccumulationRate = 2.f;

	/** Preserve the built-in throttle opening with the pedal released. Turn off to let the throttle close above idle. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "EngineSetup")
	bool bUseMechanicalIdleThrottle = true;
};

USTRUCT(BlueprintType, Blueprintable)
struct KINETIFORGE_API FVehicleEngineTurboConfig
{
	GENERATED_USTRUCT_BODY()

	/** Maximum boost in gauge bar at full shaft speed. Zero disables the turbo. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turbo", meta = (ClampMin = "0.0", DisplayName = "Boost Target (bar)"))
	float MaxBoostPressure = 0.f;

	/** Steady full-pedal RPM where positive boost starts. The shaft can spin below this speed. Set to zero for a ramp from rest. Keep below Full Boost RPM. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turbo", meta = (ClampMin = "0.0"))
	float BoostStartRPM = 1200.f;

	/** RPM at which sustained full pedal targets full shaft speed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turbo", meta = (ClampMin = "0.0"))
	float FullBoostRPM = 3500.f;

	/**
	* Time in seconds for the rotor to complete about 95% of its reference rise at full throttle.
	* Shorter times make the rotor respond faster. Longer times give a slower build-up.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turbo", meta = (ClampMin = "0.0"))
	float SpoolUpDuration = 0.5f;

	/**
	* Scales how much torque the engine gains from the same boost. More gives more boost torque.
	* It also scales torque lost to intake vacuum.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turbo", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float BoostEfficiency = 0.7f;

	/**
	 * Seconds to complete 95% of a manifold pressure change. Applies to both rising and falling pressure.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turbo", meta = (ClampMin = "0.01", ClampMax = "10.0", Units = "s"))
	float PressureResponseTime = 0.1f;

	/**
	 * Time in seconds for the rotor to lose 95% of its starting speed under bearing drag alone.
	 * Higher values let the rotor coast longer when exhaust drive drops. Lower values make it slow down faster.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turbo", meta = (ClampMin = "0.01", ClampMax = "10.0", Units = "s"))
	float RotorCoastDuration = 1.2f;

	/** Seconds for exhaust drive to respond by 95% to RPM or combustion changes. Zero gives immediate response. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turbo", meta = (ClampMin = "0.0", UIMax = "0.25", Units = "s"))
	float ExhaustDriveResponseTime = 0.05f;

	/** Maps effective shaft speed above boost onset to a fraction of maximum boost. The endpoints are pinned at (0, 0) and (1, 1). An empty curve uses squared effective speed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turbo")
	FRuntimeFloatCurve PressureCurve;

	/** Reference manifold vacuum in gauge bar at idle with the pedal fully released and zero boost. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Turbo", meta = (ClampMin = "-1.0", ClampMax = "0.0"))
	float StaticIntakeRestriction = -0.2f;

	/** Enables anti-lag on lift and during shift or limiter spark cuts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Anti-Lag")
	bool bEnableAntiLag = false;

	/**
	* Fraction of target boost used to request a shaft speed during anti-lag.
	* On lift, the shaft can hold its current speed. During a fueled spark cut it can spool
	* toward the request within the current RPM and pedal limits. Zero disables anti-lag.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Anti-Lag", meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "bEnableAntiLag", EditConditionHides))
	float AntiLagTargetPressureRatio = 0.9f;

	/**
	* Minimum engine RPM for anti-lag. Raising it restricts anti-lag to higher RPM.
	* Lowering it lets anti-lag work further down the rev range when the other conditions are met.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Anti-Lag", meta = (ClampMin = "0.0", EditCondition = "bEnableAntiLag", EditConditionHides))
	float AntiLagMinRPM = 2000.f;

	/** Maximum hold time in seconds from an armed lift or spark cut. Zero disables anti-lag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Anti-Lag", meta = (ClampMin = "0.0", Units = "s", EditCondition = "bEnableAntiLag", EditConditionHides))
	float AntiLagMaxDuration = 1.f;

	/**
	 * Minimum accelerator position to prepare anti-lag, from 0 to 1. For example, 0.5 means half pedal.
	 * Lower values let it prepare on lighter throttle. Higher values require more pedal.
	 * Arming requires cylinder fuel, spark, and RPM above the minimum. The armed state survives a gradual lift.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Anti-Lag", meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "bEnableAntiLag", EditConditionHides))
	float AntiLagArmingThrottle = 0.50f;

	/**
	 * Maximum accelerator position for lift activation, from 0 to 1. Fueled spark cuts can activate above it.
	 * Lower values require a deeper lift. Higher values let it engage with more pedal still applied.
	 * Set it below the arming position. The hold continues at or below this position, including with cylinder fuel cut.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Anti-Lag", meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "bEnableAntiLag", EditConditionHides))
	float AntiLagActivationThrottle = 0.10f;

	/** Allows the Blueprint blow-off event to fire as the pedal crosses the release position with sufficient outlet pressure. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blow-Off")
	bool bEnableBlowOffEvent = true;

	/** Pedal position the driver crosses on release. Zero uses a fully released pedal. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blow-Off", meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "bEnableBlowOffEvent"))
	float BlowOffReleasePedal = 0.f;

	/** Minimum estimated outlet gauge pressure in bar when the pedal crosses the release position. Zero allows any positive pressure. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blow-Off", meta = (ClampMin = "0.0", DisplayName = "Blow-Off Minimum Charge Pressure (bar)", EditCondition = "bEnableBlowOffEvent"))
	float BlowOffMinimumChargePressure = 0.f;

	/** Bake the authored pressure curve on the game thread before passing it to the solver. */
	void PostSerialize(const FArchive& Ar);
	void BakePressureCurve();

	// Load-only fields. A negative sentinel distinguishes missing tags from explicit zeroes.
	UPROPERTY()
	float SpoolStartRPM_DEPRECATED = -1.f;

	UPROPERTY()
	float PressureBuildDuration_DEPRECATED = -1.f;

	TOptional<FVehicleLUT<32>> BakedPressureCurve;
};

template<>
struct TStructOpsTypeTraits<FVehicleEngineTurboConfig> : TStructOpsTypeTraitsBase2<FVehicleEngineTurboConfig>
{
	enum { WithPostSerialize = true };
};

struct FVehicleTurboAntiLagState
{
	bool bArmed = false;
	float TimeRemaining = 0.f;
	float RotorAtActivation = 0.f;
};

struct FVehicleTurboState
{
	FVehicleTurboAntiLagState AntiLag;
	// Relative to the drive needed for full boost. May exceed one above FullBoostRPM.
	float ExhaustDriveRatio = 0.f;
	float AntiLagExhaust = 0.f;
	float Rotor = 0.f;
	float ManifoldBoost = 0.f;
	float CompressorBoost = 0.f; // Outlet pressure estimate from current shaft speed, in gauge bar.
	float PreviousPedal = 0.f;
};

USTRUCT(BlueprintType)
struct KINETIFORGE_API FVehicleEngineExhaustConfig
{
	GENERATED_USTRUCT_BODY()

	/** How quickly exhaust flow clears unburnt fuel. Higher values leave less fuel for pops. Lower values let it linger. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ExhaustSetup", meta = (ClampMin = "0.0", AdvancedDisplay))
	float ExhaustScavengingStrength = 2.f;

	/** How quickly exhaust heat rises toward its current target. Larger positive values heat it faster. Zero applies the target immediately. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ExhaustSetup", meta = (ClampMin = "0.0", AdvancedDisplay))
	float HeatUpRate = 0.5f;

	/** How quickly exhaust heat falls toward its current target. Larger positive values cool it faster. Zero applies the target immediately. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ExhaustSetup", meta = (ClampMin = "0.0", AdvancedDisplay))
	float CoolDownRate = 0.2f;

	/** Minimum exhaust heat for a pop, on a 0 to 1 scale. Raise it to require hotter exhaust. Lower it to allow pops sooner. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ExhaustSetup", meta = (ClampMin = "0.0", ClampMax = "1.0", AdvancedDisplay))
	float FlashPoint = 0.5f;

	/**
	 * Ignition chance over 1/30 second at backfire intensity 1, once heat and fuel thresholds are met.
	 * The solver adjusts this chance to the elapsed time. Higher values make pops more frequent. Zero disables ignition.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ExhaustSetup", meta = (ClampMin = "0.0", ClampMax = "1.0", AdvancedDisplay))
	float IgnitionProbability = 0.1f;

	/** Unburnt fuel required before a pop can occur. Lower values allow pops with less fuel. Higher values delay them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ExhaustSetup", meta = (ClampMin = "0.0", AdvancedDisplay))
	float PopFuelThreshold = 0.2f;

	/**
	 * Unburnt fuel level that gives backfire intensity 1, the flame threshold for effects.
	 * Lower it for stronger pops and easier flames. Higher values require more fuel. Keep it above PopFuelThreshold.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ExhaustSetup", meta = (ClampMin = "0.0", AdvancedDisplay))
	float FlameFuelThreshold = 0.25f;

	/** Heat added by a backfire at intensity 1. Higher values keep the exhaust hotter between pops. Zero removes the heat spike. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ExhaustSetup", meta = (ClampMin = "0.0", AdvancedDisplay))
	float BackfireHeatSpike = 0.15f;
};

USTRUCT(BlueprintType, Blueprintable)
struct KINETIFORGE_API FVehicleEngineSimState
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movement")
	EVehicleEngineOperationMode OperationMode = EVehicleEngineOperationMode::Starting;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Fuel")
	bool bSpark = false;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Fuel")
	bool bFuelInjection = false;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Movement")
	float EngineAngularVelocity = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Input")
	float RawThrottleInput = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Input")
	float IdleThrottle = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Input")
	float RealThrottle = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Force")
	float EffectiveTorque = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Force")
	float LoadTorque = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Force")
	float TorqueRequiredToStartEngine = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Force")
	float StarterMotorTorque = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Movement")
	float EngineRPM = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Movement")
	float EngineOffRPM = 0.f;	//under this rpm, the engine will be considered as off
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Fuel")
	float UnburntFuelBuffer = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Turbo")
	float TurboSpool = 0.f;
	/** Intake manifold gauge pressure in bar. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Turbo")
	float TurboPressure = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Exhaust")
	float ExhaustHeat = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Exhaust")
	float BackfireIntensity = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Movement")
	float RevLimiterTimer = 0.f;
	bool bRevLimiterActive = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Force")
	float P1MotorTorque = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Turbo")
	bool bIsTurboBlowingOff = false;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Turbo")
	bool bIsAntiLagTriggered = false;
	FVehicleTurboState Turbo;
};

/*******************************CLUTCH********************************/


UENUM(BlueprintType)
enum class EClutchSimMode : uint8
{
	/**
	 * Simulates a friction clutch with torsional compliance.
	 * The clutch stiffness is combined in series with the reflected
	 * stiffness of the downstream driveline.
	 */
	FrictionClutch UMETA(DisplayName = "Friction Clutch"),

	/**
	 * Simulates a fluid coupling / torque converter as a viscous damper.
	 * No torsional spring state is accumulated.
	 */
	FluidCoupling UMETA(DisplayName = "Fluid Coupling"),

	/**
	 * Uses impulse analysis to calculate the torque required to reduce
	 * the relative angular velocity within the current physics step.
	 */
	ConstraintLock UMETA(DisplayName = "Constraint Lock")
};

USTRUCT(BlueprintType)
struct KINETIFORGE_API FVehicleClutchConfig
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ClutchSetup")
	EClutchSimMode SimMode = EClutchSimMode::FrictionClutch;

	/**
	 * Torsional stiffness of the clutch/crank/input-side elastic path.
	 * Used by FrictionClutch.
	 * Unit: Nm/Rad
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ClutchSetup",
		meta = (ClampMin = "0.0", EditCondition = "SimMode == EClutchSimMode::FrictionClutch", EditConditionHides))
	float TorsionalStiffness = 10000.f;

	/**
	 * Damping ratio of the equivalent torsional spring mode.
	 * Used by FrictionClutch.
	 * 0 = no damping, 1 = critical damping.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ClutchSetup",
		meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "SimMode == EClutchSimMode::FrictionClutch", EditConditionHides))
	float DampingRatio = 0.1f;

	/**
	 * Viscous damping coefficient of the fluid coupling.
	 * Used by FluidCoupling.
	 * Unit: Nm*s/Rad
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ClutchSetup",
		meta = (ClampMin = "0.0", EditCondition = "SimMode == EClutchSimMode::FluidCoupling", EditConditionHides))
	float ViscousDamping = 100.f;

	/**
	 * Maximum transmissible clutch torque multiplier.
	 *
	 * Real capacity:
	 * Capacity * MaxEngineTorque, including boost multiplier.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ClutchSetup", meta = (ClampMin = "0.0"))
	float Capacity = 1.5f;
};

USTRUCT(BlueprintType)
struct KINETIFORGE_API FVehicleClutchSimState
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Movement")
	float AngleDiff = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Movement")
	float ClutchLock = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Force")
	float MaxClutchTorque = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Force")
	float ClutchTorque = 0.f;
};

/*******************************GEARBOX********************************/


USTRUCT(BlueprintType)
struct KINETIFORGE_API FVehicleGearboxConfig
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Setup", meta = (ClampMin = "0.0"))
	float ShiftDelay = 0.2;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Setup", meta = (ClampMin = "0.0"))
	float FirstGear = 3.636;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Setup", meta = (ClampMin = "0.0"))
	float TopGear = 0.842;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Setup", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float GearRatioBias = 0.5;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Setup", meta = (ClampMin = "1.0"))
	int32 NumberOfGears = 6;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Setup", meta = (ClampMin = "1.0", ToolTip = ""))
	int32 NumOfReverseGears = 1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Setup", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Efficiency = 0.9;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Setup")
	bool bSequentialGearbox = false;
};

USTRUCT(BlueprintType)
struct KINETIFORGE_API FAutoGearboxConfig
{
	GENERATED_USTRUCT_BODY()

	/*
	* This simulates the logic of a real automatic gearbox depending on the vehicle speed and the throttle/brake input. 
	* This is actually more like a AMT gearbox.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bAutomaticGearbox = true;

	/*
	* this helps shifting from D to R / R to D / N to D / D to N / N to R / R to N 
	* (automatic gearboxes in reallife will never do this)
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bArcadeAutoGearbox = true;

	/*
	* if true, the arcade gearbox will be updated without any delay. 
	* eg. shift from D to N immediately, then in the next frame, shift to D again immediately.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bArcadeShiftInstant = false;

	/*
	* if using sport mode, the auto gearbox will shift up as late as possible and shift down as quick as possible. 
	* Also, automatic rev-matching."
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bSportMode = false;

	/*
	* this roughly decides the refershrate of the auto gearbox. 
	* eg. if AutoGearboxRefreshTime = 0.5 seconds, the auto gearbox will be refreshed 2 times per second.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AutomaticGearboxRefreshTime = 0.5;

	/*
	* this roughly decides how long the auto gearbox needs to cool down after one shift.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AutoShiftCoolDown = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 MaxUpShiftSteps = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 MaxDownShiftSteps = 2;

	/*
	* At which RPM (normalized) the gearbox will shift up.
	* This should be greater than DownShiftRPM.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ClampMax = "0.99"))
	float UpShiftRPM = 0.95f;

	/*
	* At which RPM (normalized) the gearbox will shift down.
	* This should be smaller than UpShiftRPM
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ClampMax = "0.99"))
	float DownShiftRPM = 0.9f;

	/*
	* This curve scales the UpShiftRPM.
	* The input will be Max(Throttle, Brake).
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ToolTip = ""))
	UCurveFloat* UpShiftRPMCurve = nullptr;

	/*
	* This curve scales the DownShiftRPM.
	* The input will be Max(Throttle, Brake).
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ToolTip = ""))
	UCurveFloat* DownShiftRPMCurve = nullptr;
};

/**************************DIFFERENTIAL*****************************/

USTRUCT(BlueprintType)
struct FVehicleLimitedSlipDifferentialConfig
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Setup", meta = (ClampMin = "0.0"))
	float GearRatio = 3.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Setup", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float DriveLockRatio = 0.f;	//range: 0 - 1
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Setup", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float CoastLockRatio = 0.f;	//range: 0 - 1
};
