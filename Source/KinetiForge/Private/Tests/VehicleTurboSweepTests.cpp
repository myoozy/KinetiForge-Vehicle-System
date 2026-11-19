// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#if WITH_DEV_AUTOMATION_TESTS

#include "VehicleEngineSolver.h"
#include "VehicleTurboV2Solver.h"
#include "VehicleUtilities.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include <limits>

namespace VehicleTurboSweep
{
	constexpr int32 Seed = 517203;
	constexpr int32 TypicalCount = 96;
	constexpr int32 StressCount = 96;

	struct FTurboSweepCase
	{
		FVehicleEngineParameters Engine;
		FVehicleEngineTurboConfig Turbo;
		float ReferenceRPM = 3500.f;
	};

	float LogRange(FRandomStream& Random, float Min, float Max)
	{
		return FMath::Exp(Random.FRandRange(FMath::Loge(Min), FMath::Loge(Max)));
	}

	FTurboSweepCase MakeCase(FRandomStream& Random, int32 Index, bool bStress)
	{
		FTurboSweepCase Case;
		auto& Engine = Case.Engine;
		auto& Turbo = Case.Turbo;
		Engine.EngineIdleRPM = Random.FRandRange(550.f, 1500.f);
		Engine.EngineMaxRPM = Random.FRandRange(4000.f, 9500.f);
		Engine.EngineInertia = LogRange(Random, 0.08f, 1.f);
		Engine.MaxEngineTorque = LogRange(Random, 90.f, 1400.f);
		Engine.StartFriction = Random.FRandRange(8.f, 90.f);
		Engine.FrictionCoefficient = LogRange(Random, 0.001f, 0.014f);
		Engine.PumpingLossCoefficient = LogRange(Random, 0.001f, 0.02f);
		Engine.RevLimiterTime = Random.FRandRange(0.02f, 0.12f);
		Turbo.MaxBoostPressure = LogRange(Random, 0.25f, 2.5f);
		Turbo.SpoolStartRPM = Random.FRandRange(Engine.EngineIdleRPM, Engine.EngineMaxRPM * 0.4f);
		Turbo.FullBoostRPM = Random.FRandRange(Turbo.SpoolStartRPM + 400.f, Engine.EngineMaxRPM * 0.9f);
		Turbo.SpoolUpDuration = LogRange(Random, 0.1f, 1.5f);
		Turbo.PressureBuildDuration = LogRange(Random, 0.04f, 0.5f);
		Turbo.PressureDecayDuration = LogRange(Random, 0.08f, 0.8f);
		Turbo.RotorCoastDuration = LogRange(Random, 0.3f, 3.f);
		Turbo.BoostEfficiency = Random.FRandRange(0.35f, 0.95f);
		Turbo.bEnableAntiLag = Index % 2 != 0;
		Turbo.AntiLagMinRPM = 0.8f * Turbo.FullBoostRPM;
		Turbo.AntiLagTargetPressureRatio = Random.FRandRange(0.4f, 1.f);
		Turbo.AntiLagMaxDuration = Random.FRandRange(0.12f, 1.5f);
		Turbo.AntiLagArmingThrottle = Random.FRandRange(0.4f, 0.9f);
		Turbo.AntiLagActivationThrottle = Random.FRandRange(0.04f, 0.2f);
		Turbo.AntiLagRotorSpeedDeficitForFullDrive = Random.FRandRange(0.08f, 0.35f);
		Turbo.AntiLagMaxTurbineDriveRatio = Random.FRandRange(0.8f, 3.f);
		Case.ReferenceRPM = Turbo.FullBoostRPM;
		if (!bStress) return Case;

		Engine.EngineInertia = Index % 9 == 0 ? 0.f : LogRange(Random, 0.0001f, 20.f);
		Engine.MaxEngineTorque = Index % 11 == 0 ? 0.f : LogRange(Random, 1.f, 50000.f);
		Engine.EngineMaxRPM = Index % 13 == 0 ? 0.f : Random.FRandRange(1900.f, 30000.f);
		Turbo.MaxBoostPressure = LogRange(Random, 0.0001f, 150.f);
		Turbo.FullBoostRPM = LogRange(Random, 0.01f, 180000.f);
		Turbo.SpoolStartRPM = Random.FRandRange(-10000.f, 2.f * Turbo.FullBoostRPM);
		Turbo.SpoolUpDuration = LogRange(Random, 0.0001f, 50.f);
		Turbo.PressureBuildDuration = LogRange(Random, 0.0001f, 50.f);
		Turbo.PressureDecayDuration = LogRange(Random, 0.0001f, 50.f);
		Turbo.RotorCoastDuration = LogRange(Random, 0.0001f, 50.f);
		Turbo.BoostEfficiency = Random.FRandRange(-3.f, 5.f);
		Turbo.AntiLagRotorSpeedDeficitForFullDrive = Random.FRandRange(-0.5f, 2.f);
		Turbo.AntiLagMaxTurbineDriveRatio = Random.FRandRange(-2.f, 10.f);
		switch (Index % 12)
		{
		case 0: Turbo.MaxBoostPressure = -2.f; break;
		case 1: Turbo.FullBoostRPM = -4000.f; break;
		case 2: Turbo.SpoolUpDuration = 0.f; break;
		case 3: Turbo.PressureDecayDuration = -1.f; break;
		case 4: Turbo.BoostEfficiency = std::numeric_limits<float>::quiet_NaN(); break;
		case 5: Turbo.PressureBuildDuration = std::numeric_limits<float>::infinity(); break;
		case 6: Turbo.RotorCoastDuration = std::numeric_limits<float>::quiet_NaN(); break;
		case 7: Turbo.AntiLagMaxDuration = std::numeric_limits<float>::infinity(); break;
		case 8: Turbo.MaxBoostPressure = std::numeric_limits<float>::quiet_NaN(); break;
		default: break;
		}
		return Case;
	}

