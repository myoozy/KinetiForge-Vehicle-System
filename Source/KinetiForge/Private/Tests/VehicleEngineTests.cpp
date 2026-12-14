// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#include "VehicleEngineComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/StrongObjectPtr.h"
#include "VehiclePowerUnitBridge.h"

// Calls production code on an unregistered transient component. No world, asset
// edits, copied simulation equations, or public state setters are required.
struct FVehicleEngineTestProbe
{
	static FVehicleEngineSimState& State(UVehicleEngineComponent& Engine) { return Engine.State; }
	static FVehicleEngineRuntimeSettings CaptureSettings(const UVehicleEngineComponent& Engine)
	{
		return Engine.CaptureRuntimeSettings();
	}
	static void ExhaustStep(UVehicleEngineComponent& Engine, float Dt) { Engine.UpdateExhaust(Dt); }
	static bool ConsumeBlowOffEvent(UVehicleEngineComponent& Engine)
	{
		const bool bEvent = Engine.bShouldTriggerTurboBlowOffCallback;
		Engine.bShouldTriggerTurboBlowOffCallback = false;
		return bEvent;
	}
	static void PinRPM(UVehicleEngineComponent& Engine, float RPM)
	{
		Engine.State.EngineRPM = RPM;
		Engine.State.EngineAngularVelocity = RPM * PI / 30.f;
	}
};

