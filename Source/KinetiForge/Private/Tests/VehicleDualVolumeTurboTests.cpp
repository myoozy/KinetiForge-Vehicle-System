// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleDualVolumeTurboSolver.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "VehicleEngineSolver.h"
#include "VehicleUtilities.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleDualVolumeTurboBenchTest, "KinetiForge.Engine.DualVolume.Bench",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleDualVolumeTurboBenchTest::RunTest(const FString& Parameters)
{
	FVehicleEngineTurboConfig Config;
	Config.TurboModel = EVehicleTurboModel::DualVolume;
	Config.MaxBoostPressure = 1.f;
	FVehicleDualVolumeTurboState State;
	constexpr float IdleRPM = 900.f;
	constexpr float StepSeconds = 0.001f;
	constexpr float RPM = 4200.f;
	const auto& Calibration = VehicleDualVolumeTurbo::Calibrate(Config, IdleRPM, State.Calibration);
	if (!TestTrue(TEXT("Default configuration calibrates"), Calibration.bValid)) return false;
	bool bValveEvent = false;
	VehicleDualVolumeTurbo::Advance(State, RPM, 0.f, false, 8.f, bValveEvent);
	TestTrue(TEXT("Closed throttle produces vacuum downstream"), VehicleDualVolumeTurbo::ManifoldBoost(State) < 0.f);
	VehicleDualVolumeTurbo::Advance(State, RPM, 1.f, true, 8.f, bValveEvent);
	const float StabilizedBoost = VehicleDualVolumeTurbo::ManifoldBoost(State);
	TestTrue(TEXT("Manifold tracks the requested full-throttle pressure"), FMath::IsNearlyEqual(StabilizedBoost, Config.MaxBoostPressure, 0.01f));
	TestTrue(TEXT("Pressure across the throttle follows flow direction"), State.ChargeBoost > StabilizedBoost);
	const auto RatedPoint = VehicleDualVolumeTurbo::SteadyOperatingPoint(Calibration, RPM);
	AddInfo(FString::Printf(TEXT("At %.0f RPM: %.3f bar boost, %.3f bar exhaust absolute, %.1f kW turbine, %.2f Nm pumping (rating %.3f charge ratio, %.2f Nm pumping)"),
		RPM, StabilizedBoost, State.ExhaustPa / 100000.f, State.TurbinePowerWatts / 1000.f, State.PumpingTorque,
		RatedPoint.ChargeRatio, RatedPoint.PumpingTorque));
	TestTrue(TEXT("Static torque estimate includes the same charge and approximately the same pumping torque as the simulation"),
		FMath::IsNearlyEqual(RatedPoint.ChargeRatio, VehicleDualVolumeTurbo::ChargeRatio(State), 0.02f)
		&& FMath::IsNearlyEqual(RatedPoint.PumpingTorque, State.PumpingTorque, 2.f));

	const auto FullThrottle = State;
	VehicleDualVolumeTurbo::Advance(State, RPM, 0.f, false, 0.f, bValveEvent);
	TestTrue(TEXT("The manifold immediately follows a closed throttle while pipe air and shaft energy persist"),
		VehicleDualVolumeTurbo::ManifoldBoost(State) < 0.f && State.ChargeBoost == FullThrottle.ChargeBoost
		&& State.RotorEnergy == FullThrottle.RotorEnergy);

	const auto CheckLift = [&](float Duration, float& OutRotorSpeed)
	{
		State = FullThrottle;
		bValveEvent = false;
		VehicleDualVolumeTurbo::Advance(State, RPM, 0.f, false, Duration, bValveEvent);
		TestTrue(TEXT("BOV start event is preserved within the outer physics step"), bValveEvent);
		TestTrue(TEXT("The lifted manifold enters vacuum before the charge pipe"),
			VehicleDualVolumeTurbo::ManifoldBoost(State) < 0.f && State.ChargeBoost > 0.f);
		OutRotorSpeed = VehicleDualVolumeTurbo::RatedSpeedFraction(State);
		int32 Milliseconds = 0;
		while (Milliseconds < 2000 && VehicleDualVolumeTurbo::ManifoldBoost(State) < 0.9f * StabilizedBoost)
		{
			VehicleDualVolumeTurbo::Advance(State, RPM, 1.f, true, StepSeconds, bValveEvent);
			++Milliseconds;
		}
		return Milliseconds;
	};
	float ShortRotorSpeed = 0.f, LongRotorSpeed = 0.f;
	const int32 ShortRecovery = CheckLift(0.15f, ShortRotorSpeed);
	const int32 LongRecovery = CheckLift(0.60f, LongRotorSpeed);
	TestTrue(TEXT("Longer lifts lose more shaft speed and take longer to recover"),
		LongRotorSpeed < ShortRotorSpeed && LongRecovery > ShortRecovery && LongRecovery < 2000);
	AddInfo(FString::Printf(TEXT("At %.0f RPM short and long lifts recover in %d ms and %d ms"), RPM, ShortRecovery, LongRecovery));

	const auto FromIdle = [&](const FVehicleEngineTurboConfig& Setup, float TestRPM, float FullThrottleSeconds)
	{
		FVehicleDualVolumeTurboState Trial;
		VehicleDualVolumeTurbo::Calibrate(Setup, IdleRPM, Trial.Calibration);
		VehicleDualVolumeTurbo::Advance(Trial, TestRPM, 0.f, false, 2.f, bValveEvent);
		VehicleDualVolumeTurbo::Advance(Trial, TestRPM, 1.f, true, FullThrottleSeconds, bValveEvent);
		return Trial;
	};
	const auto LightRotor = FromIdle(Config, RPM, 0.3f);
	Config.DualVolume.RatedRotorEnergyKJ *= 2.f;
	const auto HeavyRotor = FromIdle(Config, RPM, 0.3f);
	TestTrue(TEXT("More rotor energy at rated speed slows initial shaft acceleration"),
		VehicleDualVolumeTurbo::RatedSpeedFraction(HeavyRotor) < VehicleDualVolumeTurbo::RatedSpeedFraction(LightRotor));

	Config.MaxBoostPressure = 1.5f;
	constexpr float HighRPM = 6500.f;
	const auto StandardFlow = FromIdle(Config, HighRPM, 8.f);
	Config.DualVolume.CompressorFlowKgPerSec *= 1.25f;
	const auto IncreasedFlow = FromIdle(Config, HighRPM, 8.f);
	TestTrue(TEXT("A higher compressor flow scale supports more boost at high RPM"),
		VehicleDualVolumeTurbo::ManifoldBoost(IncreasedFlow) > VehicleDualVolumeTurbo::ManifoldBoost(StandardFlow));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleDualVolumeTurboSparkCutTest, "KinetiForge.Engine.DualVolume.SparkCutExhaust",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleDualVolumeTurboSparkCutTest::RunTest(const FString& Parameters)
{
	FVehicleEngineParameters EngineConfig;
	EngineConfig.EngineMaxRPM = 7000.f;
	FVehicleEngineTurboConfig TurboConfig;
	TurboConfig.TurboModel = EVehicleTurboModel::DualVolume;
	TurboConfig.MaxBoostPressure = 1.f;
	FVehicleEngineExhaustConfig ExhaustConfig;
	ExhaustConfig.IgnitionProbability = 0.f;
	const FVehicleLUT<32> TorqueLUT(1.f);
	FVehicleEngineSimState Engine;
	Engine.OperationMode = EVehicleEngineOperationMode::On;
	bool bBOV = false, bBackfire = false;
	constexpr float Dt = 0.001f;
	const auto PinAndStep = [&](float RPM)
	{
		Engine.EngineRPM = RPM;
		Engine.EngineAngularVelocity = RPM * PI / 30.f;
		FVehicleEngineSolver::UpdatePhysics(EngineConfig, TurboConfig, ExhaustConfig, TorqueLUT, Engine,
			Dt, 1.f, 0.f, false, bBOV, bBackfire);
	};
	for (int32 I = 0; I < 2000; ++I) PinAndStep(EngineConfig.EngineMaxRPM - 100.f);
	const float HotExhaust = Engine.DualVolumeTurbo.ExhaustKelvin;
	const float BoostBefore = Engine.TurboPressure;
	const float ShaftPowerBefore = Engine.DualVolumeTurbo.TurbinePowerWatts;
	const float OverRedline = EngineConfig.EngineMaxRPM + 50.f;
	PinAndStep(OverRedline);
	const auto& Turbo = Engine.DualVolumeTurbo;
	TestTrue(TEXT("Redline cuts spark while gas already in the exhaust continues to drive the turbine"),
		!Engine.bSpark && Engine.bFuelInjection && Turbo.TurbinePowerWatts > 0.f && Turbo.ExhaustKelvin > TurboConfig.DualVolume.AirTemperatureKelvin);
	for (int32 I = 0; I < 300; ++I) PinAndStep(OverRedline);
	TestTrue(TEXT("Sustained non-firing airflow produces less shaft power and boost without dropping exhaust mass flow to zero"),
		Turbo.TurbinePowerWatts > 0.f && Turbo.TurbinePowerWatts < ShaftPowerBefore
		&& Turbo.ExhaustKelvin < HotExhaust && Engine.TurboPressure < BoostBefore);
	TestTrue(TEXT("Backpressure adds pumping resistance to the crank with combustion disabled"),
		Turbo.PumpingTorque > 0.f && FMath::IsNearlyEqual(Engine.EffectiveTorque,
			-EngineConfig.StartFriction - EngineConfig.FrictionCoefficient * OverRedline - Turbo.PumpingTorque, 0.01f));
	AddInfo(FString::Printf(TEXT("Held at %.0f RPM without spark: %.1f kW before cut, %.1f kW after 300 ms, %.2f Nm pumping resistance"),
		OverRedline, ShaftPowerBefore / 1000.f, Turbo.TurbinePowerWatts / 1000.f, Turbo.PumpingTorque));
	for (int32 I = 0; I <= FMath::CeilToInt(EngineConfig.RevLimiterTime / Dt); ++I) PinAndStep(OverRedline - 100.f);
	TestTrue(TEXT("Spark resumes when RPM drops and the limiter delay elapses"), Engine.bSpark);
	const float BeforeLiftRPM = Engine.EngineRPM;
	for (int32 I = 0; I < 150; ++I)
	{
		FVehicleEngineSolver::UpdatePhysics(EngineConfig, TurboConfig, ExhaustConfig, TorqueLUT, Engine,
			Dt, 0.f, 0.f, false, bBOV, bBackfire);
	}
	TestTrue(TEXT("With the throttle released, the free crank decelerates after touching the limiter"),
		!Engine.bFuelInjection && Engine.EngineRPM < BeforeLiftRPM);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleDualVolumeTurboIdleTest, "KinetiForge.Engine.DualVolume.IdleVacuum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleDualVolumeTurboIdleTest::RunTest(const FString& Parameters)
{
	FVehicleEngineParameters EngineConfig;
	FVehicleEngineTurboConfig TurboConfig;
	TurboConfig.TurboModel = EVehicleTurboModel::DualVolume;
	TurboConfig.MaxBoostPressure = 1.5f;
	const FVehicleEngineExhaustConfig ExhaustConfig;
	const FVehicleLUT<32> TorqueLUT(1.f);

	for (bool bMechanicalIdle : {false, true})
	{
		EngineConfig.bUseMechanicalIdleThrottle = bMechanicalIdle;
		FVehicleEngineSimState Engine;
		Engine.OperationMode = EVehicleEngineOperationMode::On;
		bool bBOV = false, bBackfire = false;
		float MinBoost = 0.f, MaxBoost = -1.f;
		for (int32 Step = 0; Step < 300; ++Step)
		{
			Engine.EngineRPM = EngineConfig.EngineIdleRPM + (Step % 2 == 0 ? -1.f : 1.f);
			Engine.EngineAngularVelocity = Engine.EngineRPM * PI / 30.f;
			FVehicleEngineSolver::UpdatePhysics(EngineConfig, TurboConfig, ExhaustConfig, TorqueLUT, Engine,
				1.f / 60.f, 0.f, EngineConfig.MaxEngineTorque * 0.5f, false, bBOV, bBackfire);
			MinBoost = FMath::Min(MinBoost, Engine.TurboPressure);
			MaxBoost = FMath::Max(MaxBoost, Engine.TurboPressure);
		}
		AddInfo(FString::Printf(TEXT("Idle pressure across RPM threshold (mechanical idle %d): %.3f to %.3f bar"),
			bMechanicalIdle, MinBoost, MaxBoost));
		TestTrue(TEXT("Loaded idle retains the calibrated vacuum when idle torque assistance toggles"),
			FMath::IsNearlyEqual(MinBoost, TurboConfig.StaticIntakeRestriction, 0.02f)
			&& FMath::IsNearlyEqual(MaxBoost, TurboConfig.StaticIntakeRestriction, 0.02f));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