	struct FStage
	{
		float Seconds;
		float RPMMultiplier;
		float Pedal;
		bool bCutSpark = false;
	};

	constexpr FStage Stages[] = {
		{0.5f, 0.60f, 0.3f}, {2.f, 1.f, 1.f}, {0.5f, 1.15f, 1.f},
		{0.25f, 1.f, 0.07f}, {0.5f, 1.f, 0.f}, {0.25f, 1.f, 1.f},
		{0.25f, 1.f, 1.f, true}, {0.5f, 0.85f, 1.f}
	};
	constexpr int32 BeforeLift = 2;
	constexpr int32 AfterLift = 4;
	constexpr int32 AfterReapply = 5;

	struct FSample
	{
		float Rotor = 0.f;
		float Manifold = 0.f;
		float Charge = 0.f;
	};

	struct FRun
	{
		FSample Samples[UE_ARRAY_COUNT(Stages)];
		float Rating = 0.f;
		float PeakCharge = 0.f;
		int32 PeakChargeStage = INDEX_NONE;
		float PeakRotor = 0.f;
		bool bSawAntiLag = false;
		bool bNonFiniteState = false;
		int32 InvalidStage = INDEX_NONE;
	};

	bool IsFinite(const FVehicleEngineSimState& S)
	{
		return FMath::IsFinite(S.TurboSpool) && FMath::IsFinite(S.TurboPressure)
			&& FMath::IsFinite(S.TurboV2.Rotor) && FMath::IsFinite(S.TurboV2.ChargeBoost)
			&& FMath::IsFinite(S.EffectiveTorque) && FMath::IsFinite(S.EngineRPM)
			&& FMath::IsFinite(S.ExhaustHeat) && FMath::IsFinite(S.UnburntFuelBuffer);
	}

