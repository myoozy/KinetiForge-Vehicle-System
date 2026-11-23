// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#pragma once

#include "CoreMinimal.h"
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

	/** Seconds below redline before spark can resume after hitting the limiter. Higher values prolong the spark cut. */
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

UENUM(BlueprintType)
enum class EVehicleTurboModel : uint8
{
	Legacy,
	V2 UMETA(DisplayName = "V2 (Experimental)"),
	DualVolume UMETA(DisplayName = "Dual Volume"),
	V15 UMETA(DisplayName = "V1.5 (Experimental)")
};

USTRUCT(BlueprintType)
struct KINETIFORGE_API FVehicleTurboV15Config
{
	GENERATED_BODY()

	/** Linear curve points. X is normalized shaft speed and Y is the fraction of maximum boost. Endpoints (0,0) and (1,1) are implicit. Empty uses Legacy's squared speed mapping. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "V1.5 Turbo")
	TArray<FVector2D> PressureCurve;

	/** Reference pressure above the opening threshold decays by 95% in this many seconds with the throttle shut and no compressor refill. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "V1.5 Turbo", meta = (ClampMin = "0.0", Units = "s"))
	float BlowOffVentTimeSeconds = 0.1f;

	/** The valve vents charge pressure when the pressure drop across the throttle exceeds this value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "V1.5 Turbo", meta = (ClampMin = "0.0"))
	float BlowOffCrackBar = 0.22f;

	/** Total swept displacement in litres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "V1.5 Air Path", meta = (ClampMin = "0.01"))
	float DisplacementLitres = 2.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "V1.5 Air Path", meta = (ClampMin = "0.01"))
	float VolumetricEfficiency = 0.9f;

	/** Diameter of a circular opening with the same effective area as the fully open throttle. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "V1.5 Air Path", meta = (ClampMin = "0.01", ForceUnits = "mm"))
	float ThrottleEquivalentDiameterMm = 55.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "V1.5 Air Path", meta = (ClampMin = "0.01"))
	float AmbientPressureBar = 1.01325f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "V1.5 Air Path", meta = (ClampMin = "1.0"))
	float AirTemperatureKelvin = 298.f;
};

USTRUCT(BlueprintType)
struct KINETIFORGE_API FVehicleDualVolumeTurboConfig
{
	GENERATED_BODY()

	/** Energy stored at maximum shaft speed. Increasing this slows both build-up and spin-down. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Turbo Hardware", meta = (ClampMin = "0.001", DisplayName = "Rotor Energy at Max Speed (kJ)"))
	float RatedRotorEnergyKJ = 2.6f;
	/** Reference airflow at maximum shaft speed with equal inlet and outlet pressures. Raise this if boost falls at high RPM with the shaft at its limit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turbo Hardware", meta = (ClampMin = "0.01", DisplayName = "Compressor Flow Capacity (kg/s)"))
	float CompressorFlowKgPerSec = 0.32f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Air Path", meta = (ClampMin = "0.01"))
	float DisplacementLitres = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Air Path", meta = (ClampMin = "0.01"))
	float VolumetricEfficiency = 0.9f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Air Path", meta = (ClampMin = "0.01"))
	float ChargePipeLitres = 4.f;
	/** Kept for existing Blueprint data. Manifold pressure now follows the balance of throttle and cylinder flow. */
	UPROPERTY(BlueprintReadWrite, AdvancedDisplay, Category = "Air Path", meta = (DeprecatedProperty, DeprecationMessage = "Manifold volume is no longer used to calculate manifold pressure."))
	float ManifoldLitres = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Air Path", meta = (ClampMin = "0.01"))
	float ThrottleAreaCm2 = 24.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Air Path", meta = (ClampMin = "0.01"))
	float AmbientPressureBar = 1.01325f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Air Path", meta = (ClampMin = "1.0"))
	float AirTemperatureKelvin = 298.f;

