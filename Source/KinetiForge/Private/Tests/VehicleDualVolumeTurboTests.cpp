// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleDualVolumeTurboSolver.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleDualVolumeTurboBenchTest, "KinetiForge.Engine.DualVolume.Bench",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleDualVolumeTurboBenchTest::RunTest(const FString& Parameters)
{
	FVehicleEngineTurboConfig Config;
	Config.TurboModel = EVehicleTurboModel::DualVolume;
	Config.MaxBoostPressure = 1.f;
	FVehicleDualVolumeTurboState State;
	constexpr float IdleRPM = 900.f;
	constexpr float RedlineRPM = 7000.f;
	constexpr float StepSeconds = 0.001f;
	const float RPM = Config.DualVolume.SpoolTestRPM;
	const auto& Calibration = VehicleDualVolumeTurbo::Calibrate(Config, IdleRPM, RedlineRPM, State.Calibration);
	if (!TestTrue(TEXT("Default configuration calibrates"), Calibration.bValid)) return false;
	bool bValveEvent = false;
	VehicleDualVolumeTurbo::Advance(State, RPM, 0.f, 0.f, false, 8.f, bValveEvent);
	TestTrue(TEXT("Closed throttle produces vacuum downstream"), VehicleDualVolumeTurbo::ManifoldBoost(State) < 0.f);
	const auto OffThrottle = State;
	VehicleDualVolumeTurbo::Advance(State, RPM, 1.f, 1.f, true, 8.f, bValveEvent);
	const float StabilizedBoost = VehicleDualVolumeTurbo::ManifoldBoost(State);
	TestTrue(TEXT("Manifold tracks the requested full-throttle pressure"), FMath::IsNearlyEqual(StabilizedBoost, Config.MaxBoostPressure, 0.01f));
	TestTrue(TEXT("Pressure across the throttle follows flow direction"), State.ChargeBoost > StabilizedBoost);
	TestTrue(TEXT("Static torque estimate uses the same steady cylinder charge as the simulation"),
		FMath::IsNearlyEqual(VehicleDualVolumeTurbo::SteadyChargeRatio(Calibration, RPM), VehicleDualVolumeTurbo::ChargeRatio(State), 0.01f));

	const auto FullThrottle = State;
	const auto CheckLift = [&](float Duration, float& OutRotorSpeed)
	{
		State = FullThrottle;
		bValveEvent = false;
		VehicleDualVolumeTurbo::Advance(State, RPM, 0.f, 0.f, false, Duration, bValveEvent);
		TestTrue(TEXT("BOV start event is preserved within the outer physics step"), bValveEvent);
		TestTrue(TEXT("The lifted manifold enters vacuum before the charge pipe"),
			VehicleDualVolumeTurbo::ManifoldBoost(State) < 0.f && State.ChargeBoost > 0.f);
		OutRotorSpeed = VehicleDualVolumeTurbo::RatedSpeedFraction(State);
		int32 Milliseconds = 0;
		while (Milliseconds < 2000 && VehicleDualVolumeTurbo::ManifoldBoost(State) < 0.9f * StabilizedBoost)
		{
			VehicleDualVolumeTurbo::Advance(State, RPM, 1.f, 1.f, true, StepSeconds, bValveEvent);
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

	Config.DualVolume.BoostRiseTime = 0.55f;
	State = OffThrottle;
	VehicleDualVolumeTurbo::Calibrate(Config, IdleRPM, RedlineRPM, State.Calibration);
	int32 First = INDEX_NONE, Last = INDEX_NONE;
	for (int32 Index = 0; Index < 2000 && Last == INDEX_NONE; ++Index)
	{
		VehicleDualVolumeTurbo::Advance(State, RPM, 1.f, 1.f, true, StepSeconds, bValveEvent);
		const float Boost = VehicleDualVolumeTurbo::ManifoldBoost(State);
		if (First == INDEX_NONE && Boost >= 0.1f * StabilizedBoost) First = Index;
		if (Boost >= 0.9f * StabilizedBoost) Last = Index;
	}
	TestTrue(TEXT("Changing the requested rise time calibrates the physical rotor energy"),
		First != INDEX_NONE && Last != INDEX_NONE && FMath::IsNearlyEqual((Last - First) * StepSeconds, 0.55f, 0.005f));

	Config.MaxBoostPressure = 1.4f;
	Config.DualVolume.BoostRiseTime = 0.f;
	Config.DualVolume.HighFlowBoost = 0.7f;
	// Ample drive makes this test hit the compressor's limit instead of the turbine's.
	Config.DualVolume.ExhaustEnergyKJPerKg *= 2.f;
	State = {};
	VehicleDualVolumeTurbo::Calibrate(Config, IdleRPM, RedlineRPM, State.Calibration);
	VehicleDualVolumeTurbo::Advance(State, Config.DualVolume.HighFlowTestRPM, 1.f, 1.f, true, 8.f, bValveEvent);
	TestTrue(TEXT("A compressor at rated speed supports the configured high-flow point"),
		FMath::IsNearlyEqual(VehicleDualVolumeTurbo::RatedSpeedFraction(State), 1.f, 0.01f)
		&& FMath::IsNearlyEqual(VehicleDualVolumeTurbo::ManifoldBoost(State), Config.DualVolume.HighFlowBoost, 0.02f));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