	FRun Play(const FTurboSweepCase& Case, EVehicleTurboModel Model, int32 Hz)
	{
		const float Dt = 1.f / Hz;
		const FVehicleLUT<32> TorqueLUT(1.f);
		FVehicleEngineExhaustConfig Exhaust;
		Exhaust.IgnitionProbability = 0.f;
		FVehicleEngineSimState State;
		State.OperationMode = EVehicleEngineOperationMode::On;
		auto Turbo = Case.Turbo;
		Turbo.TurboModel = Model;
		FRun Run;
		Run.Rating = FVehicleEngineSolver::CalculateMaxTorque(Case.Engine, Turbo, TorqueLUT, State.TurboV2.Calibration);
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Stages); ++Index)
		{
			const auto& Stage = Stages[Index];
			const float RPM = Case.ReferenceRPM * Stage.RPMMultiplier;
			for (int32 Step = 0; Step < FMath::RoundToInt(Stage.Seconds * Hz); ++Step)
			{
				// Ideal dynamometer: the RPM and pedal traces are identical across models and rates.
				State.EngineRPM = RPM;
				State.EngineAngularVelocity = RPM * PI / 30.f;
				bool bBOV = false;
				bool bBackfire = false;
				FVehicleEngineSolver::UpdatePhysics(Case.Engine, Turbo, Exhaust, TorqueLUT,
					State, Dt, Stage.Pedal, 0.f, Stage.bCutSpark, bBOV, bBackfire);
				const bool bFinite = IsFinite(State);
				if (!bFinite || State.TurboSpool < 0.f || State.TurboSpool > 1.f
					|| (State.TurboV2.bActive && (State.TurboV2.Rotor < 0.f || State.TurboV2.ChargeBoost < 0.f
						|| State.TurboPressure < -1.f || (Stage.bCutSpark && State.bIsAntiLagTriggered))))
				{
					Run.InvalidStage = Index;
					Run.bNonFiniteState = !bFinite;
					return Run;
				}
				if (State.TurboV2.ChargeBoost > Run.PeakCharge)
				{
					Run.PeakCharge = State.TurboV2.ChargeBoost;
					Run.PeakChargeStage = Index;
				}
				Run.PeakRotor = FMath::Max(Run.PeakRotor, State.TurboV2.Rotor);
				Run.bSawAntiLag |= State.bIsAntiLagTriggered;
			}
			Run.Samples[Index] = {State.TurboSpool, State.TurboPressure, State.TurboV2.ChargeBoost};
		}
		return Run;
	}

	struct FSweepStats
	{
		int32 InvalidRuns = 0;
		int32 ComparedCases = 0;
		int32 AntiLagCases = 0;
		int32 PeakPressureCase = INDEX_NONE;
		float LargestPressureStepDifference = 0.f;
		float LargestRotorStepDifference = 0.f;
		double SumPressureStepDifference = 0.;
		double SumRotorStepDifference = 0.;
		double SumPressure120HzDifference = 0.;
		double SumBeforeLift = 0.;
		double SumAfterLift = 0.;
		double SumAfterReapply = 0.;
	};

	void CompareRates(FSweepStats& Stats, const FRun& Fine, const FRun& Middle, const FRun& Coarse, bool bV2, int32 Case)
	{
		const auto Pressure = [bV2](const FSample& Sample) { return bV2 ? Sample.Charge : Sample.Manifold; };
		float PressureDifference = 0.f;
		float Pressure120HzDifference = 0.f;
		float RotorDifference = 0.f;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Stages); ++Index)
		{
			const auto& A = Fine.Samples[Index];
			const auto& B = Coarse.Samples[Index];
			PressureDifference = FMath::Max(PressureDifference, FMath::Abs(Pressure(A) - Pressure(B)));
			Pressure120HzDifference = FMath::Max(Pressure120HzDifference, FMath::Abs(Pressure(A) - Pressure(Middle.Samples[Index])));
			RotorDifference = FMath::Max(RotorDifference, FMath::Abs(A.Rotor - B.Rotor));
		}
		if (PressureDifference > Stats.LargestPressureStepDifference)
		{
			Stats.LargestPressureStepDifference = PressureDifference;
			Stats.PeakPressureCase = Case;
		}
		Stats.LargestRotorStepDifference = FMath::Max(Stats.LargestRotorStepDifference, RotorDifference);
		Stats.SumPressureStepDifference += PressureDifference;
		Stats.SumRotorStepDifference += RotorDifference;
		Stats.SumPressure120HzDifference += Pressure120HzDifference;
		Stats.SumBeforeLift += Pressure(Fine.Samples[BeforeLift]);
		Stats.SumAfterLift += Pressure(Fine.Samples[AfterLift]);
		Stats.SumAfterReapply += Pressure(Fine.Samples[AfterReapply]);
		++Stats.ComparedCases;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboSweepTest, "KinetiForge.Engine.TurboV2.SeededSweepAB",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboAirPathTest, "KinetiForge.Engine.TurboV2.AirPath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboLaunchBoostTest, "KinetiForge.Engine.TurboV2.LaunchBoost",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboPressureReserveTest, "KinetiForge.Engine.TurboV2.CompressorPressureReserve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleTurboPressureReserveTest::RunTest(const FString& Parameters)
{
	FVehicleEngineTurboConfig Config;
	Config.MaxBoostPressure = 0.5f;
	FVehicleTurboV2Calibration Calibration;
	const auto& C = VehicleTurboV2::Calibrate(Config, 850.f, Calibration);
	TestTrue(TEXT("The default adds half the low boost target as reserve"), FMath::IsNearlyEqual(C.CompressorHead, 0.75f));

	Config.MaxBoostPressure = 1.5f;
	VehicleTurboV2::Calibrate(Config, 850.f, Calibration);
	TestTrue(TEXT("The same default adds half the higher boost target as reserve"), FMath::IsNearlyEqual(C.CompressorHead, 2.25f));
	const float DefaultConductance = C.CompressorConductance;
	const float BelowFullBoostRPM = FMath::Lerp(C.StartRPM, C.FullRPM, 0.75f);
	const float DefaultBoost = VehicleTurboV2::SteadyChargeBoost(C, BelowFullBoostRPM);
	Config.CompressorPressureReservePercent = 60.f;
	VehicleTurboV2::Calibrate(Config, 850.f, Calibration);
	TestTrue(TEXT("Editing only the reserve recalibrates compressor pressure and flow"),
		FMath::IsNearlyEqual(C.CompressorHead, 2.4f, KINDA_SMALL_NUMBER) && C.CompressorConductance < DefaultConductance);
	TestFalse(TEXT("The pressure reserve changes boost away from the reference point"),
		FMath::IsNearlyEqual(VehicleTurboV2::SteadyChargeBoost(C, BelowFullBoostRPM), DefaultBoost, 0.001f));

	for (const float Percent : {-10.f, 0.f, 60.f, 2000.f})
	{
		Config.CompressorPressureReservePercent = Percent;
		VehicleTurboV2::Calibrate(Config, 850.f, Calibration);
		FVehicleTurboV2State State;
		bool bOpen = false;
		bool bEvent = false;
		VehicleTurboV2::Advance(C, State, C.FullRPM, 1.f, true, 2.f, bOpen, bEvent);
		TestTrue(FString::Printf(TEXT("Reserve input %.0f preserves the full-boost target"), Percent),
			FMath::IsNearlyEqual(State.ChargeBoost, Config.MaxBoostPressure, 0.01f));
	}

	Config.CompressorPressureReservePercent = std::numeric_limits<float>::quiet_NaN();
	VehicleTurboV2::Calibrate(Config, 850.f, Calibration);
	TestEqual(TEXT("Non-finite reserve restores the default"), C.CompressorConductance, DefaultConductance);
	return true;
}

