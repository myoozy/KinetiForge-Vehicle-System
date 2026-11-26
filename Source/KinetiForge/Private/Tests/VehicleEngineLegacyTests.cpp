// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleEngineComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "VehiclePowerUnitBridge.h"

// Calls production code on an unregistered transient component. No world, asset
// edits, copied simulation equations, or public state setters are required.
struct FVehicleEngineLegacyProbe
{
	static FVehicleEngineSimState& State(UVehicleEngineComponent& Engine) { return Engine.State; }
	static FVehicleEngineRuntimeSettings CaptureSettings(const UVehicleEngineComponent& Engine)
	{
		return Engine.CaptureRuntimeSettings();
	}
	static void ExhaustStep(UVehicleEngineComponent& Engine, float Dt) { Engine.UpdateExhaust(Dt); }
	static void PinRPM(UVehicleEngineComponent& Engine, float RPM)
	{
		Engine.State.EngineRPM = RPM;
		Engine.State.EngineAngularVelocity = RPM * PI / 30.f;
	}
};

namespace VehicleEngineLegacyBench
{
	constexpr float ReferenceRPM = 3500.f;
	constexpr float ReferenceHeat = ReferenceRPM / 6000.f;

	static void Configure(UVehicleEngineComponent& Engine)
	{
		// Freeze protocol-v1 values so future defaults cannot silently change the bench.
		FVehicleNaturallyAspiratedEngineConfig NA;
		NA.MaxEngineTorque = 400.f;
		NA.EngineTorqueCurve = nullptr; // Explicit flat LUT; independent of packaged curves.
		NA.EngineIdleRPM = 900.f;
		NA.EngineMaxRPM = 6000.f;
		NA.EngineInertia = 0.2f;
		NA.StartFriction = 50.f;
		NA.FrictionCoefficient = 0.005f;
		NA.PumpingLossCoefficient = 0.005f;
		NA.IdleThrottleInterpSpeed = 1.f;
		NA.RevLimiterTime = 0.05f;
		NA.MaxPowerLambda = 0.85f;
		NA.DeceleratingLambda = 0.9f;
		NA.UnburntFuelAccumulationRate = 2.f;
		Engine.SetNaturallyAspiratedEngineConfig(NA);
		FVehicleEngineTurboConfig Turbo;
		Turbo.MaxBoostPressure = 1.f; // Default configs otherwise describe an NA engine.
		Turbo.StaticIntakeRestriction = -0.2f;
		Turbo.SpoolStartRPM = 1200.f;
		Turbo.FullBoostRPM = 3500.f;
		Turbo.SpoolUpDuration = 0.5f;
		Turbo.PressureDecayDuration = 0.2f;
		Turbo.BoostEfficiency = 0.7f;
		Turbo.bEnableAntiLag = false;
		Turbo.AntiLagMinRPM = 2000.f;
		Turbo.AntiLagTargetPressureRatio = 0.9f;
		Engine.SetTurboConfig(Turbo);
		FVehicleEngineExhaustConfig Exhaust;
		Exhaust.ExhaustScavengingStrength = 2.f;
		Exhaust.HeatUpRate = 0.5f;
		Exhaust.CoolDownRate = 0.2f;
		Exhaust.FlashPoint = 0.5f;
		Exhaust.IgnitionProbability = 0.f; // Deterministic response captures.
		Exhaust.PopFuelThreshold = 0.2f;
		Exhaust.FlameFuelThreshold = 0.25f;
		Exhaust.BackfireHeatSpike = 0.15f;
		Engine.SetExhaustConfig(Exhaust);
		auto& State = FVehicleEngineLegacyProbe::State(Engine);
		State = FVehicleEngineSimState();
		State.OperationMode = EVehicleEngineOperationMode::On;
		State.RevLimiterTimer = NA.RevLimiterTime;
		FVehicleEngineLegacyProbe::PinRPM(Engine, ReferenceRPM);
	}

	static void DynoStep(UVehicleEngineComponent& Engine, float Dt, float Throttle, bool bDisableSpark = false,
		float RPM = ReferenceRPM)
	{
		// Ideal speed controller: pin before update and before recording. The
		// exhaust sees the one-step crank response inside UpdatePhysics, as in production.
		FVehicleEngineLegacyProbe::PinRPM(Engine, RPM);
		Engine.UpdatePhysics(Dt, Throttle, 0.f, bDisableSpark);
		FVehicleEngineLegacyProbe::PinRPM(Engine, RPM);
	}

	static void WarmBoost(UVehicleEngineComponent& Engine, float Dt)
	{
		for (int32 I = 0; I < FMath::RoundToInt(5.f / Dt); ++I)
		{
			DynoStep(Engine, Dt, 1.f);
		}
	}