namespace VehicleEngineBench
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
		Turbo.FullBoostRPM = 3500.f;
		Turbo.SpoolUpDuration = 0.5f;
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
		auto& State = FVehicleEngineTestProbe::State(Engine);
		State = FVehicleEngineSimState();
		State.OperationMode = EVehicleEngineOperationMode::On;
		State.RevLimiterTimer = NA.RevLimiterTime;
		FVehicleEngineTestProbe::PinRPM(Engine, ReferenceRPM);
	}

	static void DynoStep(UVehicleEngineComponent& Engine, float Dt, float Throttle, bool bDisableSpark = false,
		float RPM = ReferenceRPM)
	{
		// Ideal speed controller: pin before update and before recording. The
		// exhaust sees the one-step crank response inside UpdatePhysics, as in production.
		FVehicleEngineTestProbe::PinRPM(Engine, RPM);
		Engine.UpdatePhysics(Dt, Throttle, 0.f, bDisableSpark);
		FVehicleEngineTestProbe::PinRPM(Engine, RPM);
	}

	static void WarmBoost(UVehicleEngineComponent& Engine, float Dt)
	{
		for (int32 I = 0; I < FMath::RoundToInt(5.f / Dt); ++I)
		{
			DynoStep(Engine, Dt, 1.f);
		}
	}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleEngineExhaustEffectsTest, "KinetiForge.Engine.Exhaust.Effects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleEngineExhaustEffectsTest::RunTest(const FString& Parameters)
{
	using namespace VehicleEngineBench;
	TStrongObjectPtr<UVehicleEngineComponent> Engine(NewObject<UVehicleEngineComponent>());
	constexpr float Dt = 1.f / 120.f;
	Configure(*Engine);
	auto& S = FVehicleEngineTestProbe::State(*Engine);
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
	FVehicleEngineTestProbe::ExhaustStep(*Engine, 1.f);
	const float FuelAfterCut = S.UnburntFuelBuffer;
	const float HeatAfterCut = S.ExhaustHeat;
	TestTrue(TEXT("Fuel cut clears existing fuel and cools the exhaust even with the pedal held"),
		FuelAfterCut > 0.f && FuelAfterCut < FuelBeforeCut && HeatAfterCut < HeatBeforeCut);
	S.UnburntFuelBuffer = FuelBeforeCut;
	S.ExhaustHeat = HeatBeforeCut;
	for (int32 Step = 0; Step < 120; ++Step)
	{
		FVehicleEngineTestProbe::ExhaustStep(*Engine, Dt);
	}
	TestTrue(TEXT("Heat and fuel evolve consistently across step sizes"),
		FMath::IsNearlyEqual(S.UnburntFuelBuffer, FuelAfterCut, 1e-6f)
		&& FMath::IsNearlyEqual(S.ExhaustHeat, HeatAfterCut, 1e-5f));

	FVehicleEngineTestProbe::PinRPM(*Engine, 0.f);
	FVehicleEngineTestProbe::ExhaustStep(*Engine, 1.f);
	TestTrue(TEXT("At rest there is no scavenging flow and the exhaust can still cool"),
		FMath::IsNearlyEqual(S.UnburntFuelBuffer, FuelAfterCut, 1e-6f) && S.ExhaustHeat < HeatAfterCut);

	Configure(*Engine);
	auto Exhaust = Engine->GetExhaustConfig();
	Exhaust.ExhaustScavengingStrength = 0.f;
	Exhaust.IgnitionProbability = 1.f;
	Engine->SetExhaustConfig(Exhaust);
	FVehicleEngineTestProbe::PinRPM(*Engine, 3600.f);
	S.ExhaustHeat = 0.6f;
	S.UnburntFuelBuffer = Exhaust.FlameFuelThreshold;
	FVehicleEngineTestProbe::ExhaustStep(*Engine, Dt);
	TestTrue(TEXT("A hot exhaust can ignite residual fuel after injection ends"),
		!S.bFuelInjection && FMath::IsNearlyEqual(S.BackfireIntensity, 1.f));
	TestTrue(TEXT("Unit event consumes whole buffer"), FMath::IsNearlyZero(S.UnburntFuelBuffer));
	TestTrue(TEXT("Event adds normalized heat spike"), S.ExhaustHeat > 0.74f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboResponseTest, "KinetiForge.Engine.Turbo.Response",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleTurboResponseTest::RunTest(const FString& Parameters)
{
	using namespace VehicleEngineBench;
	TStrongObjectPtr<UVehicleEngineComponent> Engine(NewObject<UVehicleEngineComponent>());
	Configure(*Engine);
	auto Turbo = Engine->GetTurboConfig();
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
	TestTrue(TEXT("Shaft spins before it produces positive boost"),
		Engine->GetTurboSpool() > 0.f && Engine->GetTurboChargePressure() == 0.f);
	Hold(0.25f, 1.f, false, TipInRPM);
	TestTrue(TEXT("Cold tip-in crosses atmospheric pressure"), Engine->GetIntakeManifoldPressure() > 0.f);

	constexpr float LowRPM = 1500.f;
	const float LowRPMFraction = (LowRPM - Turbo.BoostStartRPM) / (Turbo.FullBoostRPM - Turbo.BoostStartRPM);
	Hold(5.f, 1.f, false, Turbo.BoostStartRPM);
	TestNearlyEqual(TEXT("Full pedal at the configured onset produces no boost"), Engine->GetTurboChargePressure(), 0.f, 0.001f);
	Hold(5.f, 1.f, false, LowRPM);
	TestNearlyEqual(TEXT("Full-pedal boost rises linearly between onset and full boost RPM"),
		Engine->GetIntakeManifoldPressure(), Turbo.MaxBoostPressure * LowRPMFraction, 0.001f);
	Hold(5.f, 0.01f, false, LowRPM);
	TestNearlyEqual(TEXT("At low RPM the pedal speed scales the RPM-based shaft target"),
		Engine->GetTurboSpool(), FMath::Sqrt(LowRPM / Turbo.FullBoostRPM) * FMath::Sqrt(0.01f), 0.001f);
	Hold(5.f, 0.5f, false, 5500.f);
	TestNearlyEqual(TEXT("Exhaust drive retains the uncapped RPM ratio independently of pedal"),
		Engine->GetEngineState().Turbo.ExhaustDriveRatio, 5500.f / Turbo.FullBoostRPM, 0.001f);
	TestNearlyEqual(TEXT("Half pedal still limits shaft speed above the full boost RPM"),
		Engine->GetTurboSpool(), FMath::Sqrt(0.5f), 0.001f);
	const float HalfTarget = (0.5f * Turbo.FullBoostRPM - Turbo.BoostStartRPM) / (Turbo.FullBoostRPM - Turbo.BoostStartRPM) - 0.1f;
	TestNearlyEqual(TEXT("Half pedal uses the boost curve and half of the vacuum reference"),
		Engine->GetIntakeManifoldPressure(), HalfTarget, 0.001f);
	const float HalfPedalRotor = Engine->GetTurboSpool();
	// Sample before the default exhaust response drains the surplus (within one 120 Hz frame).
	DynoStep(*Engine, 0.001f, 0.f, false, 5500.f);
	TestTrue(TEXT("Lifting starts shaft coast even with surplus exhaust drive"),
		Engine->GetEngineState().Turbo.ExhaustDriveRatio > 1.f && Engine->GetTurboSpool() < HalfPedalRotor);

	WarmBoost(*Engine, Dt);
	Hold(0.1f, 0.5f);
	TestTrue(TEXT("Half lift lowers manifold pressure without immediately slowing the shaft or its outlet pressure"),
		Engine->GetTurboSpool() > 0.9f && Engine->GetTurboChargePressure() > 0.8f);
	TestNearlyEqual(TEXT("Sustained half lift decays 95 percent toward the partial-pedal target in 100 ms"),
		Engine->GetIntakeManifoldPressure(), FMath::Lerp(1.f, HalfTarget, 0.95f), 0.001f);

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
		Reference.ExhaustDriveResponseTime = 0.f;
		const FVector2f ImmediateRetention = MeasureCut(Reference);
		const FVector2f FilteredRetention = MeasureCut(Turbo);
		TestTrue(TEXT("Exhaust response retains more shaft speed and manifold pressure during a short cut"),
			FilteredRetention.X > ImmediateRetention.X && FilteredRetention.Y > ImmediateRetention.Y);
		const float ExpectedDrive = (TipInRPM / Turbo.FullBoostRPM) * FMath::Pow(0.05f, 0.05f / Turbo.ExhaustDriveResponseTime);
		TestNearlyEqual(TEXT("Exhaust drive decays by the configured T95 response"),
			Engine->GetEngineState().Turbo.ExhaustDriveRatio, ExpectedDrive, 0.001f);
		TestTrue(TEXT("Residual exhaust drive does not produce combustion torque during the cut"),
			!Engine->GetEngineState().bSpark && Engine->GetEngineState().EffectiveTorque < 0.f);
		AddInfo(FString::Printf(TEXT("50 ms cut at %.0f RPM, %d Hz, retained MAP / shaft: "
			"V1.5 immediate %.1f%% / %.1f%%, V1.5 T95 %.0f ms %.1f%% / %.1f%%"),
			TipInRPM, Rate, ImmediateRetention.X * 100.f,
			ImmediateRetention.Y * 100.f, Turbo.ExhaustDriveResponseTime * 1000.f,
			FilteredRetention.X * 100.f, FilteredRetention.Y * 100.f));
	}

	TStrongObjectPtr<UCurveFloat> AssetCurve(NewObject<UCurveFloat>());
	AssetCurve->FloatCurve.AddKey(0.8f, 0.5f);
	AssetCurve->FloatCurve.AddKey(0.6f, 0.25f);
	Turbo.PressureCurve.ExternalCurve = AssetCurve.Get();
	Engine->SetTurboConfig(Turbo);
	const auto Settings = FVehicleEngineTestProbe::CaptureSettings(*Engine);
	TestTrue(TEXT("Runtime settings carry only the baked 32-sample curve"),
		!Settings.TurboConfig.PressureCurve.ExternalCurve
		&& Settings.TurboConfig.PressureCurve.EditorCurveData.GetNumKeys() == 0
		&& Settings.TurboConfig.BakedPressureCurve.IsSet()
		&& Settings.TurboConfig.BakedPressureCurve->Num() == 32);
	const float CurvePedal = FMath::Lerp(Turbo.BoostStartRPM / Turbo.FullBoostRPM, 1.f, FMath::Square(0.7f));
	Hold(5.f, CurvePedal);
	const float Fraction = FMath::Lerp(0.25f, 0.5f, (0.7f - 0.6f) / 0.2f);
	TestTrue(TEXT("Baked asset curve interpolates normalized pressure"),
		FMath::IsNearlyEqual(Engine->GetTurboChargePressure(), Fraction, 0.001f));
	TestNearlyEqual(TEXT("The manifold target uses the same baked curve with partial-throttle vacuum"),
		Engine->GetIntakeManifoldPressure(), Fraction + Turbo.StaticIntakeRestriction * (1.f - CurvePedal), 0.001f);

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
	Hold(2.f * Turbo.RotorCoastDuration, 1.f, false, 6100.f);
	TestTrue(TEXT("A continuous overspeed cut still drains boost without ALS"),
		Engine->GetEngineState().bRevLimiterActive && Engine->GetIntakeManifoldPressure() < 0.1f);

	Turbo.ExhaustDriveResponseTime = 10.f;
	Engine->SetTurboConfig(Turbo);
	Hold(40.f, 1.f, false, 5500.f);
	Engine->ShutVehicleEngine();
	Hold(0.15f, 1.f);
	TestEqual(TEXT("Shutdown clears exhaust reserve even with a slow exhaust response"),
		Engine->GetEngineState().Turbo.ExhaustDriveRatio, 0.f);
	TestTrue(TEXT("Shutdown with the crank still turning lets the shaft coast without combustion drive"),
		!Engine->GetEngineState().bFuelInjection && Engine->GetTurboSpool() > 0.6f && Engine->GetTurboSpool() < 0.8f);
	Hold(5.f, 1.f, false, 0.f);
	TestTrue(TEXT("At rest, residual outlet and manifold pressures decay even with the pedal held"),
		Engine->GetEngineState().OperationMode == EVehicleEngineOperationMode::Off
		&& Engine->GetTurboChargePressure() < 0.001f && FMath::Abs(Engine->GetIntakeManifoldPressure()) < 0.001f);

	Turbo.MaxBoostPressure = 0.f;
	Engine->SetTurboConfig(Turbo);
	DynoStep(*Engine, Dt, 1.f);
	TestTrue(TEXT("Zero boost clears the turbo state"), Engine->GetTurboSpool() == 0.f
		&& Engine->GetTurboChargePressure() == 0.f && Engine->GetIntakeManifoldPressure() == 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboConfigTest, "KinetiForge.Engine.Turbo.LegacySettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleTurboConfigTest::RunTest(const FString& Parameters)
{
	using namespace VehicleEngineBench;
	TStrongObjectPtr<UVehicleEngineComponent> Engine(NewObject<UVehicleEngineComponent>());
	Configure(*Engine);
	FVehicleEngineTurboConfig Turbo;
	TestEqual(TEXT("Legacy onset default"), Turbo.BoostStartRPM, 1200.f);
	// Write tagged properties under their historical names, then load via normal UScriptStruct serialization.
	struct FOldTurboWriter : FObjectAndNameAsStringProxyArchive
	{
		using FObjectAndNameAsStringProxyArchive::FObjectAndNameAsStringProxyArchive;
		virtual FArchive& operator<<(FName& Name) override
		{
			FName Tag = Name;
			if (Name == TEXT("BoostStartRPM")) Tag = TEXT("SpoolStartRPM");
			if (Name == TEXT("PressureResponseTime")) Tag = TEXT("PressureBuildDuration");
			return FNameAsStringProxyArchive::operator<<(Tag);
		}
	};
	FVehicleEngineTurboConfig Old;
	Old.MaxBoostPressure = 1.f;
	Old.BoostStartRPM = 1800.f;
	Old.FullBoostRPM = 4200.f;
	Old.PressureResponseTime = 0.3f;
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, true);
	FOldTurboWriter Save(Writer, false);
	UScriptStruct* Type = FVehicleEngineTurboConfig::StaticStruct();
	Type->SerializeItem(Save, &Old, nullptr);
	FMemoryReader Reader(Bytes, true);
	FObjectAndNameAsStringProxyArchive Load(Reader, false);
	Type->SerializeItem(Load, &Turbo, nullptr);
	TestEqual(TEXT("Migrated onset"), Turbo.BoostStartRPM, 1800.f);
	TestEqual(TEXT("Migrated pressure response"), Turbo.PressureResponseTime, 0.3f);
	Engine->SetTurboConfig(Turbo);
	constexpr float Dt = 1.f / 120.f;
	const auto Hold = [&](int32 Frames, float RPM, float Pedal)
	{
		for (int32 I = 0; I < Frames; ++I) DynoStep(*Engine, Dt, Pedal, false, RPM);
	};
	Hold(600, 1500.f, 1.f);
	TestTrue(TEXT("Below onset the shaft spins without boost"), Engine->GetTurboSpool() > 0.f && Engine->GetTurboChargePressure() == 0.f);
	Hold(600, 3000.f, 1.f);
	TestNearlyEqual(TEXT("Imported thresholds place half boost at their midpoint"), Engine->GetTurboChargePressure(), 0.5f, 0.001f);
	Hold(600, 4200.f, 1.f);
	Hold(1, 1500.f, 1.f);
	TestTrue(TEXT("Dropping below onset preserves residual boost"), Engine->GetTurboChargePressure() > 0.f);
	Hold(600, 4200.f, 1.f);
	Hold(36, 4200.f, 0.f);
	TestNearlyEqual(TEXT("Imported lift time drains 95% of the difference to vacuum"),
		Engine->GetIntakeManifoldPressure(), -0.2f + 1.2f * 0.05f, 0.001f);
	TestNearlyEqual(TEXT("Lift time does not change shaft coast"),
		Engine->GetTurboSpool(), FMath::Pow(0.05f, 0.3f / Turbo.RotorCoastDuration), 0.001f);
	for (float Start : {0.f, Turbo.FullBoostRPM, Turbo.FullBoostRPM + 1.f})
	{
		Turbo.BoostStartRPM = Start;
		Engine->SetTurboConfig(Turbo);
		Hold(600, 2100.f, 1.f);
		TestNearlyEqual(TEXT("Zero or invalid onset retains the V1.5 ramp from rest"),
			Engine->GetTurboChargePressure(), 0.5f, 0.001f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboLiftTest, "KinetiForge.Engine.Turbo.Lift",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleTurboLiftTest::RunTest(const FString& Parameters)
{
	using namespace VehicleEngineBench;
	constexpr float Dt = 1.f / 120.f;
	TStrongObjectPtr<UVehicleEngineComponent> Engine(NewObject<UVehicleEngineComponent>());
	Configure(*Engine);
	auto Turbo = Engine->GetTurboConfig();
	Turbo.bEnableAntiLag = true;
	Turbo.AntiLagTargetPressureRatio = 0.81f;
	Turbo.AntiLagMaxDuration = 0.3f;
	Turbo.BlowOffReleasePedal = 0.2f;
	Turbo.BlowOffMinimumChargePressure = 0.75f;
	Engine->SetTurboConfig(Turbo);
	const auto& State = Engine->GetEngineState();
	const auto ConsumeEvent = [&]() { return FVehicleEngineTestProbe::ConsumeBlowOffEvent(*Engine); };

	DynoStep(*Engine, Dt, 0.3f);
	DynoStep(*Engine, Dt, 0.15f);
	TestFalse(TEXT("A low-pressure release is silent"), ConsumeEvent());
	TestFalse(TEXT("A lift without prior load does not arm ALS"), State.bIsAntiLagTriggered);
	WarmBoost(*Engine, Dt);
	DynoStep(*Engine, Dt, 0.25f);
	TestFalse(TEXT("There is no event above the configured release position"), ConsumeEvent());
	DynoStep(*Engine, Dt, 0.2f);
	TestTrue(TEXT("A charged release through the configured position emits the audio event"), ConsumeEvent());
	for (int32 Step = 0; Step < 24; ++Step) DynoStep(*Engine, Dt, 0.f);
	TestFalse(TEXT("The event is emitted once per lift"), ConsumeEvent());
	TestTrue(TEXT("ALS holds the shaft near its requested speed while the manifold goes into vacuum"),
		State.bIsAntiLagTriggered && State.TurboSpool > 0.9f && Engine->GetIntakeManifoldPressure() < 0.f);
	TestTrue(TEXT("ALS drives exhaust effects with the injectors off and no positive engine torque"),
		State.Turbo.AntiLagExhaust > 0.f && !State.bFuelInjection && State.EffectiveTorque < 0.f);

	DynoStep(*Engine, Dt, 0.f, true);
	TestTrue(TEXT("A spark cut during a lift leaves the exhaust hold active with no cylinder combustion"),
		State.bIsAntiLagTriggered && !State.bSpark && !State.bFuelInjection && State.EffectiveTorque < 0.f);
	DynoStep(*Engine, Dt, 0.f);
	TestTrue(TEXT("Restoring spark during a lift keeps the existing hold"), State.bIsAntiLagTriggered);
	for (int32 Step = 0; Step < 37; ++Step) DynoStep(*Engine, Dt, 0.f);

	WarmBoost(*Engine, Dt);
	const float OverRedlineRPM = Engine->GetNaturallyAspiratedEngineConfig().EngineMaxRPM + 100.f;
	DynoStep(*Engine, Dt, 1.f, false, OverRedlineRPM);
	TestTrue(TEXT("The rev limiter cuts spark while armed ALS retains exhaust drive"),
		State.bRevLimiterActive && !State.bSpark && State.bFuelInjection
		&& State.bIsAntiLagTriggered && State.Turbo.AntiLagExhaust > 0.f && State.EffectiveTorque < 0.f);
	DynoStep(*Engine, Dt, 0.f, false, OverRedlineRPM);
	TestTrue(TEXT("Lifting into the limiter keeps the current hold with cylinder fuel off"),
		State.bIsAntiLagTriggered && !State.bSpark && !State.bFuelInjection && State.EffectiveTorque < 0.f);
	for (int32 Step = 0; Step < 37; ++Step) DynoStep(*Engine, Dt, 1.f, false, OverRedlineRPM);
	TestFalse(TEXT("Continuous limiter cut cannot rearm ALS"), State.bIsAntiLagTriggered);
	ConsumeEvent();
	WarmBoost(*Engine, Dt);
	DynoStep(*Engine, Dt, 0.f);
	TestTrue(TEXT("Applying pedal rearms the next release event"), ConsumeEvent());
	for (int32 Step = 0; Step < 37; ++Step) DynoStep(*Engine, Dt, 0.f);
	TestFalse(TEXT("ALS expires after the configured window"), State.bIsAntiLagTriggered);

	WarmBoost(*Engine, Dt);
	ConsumeEvent();
	for (int32 Step = 0; Step < 48; ++Step) DynoStep(*Engine, Dt, 0.25f);
	TestFalse(TEXT("A partial lift above the activation position leaves ALS armed"), State.bIsAntiLagTriggered);
	const float RotorAtRelease = State.TurboSpool;
	DynoStep(*Engine, Dt, 0.f);
	TestTrue(TEXT("A full release starts ALS even after a slow lift and cylinder fuel cut"),
		State.bIsAntiLagTriggered && !State.bFuelInjection);
	TestTrue(TEXT("ALS holds at most the shaft speed at activation"), State.TurboSpool <= RotorAtRelease + KINDA_SMALL_NUMBER);
	for (int32 Step = 0; Step < 28; ++Step) DynoStep(*Engine, Dt, 0.f);
	TestTrue(TEXT("The hold window is measured from activation"), State.bIsAntiLagTriggered);
	DynoStep(*Engine, Dt, 0.25f);
	TestFalse(TEXT("Reapplying pedal above the activation position stops the hold"), State.bIsAntiLagTriggered);
	DynoStep(*Engine, Dt, 0.f);
	TestFalse(TEXT("A second lift needs a new arming input"), State.bIsAntiLagTriggered);
	ConsumeEvent();

	Turbo.bEnableBlowOffEvent = false;
	Engine->SetTurboConfig(Turbo);
	WarmBoost(*Engine, Dt);
	DynoStep(*Engine, Dt, 0.f);
	TestFalse(TEXT("The audio event can be disabled independently"), ConsumeEvent());
	TestTrue(TEXT("Disabling the audio event leaves ALS available"), State.bIsAntiLagTriggered);

	Configure(*Engine);
	Turbo.AntiLagTargetPressureRatio = 1.f;
	Engine->SetTurboConfig(Turbo);
	const int32 CutSteps = FMath::CeilToInt(Engine->GetNaturallyAspiratedEngineConfig().RevLimiterTime / Dt);
	// Start the cut above boost onset so both shaft and pressure can rise on the first frame.
	const int32 WarmupSteps = FMath::CeilToInt(Turbo.SpoolUpDuration / Dt);
	for (int32 Step = 0; Step < WarmupSteps; ++Step) DynoStep(*Engine, Dt, 1.f);
	const float EntryRotor = State.TurboSpool;
	const float EntryBoost = State.TurboPressure;
	DynoStep(*Engine, Dt, 1.f, false, OverRedlineRPM);
	TestTrue(TEXT("Full ALS builds shaft speed and pressure progressively during a cut"),
		State.TurboSpool > EntryRotor && State.TurboSpool < 1.f
		&& State.TurboPressure > EntryBoost && State.TurboPressure < Turbo.MaxBoostPressure);
	const int32 SettleSteps = FMath::CeilToInt(3.f * (Turbo.SpoolUpDuration + Turbo.PressureResponseTime) / Dt);
	for (int32 Step = 1; Step <= SettleSteps; ++Step)
	{
		const bool bHitLimiter = Step % (CutSteps + 1) == 0;
		DynoStep(*Engine, Dt, 1.f, false, bHitLimiter ? OverRedlineRPM : ReferenceRPM);
	}
	TestNearlyEqual(TEXT("Repeated limiter cuts preserve full boost through spark recovery"),
		State.TurboPressure, Turbo.MaxBoostPressure, 0.01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboRatedTorqueTest, "KinetiForge.Engine.Turbo.RatedTorque",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleTurboRatedTorqueTest::RunTest(const FString& Parameters)
{
	using namespace VehicleEngineBench;
	TStrongObjectPtr<UVehicleEngineComponent> Engine(NewObject<UVehicleEngineComponent>());
	Configure(*Engine);
	TStrongObjectPtr<UCurveFloat> TorqueCurve(NewObject<UCurveFloat>());
	TorqueCurve->FloatCurve.AddKey(800.f, 1.f);
	TorqueCurve->FloatCurve.AddKey(7000.f, 0.2f);
	FVehicleNaturallyAspiratedEngineConfig NA;
	NA.EngineTorqueCurve = TorqueCurve.Get();
	NA.EngineIdleRPM = 800.f;
	NA.EngineMaxRPM = 7000.f;
	Engine->SetNaturallyAspiratedEngineConfig(NA);

	auto Turbo = Engine->GetTurboConfig();
	Turbo.SpoolUpDuration = 0.f;
	Turbo.RotorCoastDuration = 0.f;
	Turbo.PressureResponseTime = 0.001f;
	Turbo.ExhaustDriveResponseTime = 0.f;
	auto& Curve = Turbo.PressureCurve.EditorCurveData;
	Curve.AddKey(18.f / 31.f, 0.f);
	Curve.AddKey(19.f / 31.f, 1.f);
	Curve.AddKey(20.f / 31.f, 0.f);
	Curve.AddKey(30.f / 31.f, 0.f);
	Engine->SetTurboConfig(Turbo);

	float Peak = 0.f;
	float PeakRPM = 0.f;
	for (int32 RPM = 800; RPM <= 7000; ++RPM)
	{
		DynoStep(*Engine, 0.01f, 1.f, false, static_cast<float>(RPM));
		if (Engine->GetEngineState().EffectiveTorque > Peak)
		{
			Peak = Engine->GetEngineState().EffectiveTorque;
			PeakRPM = static_cast<float>(RPM);
		}
	}
	// Refine the dyno sweep around its best RPM so a sharp peak between integer RPMs is measured.
	for (int32 Offset = -100; Offset <= 100; ++Offset)
	{
		DynoStep(*Engine, 0.01f, 1.f, false, PeakRPM + Offset * 0.01f);
		Peak = FMath::Max(Peak, Engine->GetEngineState().EffectiveTorque);
	}
	const float ExpectedPeakRPM = FMath::Lerp(Turbo.BoostStartRPM, Turbo.FullBoostRPM, FMath::Square(19.f / 31.f));
	TestNearlyEqual(TEXT("The dyno catches the narrow pressure peak at its configured shaft speed"),
		PeakRPM, ExpectedPeakRPM, 1.f);
	AddInfo(FString::Printf(TEXT("Narrow pressure peak: rated %.3f Nm, dyno %.3f Nm"), Engine->GetMaxEngineTorque(), Peak));
	TestNearlyEqual(TEXT("Rated torque matches a full-pedal dyno sweep with a narrow pressure peak"),
		Engine->GetMaxEngineTorque(), Peak, 0.05f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