bool FVehicleTurboLaunchBoostTest::RunTest(const FString& Parameters)
{
	FVehicleEngineTurboConfig Config;
	Config.SpoolStartRPM = 1600.f;
	Config.FullBoostRPM = 4000.f;
	Config.MaxBoostPressure = 1.5f;
	Config.SpoolUpDuration = 0.8f;
	FVehicleTurboV2State State;
	const auto& C = VehicleTurboV2::Calibrate(Config, 850.f, State.Calibration);
	bool bValveOpen = false;
	bool bValveEvent = false;

	VehicleTurboV2::Advance(C, State, 1400.f, 1.f, true, 0.5f, bValveOpen, bValveEvent);
	TestEqual(TEXT("At full throttle below spool start there is no drive-induced boost"), State.ChargeBoost, 0.f);

	constexpr int32 StepsPerSample = 45;
	constexpr int32 SampleCount = 4;
	constexpr float Step = 1.f / 120.f;
	float PreviousBoost = State.ChargeBoost;
	for (int32 Index = 1; Index <= StepsPerSample * SampleCount; ++Index)
	{
		const float RPM = FMath::Lerp(C.StartRPM, C.FullRPM, static_cast<float>(Index) / (StepsPerSample * SampleCount));
		VehicleTurboV2::Advance(C, State, RPM, 1.f, true, Step, bValveOpen, bValveEvent);
		if (Index % StepsPerSample != 0) continue;
		AddInfo(FString::Printf(TEXT("Launch at %.0f RPM: shaft %.3f, charge %.4f bar"),
			RPM, State.Rotor, State.ChargeBoost));
		TestTrue(TEXT("Boost progressively builds through the full-throttle launch"), State.ChargeBoost > PreviousBoost);
		if (Index == StepsPerSample * SampleCount / 2)
		{
			TestTrue(TEXT("Halfway to full-boost RPM the launch has measurable boost"), State.ChargeBoost > 0.03f);
		}
		PreviousBoost = State.ChargeBoost;
	}

	VehicleTurboV2::Advance(C, State, C.FullRPM, 1.f, true, 2.f, bValveOpen, bValveEvent);
	TestTrue(TEXT("Sustained full throttle reaches the configured boost target"),
		FMath::IsNearlyEqual(State.ChargeBoost, C.TargetBoost, 0.01f));
	TestFalse(TEXT("The blow-off valve stays closed throughout the launch"), bValveOpen || bValveEvent);
	return true;
}