	/** Rated-speed compressor pressure ratio at zero flow. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Turbo Hardware", meta = (ClampMin = "1.01"))
	float CompressorShutoffRatio = 3.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Turbo Hardware", meta = (ClampMin = "0.01", ClampMax = "1.0"))
	float CompressorEfficiency = 0.72f;
	/** Gas volume between the exhaust valves and the turbine/wastegate in litres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Exhaust Path", meta = (ClampMin = "0.01"))
	float ExhaustManifoldLitres = 2.f;
	/** A smaller exhaust opening can build boost sooner and increases exhaust backpressure. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Turbo Hardware", meta = (ClampMin = "0.01", DisplayName = "Turbine Flow Area (cm²)"))
	float TurbineAreaCm2 = 5.f;
	/** Effective bypass area in cm² with the wastegate fully open. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Exhaust Path", meta = (ClampMin = "0.0"))
	float WastegateAreaCm2 = 7.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Exhaust Path", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float TurbineEfficiency = 0.70f;
	/** Approximate engine-out gas temperature in kelvin during combustion. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Exhaust Path", meta = (ClampMin = "1.0"))
	float FiredExhaustTemperatureKelvin = 1100.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Turbo Hardware", meta = (ClampMin = "0.0"))
	float RatedBearingLossWatts = 12981.5f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Turbo Hardware", meta = (ClampMin = "0.0"))
	float BlowOffAreaCm2 = 3.f;
	/** Pressure difference across the throttle at which the blow-off valve starts venting. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Turbo Hardware", meta = (ClampMin = "0.0", DisplayName = "Blow-Off Opening Pressure Difference (bar)"))
	float BlowOffCrackBar = 0.22f;
	/** Kept for existing Blueprint data. The valve now regulates pressure up to its flow-area limit. */
	UPROPERTY(BlueprintReadWrite, AdvancedDisplay, Category = "Turbo Hardware", meta = (DeprecatedProperty, DeprecationMessage = "The blow-off valve now uses opening pressure and flow area."))
	float BlowOffTravelBar = 0.55f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Wastegate", meta = (ClampMin = "0.0"))
	float WastegateProportionalGain = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Wastegate", meta = (ClampMin = "0.0"))
	float WastegateIntegralGain = 7.f;

	bool operator==(const FVehicleDualVolumeTurboConfig& Other) const;
};