	static FString Row(double Time, UVehicleEngineComponent& Engine)
	{
		const auto& S = Engine.GetEngineState();
		return FString::Printf(TEXT("%.9f,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%d,%d,%d,%.9g,%.9g\n"),
			Time, S.EngineRPM, S.RawThrottleInput, S.RealThrottle, S.TurboSpool,
			S.TurboPressure, S.ExhaustHeat, S.UnburntFuelBuffer, int32(S.bFuelInjection),
			int32(S.bSpark), int32(S.bIsAntiLagTriggered), int32(S.bIsTurboBlowingOff),
			S.EffectiveTorque, S.BackfireIntensity);
	}

	static bool IsFinite(const FVehicleEngineSimState& S)
	{
		return FMath::IsFinite(S.EngineRPM) && FMath::IsFinite(S.TurboSpool)
			&& FMath::IsFinite(S.TurboPressure) && FMath::IsFinite(S.ExhaustHeat)
			&& FMath::IsFinite(S.UnburntFuelBuffer) && FMath::IsFinite(S.EffectiveTorque)
			&& FMath::IsFinite(S.BackfireIntensity);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleEngineLegacySemanticsTest,
	"KinetiForge.Engine.Legacy.Semantics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleEngineLegacySemanticsTest::RunTest(const FString& Parameters)
{
	using namespace VehicleEngineLegacyBench;
	TStrongObjectPtr<UVehicleEngineComponent> Engine(NewObject<UVehicleEngineComponent>());
	Configure(*Engine);
	constexpr float Dt = 1.f / 120.f;
	for (int32 I = 0; I < 60; ++I) DynoStep(*Engine, Dt, 1.f);
	TestTrue(TEXT("Duration describes spool, not 95% boost"),
		Engine->GetTurboSpool() > 0.95f && Engine->GetTurboPressure() < 0.95f);

	Configure(*Engine);
	WarmBoost(*Engine, Dt);
	DynoStep(*Engine, Dt, 0.f);
	TestTrue(TEXT("Lift opens legacy BOV"), Engine->GetEngineState().bIsTurboBlowingOff);
	TestTrue(TEXT("Lift cuts injection above idle"), !Engine->GetEngineState().bFuelInjection);
	for (int32 I = 0; I < 240; ++I) DynoStep(*Engine, Dt, 0.f);
	TestTrue(TEXT("Lift retains idle-biased spool target"), Engine->GetTurboSpool() > 0.1f);
	TestTrue(TEXT("Legacy open BOV removes vacuum target"), FMath::Abs(Engine->GetTurboPressure()) < 0.001f);

	Configure(*Engine);
	WarmBoost(*Engine, Dt);
	auto Turbo = Engine->GetTurboConfig();
	Turbo.bEnableAntiLag = true;
	Engine->SetTurboConfig(Turbo);
	const float FuelBeforeLift = Engine->GetEngineState().UnburntFuelBuffer;
	DynoStep(*Engine, Dt, 0.f);
	TestTrue(TEXT("ALS triggers on lift"), Engine->GetEngineState().bIsAntiLagTriggered);
	TestTrue(TEXT("ALS prevents BOV"), !Engine->GetEngineState().bIsTurboBlowingOff);
	TestTrue(TEXT("ALS adds exhaust fuel without reopening the cylinder injectors"),
		!Engine->GetEngineState().bFuelInjection && Engine->GetEngineState().UnburntFuelBuffer > FuelBeforeLift);

	DynoStep(*Engine, Dt, 0.f, true);
	TestFalse(TEXT("External spark cut prevents legacy ALS"), Engine->GetEngineState().bIsAntiLagTriggered);
	WarmBoost(*Engine, Dt);
	DynoStep(*Engine, Dt, 0.f, false, 6100.f);
	TestFalse(TEXT("The rev limiter prevents legacy ALS"), Engine->GetEngineState().bIsAntiLagTriggered);
	WarmBoost(*Engine, Dt);
	Engine->ShutVehicleEngine();
	DynoStep(*Engine, Dt, 0.f);
	TestTrue(TEXT("Coasting during shutdown keeps both legacy ALS and cylinder injection off"),
		Engine->GetEngineState().OperationMode == EVehicleEngineOperationMode::Shutting
		&& !Engine->GetEngineState().bIsAntiLagTriggered && !Engine->GetEngineState().bFuelInjection);

	Configure(*Engine);
	DynoStep(*Engine, Dt, 1.f, true);
	TestTrue(TEXT("Spark cut retains injection"), Engine->GetEngineState().bFuelInjection);
	TestTrue(TEXT("Spark cut sends fuel to buffer"), Engine->GetEngineState().UnburntFuelBuffer > 0.f);
	TestTrue(TEXT("Spark cut still animates spool"), Engine->GetTurboSpool() > 0.f);
	const float BelowIdleRPM = 800.f;
	DynoStep(*Engine, Dt, 0.f, true, BelowIdleRPM);
	TestTrue(TEXT("The idle governor can request fuel without overriding external spark cut"),
		Engine->GetEngineState().bFuelInjection && !Engine->GetEngineState().bSpark
		&& Engine->GetEngineState().EffectiveTorque < 0.f);
	DynoStep(*Engine, Dt, 0.f, false, BelowIdleRPM);
	TestTrue(TEXT("The idle governor can fire again once the external cut ends"),
		Engine->GetEngineState().bSpark);

	Configure(*Engine);
	Turbo = Engine->GetTurboConfig();
	Turbo.SpoolUpDuration = 0.f;
	Engine->SetTurboConfig(Turbo);
	DynoStep(*Engine, Dt, 1.f);
	TestEqual(TEXT("Zero duration snaps spool to target"), Engine->GetTurboSpool(), 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleEngineExhaustEffectsTest, "KinetiForge.Engine.Exhaust.Effects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleEngineExhaustEffectsTest::RunTest(const FString& Parameters)
{
	using namespace VehicleEngineLegacyBench;
	TStrongObjectPtr<UVehicleEngineComponent> Engine(NewObject<UVehicleEngineComponent>());
	constexpr float Dt = 1.f / 120.f;
	Configure(*Engine);
	auto& S = FVehicleEngineLegacyProbe::State(*Engine);
	DynoStep(*Engine, Dt, 1.f);
	TestTrue(TEXT("Fired cylinders heat the exhaust"), S.ExhaustHeat > 0.f);
	S.ExhaustHeat = 0.6f;
	S.UnburntFuelBuffer = 0.f;
	DynoStep(*Engine, Dt, 1.f, true, 6100.f);
	TestTrue(TEXT("Spark cut cools gradually while still sending unburnt fuel into the exhaust"),
		!S.bSpark && S.bFuelInjection && S.ExhaustHeat < 0.6f && S.ExhaustHeat > 0.5f && S.UnburntFuelBuffer > 0.f);

	S.bFuelInjection = false;
	S.bSpark = true;
	S.RealThrottle = 1.f;
	const float FuelBeforeCut = S.UnburntFuelBuffer;
	const float HeatBeforeCut = S.ExhaustHeat;
	FVehicleEngineLegacyProbe::ExhaustStep(*Engine, 1.f);
	const float FuelAfterCut = S.UnburntFuelBuffer;
	const float HeatAfterCut = S.ExhaustHeat;
	TestTrue(TEXT("Fuel cut clears existing fuel and cools the exhaust even with the pedal held"),
		FuelAfterCut > 0.f && FuelAfterCut < FuelBeforeCut && HeatAfterCut < HeatBeforeCut);
	S.UnburntFuelBuffer = FuelBeforeCut;
	S.ExhaustHeat = HeatBeforeCut;
	for (int32 Step = 0; Step < 120; ++Step)
	{
		FVehicleEngineLegacyProbe::ExhaustStep(*Engine, Dt);
	}
	TestTrue(TEXT("Heat and fuel evolve consistently across step sizes"),
		FMath::IsNearlyEqual(S.UnburntFuelBuffer, FuelAfterCut, 1e-6f)
		&& FMath::IsNearlyEqual(S.ExhaustHeat, HeatAfterCut, 1e-5f));

	FVehicleEngineLegacyProbe::PinRPM(*Engine, 0.f);
	FVehicleEngineLegacyProbe::ExhaustStep(*Engine, 1.f);
	TestTrue(TEXT("At rest there is no scavenging flow and the exhaust can still cool"),
		FMath::IsNearlyEqual(S.UnburntFuelBuffer, FuelAfterCut, 1e-6f) && S.ExhaustHeat < HeatAfterCut);

	Configure(*Engine);
	auto Exhaust = Engine->GetExhaustConfig();
	Exhaust.ExhaustScavengingStrength = 0.f;
	Exhaust.IgnitionProbability = 1.f;
	Engine->SetExhaustConfig(Exhaust);
	FVehicleEngineLegacyProbe::PinRPM(*Engine, 3600.f);
	S.ExhaustHeat = 0.6f;
	S.UnburntFuelBuffer = Exhaust.FlameFuelThreshold;
	FVehicleEngineLegacyProbe::ExhaustStep(*Engine, Dt);
	TestTrue(TEXT("A hot exhaust can ignite residual fuel after injection ends"),
		!S.bFuelInjection && FMath::IsNearlyEqual(S.BackfireIntensity, 1.f));
	TestTrue(TEXT("Unit event consumes whole buffer"), FMath::IsNearlyZero(S.UnburntFuelBuffer));
	TestTrue(TEXT("Event adds normalized heat spike"), S.ExhaustHeat > 0.74f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboV15ResponseTest, "KinetiForge.Engine.TurboV15.Response",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleTurboV15ResponseTest::RunTest(const FString& Parameters)
{
	using namespace VehicleEngineLegacyBench;
	TStrongObjectPtr<UVehicleEngineComponent> Engine(NewObject<UVehicleEngineComponent>());
	Configure(*Engine);
	auto Turbo = Engine->GetTurboConfig();
	TestTrue(TEXT("Turbo selection defaults to Legacy"), Turbo.TurboModel == EVehicleTurboModel::Legacy);
	Turbo.TurboModel = EVehicleTurboModel::V15;
	Engine->SetTurboConfig(Turbo);

	constexpr float Dt = 1.f / 120.f;
	const auto Hold = [&](float Time, float Pedal, bool bSparkCut = false, float RPM = ReferenceRPM)
	{
		for (int32 I = 0; I < FMath::RoundToInt(Time / Dt); ++I) DynoStep(*Engine, Dt, Pedal, bSparkCut, RPM);
	};
	constexpr float TipInRPM = 4200.f;
	Hold(0.5f, 0.f, false, TipInRPM);
	const float Vacuum = Engine->GetIntakeManifoldPressure();
	DynoStep(*Engine, 0.001f, 1.f, false, TipInRPM);
	TestTrue(TEXT("The first millisecond of tip-in retains most of the manifold vacuum"),
		Vacuum < -0.19f && Engine->GetIntakeManifoldPressure() > Vacuum
		&& Engine->GetIntakeManifoldPressure() < Vacuum + 0.01f);
	TestTrue(TEXT("The default square curve makes positive outlet head from the first shaft movement"),
		Engine->GetTurboChargePressure() > 0.f);
	Hold(0.1f, 1.f, false, TipInRPM);
	TestTrue(TEXT("Cold tip-in crosses atmospheric pressure"), Engine->GetIntakeManifoldPressure() > 0.f);

	constexpr float LowRPM = 1500.f;
	const float LowRPMFraction = LowRPM / Turbo.FullBoostRPM;
	Hold(5.f, 1.f, false, LowRPM);
	TestNearlyEqual(TEXT("Below full boost RPM, default steady full-pedal boost is proportional to RPM"),
		Engine->GetIntakeManifoldPressure(), Turbo.MaxBoostPressure * LowRPMFraction, 0.001f);
	Hold(5.f, 0.01f, false, LowRPM);
	TestNearlyEqual(TEXT("At low RPM the pedal speed scales the RPM-based shaft target"),
		Engine->GetTurboSpool(), FMath::Sqrt(LowRPMFraction) * FMath::Sqrt(0.01f), 0.001f);
	Hold(5.f, 0.5f, false, 5500.f);
	TestNearlyEqual(TEXT("Half pedal still limits shaft speed above the full boost RPM"),
		Engine->GetTurboSpool(), FMath::Sqrt(0.5f), 0.001f);
	TestNearlyEqual(TEXT("Half pedal uses the boost curve and half of the vacuum reference"),
		Engine->GetIntakeManifoldPressure(), 0.4f, 0.001f);

	WarmBoost(*Engine, Dt);
	Hold(0.1f, 0.5f);
	TestTrue(TEXT("Half lift lowers manifold pressure without immediately slowing the shaft or its outlet pressure"),
		Engine->GetTurboSpool() > 0.9f && Engine->GetTurboChargePressure() > 0.8f);
	TestNearlyEqual(TEXT("Sustained half lift decays 95 percent toward the 0.4 bar target in 100 ms"),
		Engine->GetIntakeManifoldPressure(), 0.43f, 0.001f);

	for (const int32 Rate : {120, 240})
	{
		const float CutStep = 1.f / Rate;
		const int32 CutSteps = Rate / 20;
		const auto MeasureCut = [&](FVehicleEngineTurboConfig Setup)
		{
			Engine->SetTurboConfig(Setup);
			for (int32 Index = 0; Index < 5 * Rate; ++Index) DynoStep(*Engine, CutStep, 1.f, false, TipInRPM);
			const float StartPressure = Engine->GetIntakeManifoldPressure();
			const float StartShaft = Engine->GetTurboSpool();
			for (int32 Index = 0; Index < CutSteps; ++Index) DynoStep(*Engine, CutStep, 1.f, true, TipInRPM);
			return FVector2f(Engine->GetIntakeManifoldPressure() / StartPressure, Engine->GetTurboSpool() / StartShaft);
		};
		auto Reference = Turbo;
		Reference.TurboModel = EVehicleTurboModel::DualVolume;
		const FVector2f DualRetention = MeasureCut(Reference);
		Reference = Turbo;
		Reference.V15.ExhaustDriveResponseTime = 0.f;
		const FVector2f ImmediateRetention = MeasureCut(Reference);
		const FVector2f FilteredRetention = MeasureCut(Turbo);
		TestTrue(TEXT("Exhaust response retains more shaft speed and manifold pressure during a short cut"),
			FilteredRetention.X > ImmediateRetention.X && FilteredRetention.Y > ImmediateRetention.Y);
		const float ExpectedDrive = FMath::Pow(0.05f, 0.05f / Turbo.V15.ExhaustDriveResponseTime);
		TestNearlyEqual(TEXT("Exhaust drive decays by the configured T95 response"),
			Engine->GetEngineState().TurboV15.ExhaustDriveFraction, ExpectedDrive, 0.001f);
		TestTrue(TEXT("Residual exhaust drive does not produce combustion torque during the cut"),
			!Engine->GetEngineState().bSpark && Engine->GetEngineState().EffectiveTorque < 0.f);
		AddInfo(FString::Printf(TEXT("50 ms cut at %.0f RPM, %d Hz, retained MAP / shaft: Dual Volume %.1f%% / %.1f%%, "
			"V1.5 immediate %.1f%% / %.1f%%, V1.5 T95 %.0f ms %.1f%% / %.1f%%"),
			TipInRPM, Rate, DualRetention.X * 100.f, DualRetention.Y * 100.f, ImmediateRetention.X * 100.f,
			ImmediateRetention.Y * 100.f, Turbo.V15.ExhaustDriveResponseTime * 1000.f,
			FilteredRetention.X * 100.f, FilteredRetention.Y * 100.f));
	}

	TStrongObjectPtr<UCurveFloat> AssetCurve(NewObject<UCurveFloat>());
	AssetCurve->FloatCurve.AddKey(0.8f, 0.5f);
	AssetCurve->FloatCurve.AddKey(0.6f, 0.25f);
	Turbo.V15.PressureCurve.ExternalCurve = AssetCurve.Get();
	Engine->SetTurboConfig(Turbo);
	const auto Settings = FVehicleEngineLegacyProbe::CaptureSettings(*Engine);
	TestTrue(TEXT("Runtime settings carry only the baked 32-sample curve"),
		!Settings.TurboConfig.V15.PressureCurve.ExternalCurve
		&& Settings.TurboConfig.V15.PressureCurve.EditorCurveData.GetNumKeys() == 0
		&& Settings.TurboConfig.V15.BakedPressureCurve.IsSet()
		&& Settings.TurboConfig.V15.BakedPressureCurve->Num() == 32);
	Hold(5.f, 0.5f);
	const float Fraction = FMath::Lerp(0.25f, 0.5f, (FMath::Sqrt(0.5f) - 0.6f) / 0.2f);
	TestTrue(TEXT("Baked asset curve interpolates normalized pressure"),
		FMath::IsNearlyEqual(Engine->GetTurboChargePressure(), Fraction, 0.001f));
	TestNearlyEqual(TEXT("The manifold target uses the same baked curve with partial-throttle vacuum"),
		Engine->GetIntakeManifoldPressure(), Fraction - 0.1f, 0.001f);

	WarmBoost(*Engine, Dt);
	TestTrue(TEXT("The normalized curve has an implicit full-speed endpoint"), Engine->GetTurboChargePressure() > 0.99f);
	float MeasuredPeak = Engine->GetEngineState().EffectiveTorque;
	for (float RPM : {2500.f, 4200.f, 5000.f, 6000.f})
	{
		Hold(5.f, 1.f, false, RPM);
		MeasuredPeak = FMath::Max(MeasuredPeak, Engine->GetEngineState().EffectiveTorque);
	}
	TestNearlyEqual(TEXT("Rated torque agrees with the flat-curve dyno peak"), Engine->GetMaxEngineTorque(), MeasuredPeak, 1.f);
	WarmBoost(*Engine, Dt);

	Hold(0.15f, 0.f);
	const float ShortLiftSpool = Engine->GetTurboSpool();
	const float LiftVacuum = Engine->GetIntakeManifoldPressure();
	TestTrue(TEXT("Lift builds vacuum while the shaft coasts"),
		!Engine->GetEngineState().bIsTurboBlowingOff && ShortLiftSpool > 0.6f && LiftVacuum < 0.f);
	DynoStep(*Engine, 0.001f, 1.f);
	TestTrue(TEXT("Short-lift tip-in starts from the remaining vacuum"),
		Engine->GetIntakeManifoldPressure() > LiftVacuum && Engine->GetIntakeManifoldPressure() < 0.f);
	Hold(0.1f, 1.f);
	const float ShortRecovery = Engine->GetIntakeManifoldPressure();
	WarmBoost(*Engine, Dt);
	Hold(0.6f, 0.f);
	TestTrue(TEXT("Longer lift loses more shaft speed"), Engine->GetTurboSpool() < ShortLiftSpool);
	Hold(0.1f, 1.f);
	TestTrue(TEXT("More remaining shaft speed makes short-lift recovery stronger"),
		Engine->GetIntakeManifoldPressure() < ShortRecovery);

	WarmBoost(*Engine, Dt);
	Hold(0.15f, 1.f, true);
	TestTrue(TEXT("Prolonged spark cut drops shaft drive with the throttle still open"), Engine->GetTurboSpool() < 0.8f
		&& Engine->GetEngineState().EffectiveTorque < 0.f && !Engine->GetEngineState().bIsTurboBlowingOff);

	WarmBoost(*Engine, Dt);
	Hold(0.05f, 1.f, false, 6100.f);
	TestTrue(TEXT("Redline cut reduces boost while retaining shaft speed and positive manifold pressure"),
		!Engine->GetEngineState().bSpark && Engine->GetTurboSpool() > 0.8f
		&& Engine->GetIntakeManifoldPressure() > 0.f && Engine->GetIntakeManifoldPressure() < 1.f);

	WarmBoost(*Engine, Dt);
	Engine->ShutVehicleEngine();
	Hold(0.15f, 1.f);
	TestTrue(TEXT("Shutdown with the crank still turning lets the shaft coast without combustion drive"),
		!Engine->GetEngineState().bFuelInjection && Engine->GetTurboSpool() > 0.6f && Engine->GetTurboSpool() < 0.8f);
	Hold(5.f, 1.f, false, 0.f);
	TestTrue(TEXT("At rest, residual outlet and manifold pressures decay even with the pedal held"),
		Engine->GetEngineState().OperationMode == EVehicleEngineOperationMode::Off
		&& Engine->GetTurboChargePressure() < 0.001f && FMath::Abs(Engine->GetIntakeManifoldPressure()) < 0.001f);

	Turbo.MaxBoostPressure = 0.f;
	Engine->SetTurboConfig(Turbo);
	DynoStep(*Engine, Dt, 1.f);
	TestTrue(TEXT("Zero boost clears the V1.5 state"), !Engine->GetEngineState().TurboV15.bActive
		&& Engine->GetTurboSpool() == 0.f && Engine->GetTurboChargePressure() == 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboV2AntiLagTest, "KinetiForge.Engine.TurboV2.AntiLag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleTurboV2AntiLagTest::RunTest(const FString& Parameters)
{
	using namespace VehicleEngineLegacyBench;
	constexpr float Dt = 1.f / 120.f;
	TStrongObjectPtr<UVehicleEngineComponent> On(NewObject<UVehicleEngineComponent>());
	TStrongObjectPtr<UVehicleEngineComponent> Off(NewObject<UVehicleEngineComponent>());
	Configure(*On);
	Configure(*Off);
	auto Turbo = On->GetTurboConfig();
	Turbo.TurboModel = EVehicleTurboModel::V2;
	Off->SetTurboConfig(Turbo);
	Turbo.bEnableAntiLag = true;
	On->SetTurboConfig(Turbo);

	DynoStep(*On, Dt, 0.f);
	TestFalse(TEXT("Closed pedal without prior load does not activate ALS"), On->GetEngineState().bIsAntiLagTriggered);
	WarmBoost(*On, Dt);
	WarmBoost(*Off, Dt);
	for (int32 Step = 0; Step < 24; ++Step)
	{
		DynoStep(*On, Dt, 0.f);
		DynoStep(*Off, Dt, 0.f);
	}
	const auto& Enabled = On->GetEngineState();
	const auto& Disabled = Off->GetEngineState();
	TestTrue(TEXT("ALS drives the shaft and the BOV can open"), Enabled.bIsAntiLagTriggered
		&& Enabled.TurboV2.AntiLagExhaust > 0.f && Enabled.bIsTurboBlowingOff);
	TestTrue(TEXT("ALS retains shaft speed while the manifold goes into vacuum"),
		Enabled.TurboSpool > Disabled.TurboSpool + 0.1f && On->GetIntakeManifoldPressure() < 0.f);
	TestTrue(TEXT("ALS increases exhaust heat without injecting into the cylinders or adding crank torque"),
		Enabled.ExhaustHeat > Disabled.ExhaustHeat && !Enabled.bFuelInjection
		&& FMath::IsNearlyEqual(Enabled.EffectiveTorque, Disabled.EffectiveTorque, 0.01f));

	DynoStep(*On, Dt, 0.f, true);
	TestTrue(TEXT("Spark cut interrupts an active ALS request"),
		!Enabled.bIsAntiLagTriggered && Enabled.TurboV2.AntiLagExhaust == 0.f);
	for (int32 Step = 0; Step < 12; ++Step) DynoStep(*On, Dt, 0.f);
	TestFalse(TEXT("Spark recovery requires a fresh loaded pull to rearm ALS"), Enabled.bIsAntiLagTriggered);

	WarmBoost(*On, Dt);
	for (int32 Step = 0; Step < 110; ++Step) DynoStep(*On, Dt, 0.f);
	TestTrue(TEXT("A sustained lift keeps ALS available within its one-second window"), Enabled.bIsAntiLagTriggered);
	for (int32 Step = 0; Step < 12; ++Step) DynoStep(*On, Dt, 0.f);
	TestTrue(TEXT("A sustained lift expires ALS"), !Enabled.bIsAntiLagTriggered && Enabled.TurboV2.AntiLagExhaust == 0.f);

	Turbo.AntiLagArmingThrottle = 0.8f;
	Turbo.AntiLagActivationThrottle = 0.2f;
	Turbo.AntiLagMaxDuration = 0.15f;
	On->SetTurboConfig(Turbo);
	for (int32 Step = 0; Step < 120; ++Step) DynoStep(*On, Dt, 0.7f);
	TestTrue(TEXT("The custom arming test starts with charge pressure"), Enabled.TurboV2.ChargeBoost > 0.02f);
	DynoStep(*On, Dt, 0.15f);
	TestFalse(TEXT("The higher arming threshold rejects a loaded 70% pedal"), Enabled.bIsAntiLagTriggered);

	WarmBoost(*On, Dt);
	DynoStep(*On, Dt, 0.25f);
	TestFalse(TEXT("Pedal above the custom activation threshold does not engage ALS"), Enabled.bIsAntiLagTriggered);
	for (int32 Step = 0; Step < 12; ++Step) DynoStep(*On, Dt, 0.15f);
	TestTrue(TEXT("The higher activation threshold engages ALS at 15% pedal"), Enabled.bIsAntiLagTriggered);
	for (int32 Step = 0; Step < 12; ++Step) DynoStep(*On, Dt, 0.15f);
	TestFalse(TEXT("ALS expires with the configured shorter duration"), Enabled.bIsAntiLagTriggered);

	const auto RotorAfterLift = [](float SpeedDeficit, float DriveRatio)
	{
		TStrongObjectPtr<UVehicleEngineComponent> Engine(NewObject<UVehicleEngineComponent>());
		Configure(*Engine);
		auto Config = Engine->GetTurboConfig();
		Config.TurboModel = EVehicleTurboModel::V2;
		Config.bEnableAntiLag = true;
		Config.AntiLagRotorSpeedDeficitForFullDrive = SpeedDeficit;
		Config.AntiLagMaxTurbineDriveRatio = DriveRatio;
		Engine->SetTurboConfig(Config);
		WarmBoost(*Engine, Dt);
		for (int32 Step = 0; Step < 24; ++Step) DynoStep(*Engine, Dt, 0.f);
		return Engine->GetEngineState().TurboV2.Rotor;
	};
	TestTrue(TEXT("A smaller speed deficit retains more shaft speed at the same maximum drive"),
		RotorAfterLift(0.05f, 2.f) > RotorAfterLift(0.30f, 2.f));
	TestTrue(TEXT("A higher drive limit retains more shaft speed at the same speed deficit"),
		RotorAfterLift(0.15f, 4.f) > RotorAfterLift(0.15f, 1.f));
	TestTrue(TEXT("Zero maximum drive behaves like disabled anti-lag"),
		FMath::IsNearlyEqual(RotorAfterLift(0.15f, 0.f), Disabled.TurboV2.Rotor));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboV2IdlePressureTest, "KinetiForge.Engine.TurboV2.IdlePressureAndThrottle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleTurboV2IdlePressureTest::RunTest(const FString& Parameters)
{
	using namespace VehicleEngineLegacyBench;
	constexpr float Dt = 1.f / 120.f;
	TStrongObjectPtr<UVehicleEngineComponent> Engine(NewObject<UVehicleEngineComponent>());
	Configure(*Engine);
	auto Turbo = Engine->GetTurboConfig();
	Turbo.TurboModel = EVehicleTurboModel::V2;
	Engine->SetTurboConfig(Turbo);
	auto NA = Engine->GetNaturallyAspiratedEngineConfig();

	for (const bool bMechanicalStop : {true, false})
	{
		NA.bUseMechanicalIdleThrottle = bMechanicalStop;
		Engine->SetNaturallyAspiratedEngineConfig(NA);

		// Closed-pedal overrun at a high RPM measures vacuum without any prior boost.
		DynoStep(*Engine, Dt, 0.f);
		TestTrue(TEXT("Throttle stop applies only when enabled"),
			bMechanicalStop ? Engine->GetRealThrottleValue() > 0.f : Engine->GetRealThrottleValue() == 0.f);
		TestTrue(TEXT("Overrun vacuum is bounded and independent of the boost instrument"),
			Engine->GetIntakeManifoldPressure() >= -1.f && Engine->GetIntakeManifoldPressure() < 0.f
			&& Engine->GetTurboChargePressure() == 0.f);
		TestEqual(TEXT("Compatibility getter reports manifold vacuum on V2"),
			Engine->GetTurboPressure(), Engine->GetIntakeManifoldPressure());

		// Release the dyno and let the normal idle governor recover the engine unaided.
		FVehicleEngineLegacyProbe::PinRPM(*Engine, 850.f);
		bool bSawIdleRecovery = false;
		float PeakBoost = 0.f;
		for (int32 Step = 0; Step < 360; ++Step)
		{
			Engine->UpdatePhysics(Dt, 0.f, 0.f, false);
			bSawIdleRecovery |= Engine->GetEngineState().bFuelInjection && Engine->GetRealThrottleValue() > 0.f;
			PeakBoost = FMath::Max(PeakBoost, Engine->GetTurboChargePressure());
		}
		TestTrue(TEXT("Idle governor still recovers and runs near target with either throttle-stop setting"),
			bSawIdleRecovery && FMath::IsNearlyEqual(Engine->GetRPM(), NA.EngineIdleRPM, 25.f));
		TestEqual(TEXT("The boost gauge stays steady at zero throughout stationary idle"), PeakBoost, 0.f);
		TestTrue(TEXT("Intake gauge still reports the calculated idle vacuum"),
			Engine->GetIntakeManifoldPressure() >= -1.f && Engine->GetIntakeManifoldPressure() < 0.f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleEngineLegacyCaptureTest,
	"KinetiForge.Engine.Legacy.Capture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleEngineLegacyCaptureTest::RunTest(const FString& Parameters)
{
	using namespace VehicleEngineLegacyBench;
	const FString OutputDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation/KinetiForge/EngineLegacy"));
	if (!IFileManager::Get().MakeDirectory(*OutputDir, true))
	{
		AddError(TEXT("Cannot create legacy capture directory"));
		return false;
	}
	const TCHAR* Scenarios[] = { TEXT("boost_rise"), TEXT("throttle_lift"), TEXT("antilag_lift"),
		TEXT("spark_cut"), TEXT("heat_rise"), TEXT("heat_cool"), TEXT("fuel_decay"),
		TEXT("backfire_impulse"), TEXT("free_rev"), TEXT("rev_limiter") };
	for (const int32 Hz : { 60, 120, 240 })
	{
		const float Dt = 1.f / Hz;
		for (const TCHAR* Scenario : Scenarios)
		{
			const FString Name(Scenario);
			TStrongObjectPtr<UVehicleEngineComponent> Engine(NewObject<UVehicleEngineComponent>());
			Configure(*Engine);
			auto& S = FVehicleEngineLegacyProbe::State(*Engine);
			const bool bLift = Name == TEXT("throttle_lift") || Name == TEXT("antilag_lift");
			const bool bExhaustOnly = Name.StartsWith(TEXT("heat_"))
				|| Name == TEXT("fuel_decay") || Name == TEXT("backfire_impulse");
			if (bLift || Name == TEXT("spark_cut")) WarmBoost(*Engine, Dt);
			if (Name == TEXT("antilag_lift"))
			{
				auto Turbo = Engine->GetTurboConfig();
				Turbo.bEnableAntiLag = true;
				Engine->SetTurboConfig(Turbo);
			}
			if (bExhaustOnly)
			{
				S.bFuelInjection = S.bSpark = Name == TEXT("heat_rise");
				S.RawThrottleInput = 0.f;
				S.RealThrottle = Name.StartsWith(TEXT("heat_")) ? 1.f : 0.f;
				S.ExhaustHeat = Name == TEXT("heat_cool") ? ReferenceHeat : 0.f;
				S.UnburntFuelBuffer = Name == TEXT("fuel_decay") ? 1.f : 0.f;
			}
			if (Name == TEXT("backfire_impulse"))
			{
				auto Exhaust = Engine->GetExhaustConfig();
				Exhaust.ExhaustScavengingStrength = 0.f;
				Exhaust.IgnitionProbability = 1.f;
				S.UnburntFuelBuffer = Exhaust.FlameFuelThreshold;
				S.ExhaustHeat = 0.6f;
				Engine->SetExhaustConfig(Exhaust);
			}
			if (Name == TEXT("rev_limiter")) FVehicleEngineLegacyProbe::PinRPM(*Engine, 6100.f);
			const bool bFreeCrank = Name == TEXT("free_rev") || Name == TEXT("rev_limiter");
			const int32 Steps = (bExhaustOnly ? 30 : 5) * Hz;
			FString Csv(TEXT("time_s,rpm,raw_throttle,real_throttle,spool,legacy_pressure,legacy_heat,legacy_fuel_buffer,injection,spark,antilag,bov,effective_torque,backfire_intensity\n"));
			Csv += Row(0.0, *Engine);
			bool bFinite = true;
			for (int32 Step = 1; Step <= Steps; ++Step)
			{
				if (bExhaustOnly) FVehicleEngineLegacyProbe::ExhaustStep(*Engine, Dt);
				else if (bFreeCrank) Engine->UpdatePhysics(Dt, 1.f, 0.f);
				else DynoStep(*Engine, Dt, bLift ? 0.f : 1.f, Name == TEXT("spark_cut"));
				bFinite &= IsFinite(S);
				Csv += Row(double(Step) / Hz, *Engine);
			}
			TestTrue(FString::Printf(TEXT("%s at %d Hz stays finite"), Scenario, Hz), bFinite);
			const FString Path = FPaths::Combine(OutputDir, FString::Printf(TEXT("%s_%dHz.csv"), Scenario, Hz));
			TestTrue(FString::Printf(TEXT("Write %s"), *Path), FFileHelper::SaveStringToFile(Csv, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
		}
	}
	AddInfo(FString::Printf(TEXT("Legacy reference captures: %s. Protocol/config are defined in this test fixture."), *OutputDir));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