bool FVehicleTurboAirPathTest::RunTest(const FString& Parameters)
{
	FVehicleEngineTurboConfig Config;
	Config.MaxBoostPressure = 1.5f;
	Config.SpoolStartRPM = 500.f;
	Config.FullBoostRPM = 1200.f;
	Config.StaticIntakeRestriction = -0.2f;
	FVehicleTurboV2State State;
	const auto& C = VehicleTurboV2::Calibrate(Config, 350.f, State.Calibration);
	TestTrue(TEXT("A low-speed engine uses its own idle RPM for the vacuum reference"),
		FMath::IsNearlyEqual(VehicleTurboV2::ManifoldPressure(C, 350.f, 0.f, 0.f), -0.2f, 0.001f));
	VehicleTurboV2::Calibrate(Config, 950.f, State.Calibration);
	TestTrue(TEXT("Changing idle RPM recalibrates the same turbo configuration"),
		FMath::IsNearlyEqual(VehicleTurboV2::ManifoldPressure(C, 950.f, 0.f, 0.f), -0.2f, 0.001f));
	const float AtFormerLimit = VehicleTurboV2::ManifoldPressure(C, 4800.f, 0.f, 0.f);
	const float AboveFormerLimit = VehicleTurboV2::ManifoldPressure(C, 7000.f, 0.f, 0.f);
	TestTrue(TEXT("Higher overrun RPM deepens vacuum beyond the former airflow cutoff"),
		AboveFormerLimit < AtFormerLimit && AboveFormerLimit >= -1.f);
	TestTrue(TEXT("A fully open throttle has no modeled pressure drop even at high RPM"),
		FMath::IsNearlyEqual(VehicleTurboV2::ManifoldPressure(C, 7000.f, 1.f, 1.5f), 1.5f));
	VehicleTurboV2::Calibrate(Config, 0.f, State.Calibration);
	TestTrue(TEXT("Without idle RPM the same vacuum is referenced at FullBoostRPM"),
		FMath::IsNearlyEqual(VehicleTurboV2::ManifoldPressure(C, C.FullRPM, 0.f, 0.f), -0.2f, 0.001f));
	VehicleTurboV2::Calibrate(Config, 950.f, State.Calibration);

	bool bOpen = false;
	bool bEvent = false;
	VehicleTurboV2::Advance(C, State, 1200.f, 1.f, true, 2.f, bOpen, bEvent);
	TestFalse(TEXT("The blow-off valve stays closed building boost at full throttle"), bOpen || bEvent);
	const FVehicleTurboV2State FullBoost = State;
	VehicleTurboV2::Advance(C, State, 1200.f, 0.99f, true, 0.01f, bOpen, bEvent);
	VehicleTurboV2::Advance(C, State, 1200.f, 0.99f, true, 0.2f, bOpen, bEvent);
	TestFalse(TEXT("Small pedal movement at full boost does not open the blow-off valve"), bOpen || bEvent);
	const float BeforeLift = State.ChargeBoost;
	VehicleTurboV2::Advance(C, State, 1200.f, 0.07f, true, 0.1f, bOpen, bEvent);
	TestTrue(TEXT("Lifting to seven percent can vent surplus compressor flow"),
		bOpen && bEvent && State.ChargeBoost < BeforeLift);
	bEvent = false;
	VehicleTurboV2::Advance(C, State, 1200.f, 0.07f, true, 0.01f, bOpen, bEvent);
	TestFalse(TEXT("Holding the lifted pedal does not retrigger the blow-off event"), bEvent);
	VehicleTurboV2::Advance(C, State, 1200.f, 0.3f, true, 0.01f, bOpen, bEvent);
	TestFalse(TEXT("Reapplying pedal closes the blow-off valve"), bOpen || bEvent);

	float EarliestOpening = 1.f;
	float LatestOpening = 0.f;
	for (const int32 Hz : {60, 120, 240})
	{
		State = FullBoost;
		bOpen = false;
		float OpeningTime = -1.f;
		const float Step = 1.f / Hz;
		for (int32 Index = 1; Index <= Hz; ++Index)
		{
			const float Time = Index * Step;
			const float Throttle = FMath::Lerp(1.f, 0.07f, FMath::Min(Time / 0.5f, 1.f));
			bEvent = false;
			VehicleTurboV2::Advance(C, State, 1200.f, Throttle, true, Step, bOpen, bEvent);
			if (bEvent)
			{
				OpeningTime = Time;
				break;
			}
		}
		AddInfo(FString::Printf(TEXT("Gradual BOV opening at %d Hz: %.3f s"), Hz, OpeningTime));
		TestTrue(TEXT("A gradual lift still vents"), OpeningTime > 0.f);
		EarliestOpening = FMath::Min(EarliestOpening, OpeningTime);
		LatestOpening = FMath::Max(LatestOpening, OpeningTime);
	}
	TestTrue(TEXT("The same gradual lift opens within one 60 Hz step across rates"),
		LatestOpening - EarliestOpening <= 1.f / 60.f + KINDA_SMALL_NUMBER);

	State = FullBoost;
	bOpen = bEvent = false;
	VehicleTurboV2::Advance(C, State, 1200.f, 1.f, false, 0.1f, bOpen, bEvent);
	AddInfo(FString::Printf(TEXT("Full-throttle cut after 100 ms: charge %.3f -> %.3f bar, rotor %.3f -> %.3f"),
		FullBoost.ChargeBoost, State.ChargeBoost, FullBoost.Rotor, State.Rotor));
	TestTrue(TEXT("Airflow and rotor inertia preserve some pressure briefly after ignition cut"),
		State.ChargeBoost > 0.f && State.ChargeBoost < FullBoost.ChargeBoost && State.Rotor < FullBoost.Rotor);
	const float ChargeAfter100Ms = State.ChargeBoost;
	VehicleTurboV2::Advance(C, State, 1200.f, 1.f, false, 0.4f, bOpen, bEvent);
	AddInfo(FString::Printf(TEXT("Full-throttle cut after 500 ms: charge %.3f bar, rotor %.3f"),
		State.ChargeBoost, State.Rotor));
	TestTrue(TEXT("Sustained combustion cut continues to bleed boost"), State.ChargeBoost < ChargeAfter100Ms);
	TestFalse(TEXT("Ignition cut alone does not trigger the blow-off valve"), bOpen || bEvent);

	Config.bEnableAntiLag = true;
	Config.AntiLagMinRPM = 500.f;
	FVehicleEngineSimState Engine;
	Engine.OperationMode = EVehicleEngineOperationMode::On;
	Engine.bSpark = Engine.bFuelInjection = true;
	Engine.RawThrottleInput = 1.f;
	Engine.TurboV2.Calibration = C;
	Engine.TurboV2.Rotor = 0.3f;
	VehicleTurboV2::UpdateAntiLag(Config, Engine, C.FullRPM, 0.01f);
	Engine.RawThrottleInput = 0.f;
	const auto AntiLag = VehicleTurboV2::UpdateAntiLag(Config, Engine, C.FullRPM, 0.01f);
	TestTrue(TEXT("ALS can preserve shaft speed earned under load before positive boost develops"),
		FMath::IsNearlyEqual(AntiLag.TargetRotor, 0.3f) && AntiLag.MaxTurbineDrive > 0.f);
	Engine.bSpark = false;
	TestEqual(TEXT("Spark cut cancels ALS"), VehicleTurboV2::UpdateAntiLag(Config, Engine, C.FullRPM, 0.01f).TargetRotor, 0.f);
	return true;
}