USTRUCT(BlueprintType, Blueprintable)
struct KINETIFORGE_API FVehicleEngineTurboConfig
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup")
	EVehicleTurboModel TurboModel = EVehicleTurboModel::Legacy;

	/**
	* Target gauge pressure in bar. Dual Volume regulates at the manifold, V2 at the charge pipe.
	* Airflow and shaft power limit the boost the turbo can achieve.
	* Zero disables the turbo.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (ClampMin = "0.0", DisplayName = "Boost Target (bar)"))
	float MaxBoostPressure = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (EditCondition = "TurboModel == EVehicleTurboModel::DualVolume", EditConditionHides))
	FVehicleDualVolumeTurboConfig DualVolume;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (EditCondition = "TurboModel == EVehicleTurboModel::V15", EditConditionHides))
	FVehicleTurboV15Config V15;

	/**
	* Reference manifold gauge pressure in bar at EngineIdleRPM, with the throttle closed and no boost.
	* Dual Volume uses it to size the idle air bypass. V1.5 uses it as the idle bypass vacuum limit.
	* More negative values deepen vacuum and require a larger pressure drop on lift to open the V2 blow-off valve.
	* Values closer to zero reduce vacuum and lower that threshold. At zero, throttle lift creates no pressure drop to trigger the valve.
	* Legacy uses this as its low-throttle vacuum estimate.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "TurboSetup", meta = (ClampMin = "-1.0", ClampMax = "0.0"))
	float StaticIntakeRestriction = -0.2f;

	/**
	* Engine RPM where exhaust starts driving the V2 turbo. Lower it to start building boost earlier in the rev range.
	* Raise it to delay spool-up. In Legacy and the default V1.5 curve it sets the threshold for positive boost.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (ClampMin = "0.0", EditCondition = "TurboModel != EVehicleTurboModel::DualVolume", EditConditionHides))
	float SpoolStartRPM = 1200.f;

	/**
	* Sustained full-throttle boost reference in V2. Raising it shifts the reference higher in the rev range.
	* Lowering it lets the RPM-based turbine drive reach full strength sooner. Spool-up and pipe filling still take time.
	* In Legacy and V1.5 it sets the RPM used for the full-throttle spool target.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (ClampMin = "0.0", EditCondition = "TurboModel != EVehicleTurboModel::DualVolume", EditConditionHides))
	float FullBoostRPM = 3500.f;

	/**
	* Time in seconds for the rotor to complete about 95% of its reference rise at full throttle.
	* Shorter times make the rotor respond faster. Longer times give a slower build-up.
	* In V2, charge-pipe pressure also depends on airflow and PressureBuildDuration.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (ClampMin = "0.0", EditCondition = "TurboModel != EVehicleTurboModel::DualVolume", EditConditionHides))
	float SpoolUpDuration = 0.5f;

	/**
	* In V2, time in seconds to vent about 95% of boost on a reference throttle lift.
	* Shorter times request faster venting. The longest achievable time is the natural decay with the valve shut.
	* In Legacy, a shorter time makes the rotor slow down faster while the blow-off valve is open.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (ClampMin = "0.0", EditCondition = "TurboModel == EVehicleTurboModel::Legacy || TurboModel == EVehicleTurboModel::V2", EditConditionHides))
	float PressureDecayDuration = 0.2f;

	/**
	* Scales how much torque the engine gains from the same boost. More gives more boost torque.
	* In Legacy and V1.5, this also scales torque lost to intake vacuum.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float BoostEfficiency = 0.7f;

	/** Enables anti-lag to preserve turbo speed briefly after the driver lifts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (EditCondition = "TurboModel == EVehicleTurboModel::Legacy || TurboModel == EVehicleTurboModel::V2", EditConditionHides))
	bool bEnableAntiLag = false;

	/**
	* Minimum engine RPM for anti-lag. Raising it restricts anti-lag to higher RPM.
	* Lowering it lets anti-lag work further down the rev range when the other conditions are met.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (ClampMin = "0.0", EditCondition = "bEnableAntiLag && (TurboModel == EVehicleTurboModel::Legacy || TurboModel == EVehicleTurboModel::V2)", EditConditionHides))
	float AntiLagMinRPM = 2000.f;

	/**
	* Fraction of target boost used to request a shaft speed during anti-lag.
	* Higher values request more shaft speed on lift. Lower values let it slow down further.
	* V2 caps the request at the speed reached before lift. Zero disables V2 anti-lag.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (ClampMin = "0.0", EditCondition = "bEnableAntiLag && (TurboModel == EVehicleTurboModel::Legacy || TurboModel == EVehicleTurboModel::V2)", EditConditionHides))
	float AntiLagTargetPressureRatio = 0.9f;

	/**
	 * Time in seconds for 95% of the reference charge-pipe pressure rise at fixed rotor speed.
	 * Shorter times make pressure follow the turbo faster. Longer times give a slower pressure build-up.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (ClampMin = "0.01", ClampMax = "10.0", Units = "s", EditCondition = "TurboModel == EVehicleTurboModel::V2 || TurboModel == EVehicleTurboModel::V15", EditConditionHides))
	float PressureBuildDuration = 0.1f;

	/**
	 * Time in seconds for the rotor to lose 95% of its starting speed under bearing drag alone.
	 * Higher values let the rotor coast longer when exhaust drive drops. Lower values make it slow down faster.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TurboSetup", meta = (ClampMin = "0.01", ClampMax = "10.0", Units = "s", EditCondition = "TurboModel == EVehicleTurboModel::V2 || TurboModel == EVehicleTurboModel::V15", EditConditionHides))
	float RotorCoastDuration = 1.2f;

	/** Seconds anti-lag can remain available after the last qualifying throttle input. Higher values extend the window. Zero disables it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "TurboSetup", meta = (ClampMin = "0.0", Units = "s", EditCondition = "TurboModel == EVehicleTurboModel::V2 && bEnableAntiLag", EditConditionHides))
	float AntiLagMaxDuration = 1.f;

	/**
	 * Minimum accelerator position to prepare anti-lag, from 0 to 1. For example, 0.5 means half pedal.
	 * Lower values let it prepare on lighter throttle. Higher values require more pedal.
	 * Preparing also requires fuel, spark, and RPM above AntiLagMinRPM.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "TurboSetup", meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "TurboModel == EVehicleTurboModel::V2 && bEnableAntiLag", EditConditionHides))
	float AntiLagArmingThrottle = 0.50f;

	/**
	 * Maximum accelerator position at which armed anti-lag can engage, from 0 to 1.
	 * Lower values require a deeper lift. Higher values let it engage with more pedal still applied.
	 * Set it below the arming position to leave room between the two conditions.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "TurboSetup", meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "TurboModel == EVehicleTurboModel::V2 && bEnableAntiLag", EditConditionHides))
	float AntiLagActivationThrottle = 0.10f;

	/**
	 * How far shaft speed must fall below the anti-lag target to request full drive.
	 * 0.15 means 15% of reference shaft speed. Smaller values apply more drive for a given speed drop.
	 * Larger values build up drive more gradually as the rotor slows.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "TurboSetup", meta = (DisplayName = "Anti-Lag Speed Deficit for Full Drive", ClampMin = "0.05", ClampMax = "1.0", EditCondition = "TurboModel == EVehicleTurboModel::V2 && bEnableAntiLag", EditConditionHides))
	float AntiLagRotorSpeedDeficitForFullDrive = 0.15f;

	/**
	 * Maximum extra turbine drive as a multiple of reference bearing and compressor losses.
	 * Raising it allows stronger speed recovery after lift. Lowering it makes anti-lag weaker.
	 * 2.0 allows up to twice those losses before airflow and wastegate limits. Zero disables anti-lag drive.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "TurboSetup", meta = (DisplayName = "Anti-Lag Maximum Turbine Drive Ratio", ClampMin = "0.0", ClampMax = "4.0", EditCondition = "TurboModel == EVehicleTurboModel::V2 && bEnableAntiLag", EditConditionHides))
	float AntiLagMaxTurbineDriveRatio = 2.f;

	/**
	 * Extra pressure the compressor can provide at reference turbo speed, as a percent of the boost target.
	 * 50 means half the boost target in reserve. With a 1 bar target, that is 0.5 bar extra.
	 * At the same turbo speed with the blow-off valve shut, raising this increases steady pipe pressure below the reference airflow
	 * (for example at lower engine RPM), and decreases it above that airflow. Lowering it reverses both effects.
	 * The airflow reference is full throttle at FullBoostRPM. MaxBoostPressure sets the boost target.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "TurboSetup", meta = (DisplayName = "Compressor Pressure Reserve", Units = "Percent", ClampMin = "1", ClampMax = "1000", UIMax = "100", EditCondition = "TurboModel == EVehicleTurboModel::V2", EditConditionHides))
	float CompressorPressureReservePercent = 50.f;
};

struct FVehicleTurboV15State
{
	float Rotor = 0.f;
	float ChargeBoost = 0.f;
	float ManifoldBoost = 0.f;
	bool bVenting = false;
	bool bActive = false;
};

/** Native V2 cache. Blueprint and asset serialization use the config above. */
struct FVehicleTurboV2Calibration
{
	float FullRPM = 0.f;
	float StartRPM = 0.f;
	float TargetBoost = 0.f;
	float RiseTime = 0.f;
	float FillTime = 0.f;
	float VentTime = 0.f;
	float CoastTime = 0.f;
	float MaximumSubstep = 0.f;
	float ReferenceFlow = 0.f;
	float IntakeReferenceRPM = 0.f;
	float ClosedThrottleVacuumFraction = 0.f;
	float CompressorPressureReserveRatio = 0.f;
	float CompressorHead = 0.f;
	float CompressorConductance = 0.f;
	float PipeCapacity = 0.f;
	float ValveConductance = 0.f;
	float BearingDrag = 0.f;
	float TurbineGain = 0.f;
	float CompressorDrag = 0.f;
	float ReferenceCompressorDrag = 0.f;
};