bool FVehicleTurboSweepTest::RunTest(const FString& Parameters)
{
	using namespace VehicleTurboSweep;
	FRandomStream Random(Seed);
	for (const bool bStress : {false, true})
	{
		const int32 Count = bStress ? StressCount : TypicalCount;
		FSweepStats Stats[2];
		float PeakStressBoost = 0.f;
		float PeakStressRotor = 0.f;
		int32 PeakBoostCase = INDEX_NONE;
		FVehicleEngineTurboConfig PeakBoostConfig;
		int32 UnreachableRise = 0;
		int32 UnreachableVent = 0;
		int32 MissedRise = 0;
		int32 MissedVent = 0;
		for (int32 CaseIndex = 0; CaseIndex < Count; ++CaseIndex)
		{
			const auto Case = MakeCase(Random, CaseIndex, bStress);
			for (int32 ModelIndex = 0; ModelIndex < UE_ARRAY_COUNT(Stats); ++ModelIndex)
			{
				const bool bV2 = ModelIndex == 1;
				const auto Model = bV2 ? EVehicleTurboModel::V2 : EVehicleTurboModel::Legacy;
				auto& Summary = Stats[ModelIndex];
				const FRun Slow = Play(Case, Model, 60);
				const FRun Middle = Play(Case, Model, 120);
				const FRun Fast = Play(Case, Model, 240);
				for (const FRun* Run : {&Slow, &Middle, &Fast})
				{
					if (Run->InvalidStage != INDEX_NONE || !FMath::IsFinite(Run->Rating))
					{
						++Summary.InvalidRuns;
						if (bV2 || !bStress)
						{
							AddError(FString::Printf(TEXT("seed %d %s case %d model %d failed at stage %d; rating %.3f"),
								Seed, bStress ? TEXT("stress") : TEXT("typical"), CaseIndex, ModelIndex, Run->InvalidStage, Run->Rating));
						}
					}
				}
				if (!bV2 && bStress && (Fast.InvalidStage != INDEX_NONE || !FMath::IsFinite(Fast.Rating)))
				{
					AddInfo(FString::Printf(TEXT("Legacy stress case %d at 240 Hz: stage %d, non-finite state %d, rating %.3f; boost %.4f, efficiency %.3f, start/full RPM %.2f/%.2f"),
						CaseIndex, Fast.InvalidStage, Fast.bNonFiniteState, Fast.Rating, Case.Turbo.MaxBoostPressure,
						Case.Turbo.BoostEfficiency, Case.Turbo.SpoolStartRPM, Case.Turbo.FullBoostRPM));
				}
				if (Slow.InvalidStage == INDEX_NONE && Middle.InvalidStage == INDEX_NONE && Fast.InvalidStage == INDEX_NONE)
				{
					CompareRates(Summary, Fast, Middle, Slow, bV2, CaseIndex);
				}
				Summary.AntiLagCases += Fast.bSawAntiLag;
				if (bV2)
				{
					// Keep the two overshoot reproducers from the original sweep visible even if
					// another configuration becomes the worst case.
					if (CaseIndex == (bStress ? 49 : 74))
					{
						AddInfo(FString::Printf(TEXT("Wastegate replay %s case %d: peak %.3f bar at stage %d; charge at WOT before lift %.3f bar"),
							bStress ? TEXT("stress") : TEXT("typical"), CaseIndex, Fast.PeakCharge, Fast.PeakChargeStage,
							Fast.Samples[BeforeLift].Charge));
						if (!bStress)
						{
							TestTrue(TEXT("Inverse wastegate holds the airflow-based target at higher RPM before lift"),
								FMath::IsNearlyEqual(Fast.Samples[BeforeLift].Charge, Case.Turbo.MaxBoostPressure, 0.03f));
							TestTrue(TEXT("Inverse wastegate reduces the reproduced 2.794 bar transient peak"),
								Fast.PeakCharge < 2.77f);
						}
					}
					if (Fast.PeakCharge > PeakStressBoost)
					{
						PeakStressBoost = Fast.PeakCharge;
						PeakBoostCase = CaseIndex;
						PeakBoostConfig = Case.Turbo;
					}
					PeakStressRotor = FMath::Max(PeakStressRotor, Fast.PeakRotor);
				}
			}

			if (FMath::IsFinite(Case.Turbo.MaxBoostPressure) && Case.Turbo.MaxBoostPressure > SMALL_NUMBER)
			{
				FVehicleTurboV2State Rise;
				const auto& C = VehicleTurboV2::Calibrate(Case.Turbo, Case.Engine.EngineIdleRPM, Rise.Calibration);
				bool bOpen = false;
				bool bEvent = false;
				VehicleTurboV2::Advance(C, Rise, C.FullRPM, 1.f, true, C.RiseTime, bOpen, bEvent);
				if (Rise.Rotor > 0.955f && C.TurbineGain == 0.f) ++UnreachableRise;
				else if (!FMath::IsNearlyEqual(Rise.Rotor, 0.95f, 0.005f))
				{
					++MissedRise;
					if (!bStress) AddError(FString::Printf(TEXT("seed %d typical case %d reference rise missed: %.5f rotor"), Seed, CaseIndex, Rise.Rotor));
				}
				FVehicleTurboV2State Vent;
				Vent.Rotor = 1.f;
				Vent.ChargeBoost = C.TargetBoost;
				bOpen = true;
				VehicleTurboV2::Advance(C, Vent, C.FullRPM, 0.f, false, C.VentTime, bOpen, bEvent);
				const float Remaining = Vent.ChargeBoost / C.TargetBoost;
				if (Remaining < 0.045f && C.ValveConductance == 0.f) ++UnreachableVent;
				else if (!FMath::IsNearlyEqual(Remaining, 0.05f, 0.005f))
				{
					++MissedVent;
					if (!bStress) AddError(FString::Printf(TEXT("seed %d typical case %d reference vent missed: %.5f remaining"), Seed, CaseIndex, Remaining));
				}
			}
		}

		for (int32 ModelIndex = 0; ModelIndex < UE_ARRAY_COUNT(Stats); ++ModelIndex)
		{
			const auto& Summary = Stats[ModelIndex];
			AddInfo(FString::Printf(TEXT("%s %s seed %d: %d configs, %d invalid runs, %d activated ALS; 60 vs 240 Hz mean/max per-case difference: %.5f/%.5f bar (case %d), %.5f/%.5f spool"),
				bStress ? TEXT("stress") : TEXT("typical"), ModelIndex == 0 ? TEXT("Legacy reported pressure") : TEXT("V2 charge pipe"),
				Seed, Count, Summary.InvalidRuns, Summary.AntiLagCases,
				Summary.SumPressureStepDifference / FMath::Max(1, Summary.ComparedCases), Summary.LargestPressureStepDifference,
				Summary.PeakPressureCase, Summary.SumRotorStepDifference / FMath::Max(1, Summary.ComparedCases),
				Summary.LargestRotorStepDifference));
			const int32 SampleCount = FMath::Max(1, Summary.ComparedCases);
			AddInfo(FString::Printf(TEXT("  120 vs 240 Hz mean per-case pressure difference %.5f bar; 240 Hz mean pressure before lift / after lift / 250 ms after reapply: %.3f / %.3f / %.3f bar (%d valid configs)"),
				Summary.SumPressure120HzDifference / SampleCount, Summary.SumBeforeLift / SampleCount,
				Summary.SumAfterLift / SampleCount, Summary.SumAfterReapply / SampleCount, Summary.ComparedCases));
		}
		AddInfo(FString::Printf(TEXT("%s V2: peak charge %.3f bar (case %d: input %.3f bar, %.1f/%.1f start/full RPM, %.4f/%.4f/%.4f/%.4f s rise/fill/vent/coast), peak internal rotor %.3f"),
			bStress ? TEXT("stress") : TEXT("typical"), PeakStressBoost, PeakBoostCase, PeakBoostConfig.MaxBoostPressure,
			PeakBoostConfig.SpoolStartRPM, PeakBoostConfig.FullBoostRPM, PeakBoostConfig.SpoolUpDuration,
			PeakBoostConfig.PressureBuildDuration, PeakBoostConfig.PressureDecayDuration, PeakBoostConfig.RotorCoastDuration,
			PeakStressRotor));
		AddInfo(FString::Printf(TEXT("  Requested rise/vent already faster with zero fitted gain: %d/%d; other misses: %d/%d"),
			UnreachableRise, UnreachableVent, MissedRise, MissedVent));
		if (!bStress)
		{
			TestTrue(TEXT("Typical V2 charge pressure differs by at most 0.05 bar between 60 and 240 Hz"),
				Stats[1].LargestPressureStepDifference <= 0.05f);
			TestTrue(TEXT("Typical V2 spool differs by at most three percentage points between 60 and 240 Hz"),
				Stats[1].LargestRotorStepDifference <= 0.03f);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