struct FVehicleTurboV2State
{
	FVehicleTurboV2Calibration Calibration;
	float Rotor = 0.f;
	float ChargeBoost = 0.f;
	float PreviousThrottle = 0.f;
	float ThrottleBeforeLift = 0.f;
	float AntiLagTimeRemaining = 0.f;
	float AntiLagArmedRotor = 0.f;
	float AntiLagExhaust = 0.f;
	bool bActive = false;
};

struct FVehicleDualVolumeTurboCalibration
{
	FVehicleDualVolumeTurboConfig Setup;
	float TargetBoost = 0.f;
	float IdleRPM = 0.f;
	float IdleVacuum = 0.f;
	bool bValid = false;
	float AmbientPa = 0.f;
	float CylinderFlowPerRpmPa = 0.f;
	float IdleArea = 0.f;
	float ThrottleArea = 0.f;
	float PipePaPerKg = 0.f;
	float ExhaustVolume = 0.f;
	float TurbineArea = 0.f;
	float WastegateArea = 0.f;
	float RatedHeadPa = 0.f;
	float CompressorResistance = 0.f;
	float RatedRotorEnergy = 0.f;
};

struct FVehicleDualVolumeTurboState
{
	FVehicleDualVolumeTurboCalibration Calibration;
	float PipePa = 0.f;
	float ManifoldPa = 0.f;
	float RotorEnergy = 0.f;
	float WastegateIntegral = 0.f;
	bool bVenting = false;
	float ChargeBoost = 0.f;
	float ExhaustMassKg = 0.f;
	float ExhaustEnergyJ = 0.f;
	float ExhaustPa = 0.f;
	float ExhaustKelvin = 0.f;
	float TurbinePowerWatts = 0.f;
	float PumpingTorque = 0.f;
	bool bActive = false;
};

USTRUCT(BlueprintType, Blueprintable)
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
	 * Ignition chance per physics step at backfire intensity 1, once heat and fuel thresholds are met.
	 * Higher values make pops more frequent. Zero disables ignition. The frequency also depends on the physics step rate.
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
	/** Intake manifold gauge pressure in bar. Legacy reports its combined boost and vacuum estimate. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Turbo")
	float TurboPressure = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Exhaust")
	float ExhaustHeat = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Exhaust")
	float BackfireIntensity = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Movement")
	float RevLimiterTimer = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Force")
	float P1MotorTorque = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Turbo")
	bool bIsTurboBlowingOff = false;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Turbo")
	bool bIsAntiLagTriggered = false;
	FVehicleTurboV2State TurboV2;
	FVehicleDualVolumeTurboState DualVolumeTurbo;
	FVehicleTurboV15State TurboV15;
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
