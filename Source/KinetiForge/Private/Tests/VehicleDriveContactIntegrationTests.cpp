// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#if WITH_DEV_AUTOMATION_TESTS

#include "VehicleDriveAssemblyComponent.h"
#include "VehicleFrozenBaseline.h"
#include "VehicleAxleAssemblyComponent.h"
#include "VehicleWheelComponent.h"
#include "VehicleWheelBridge.h"
#include "VehicleWheelCoordinatorComponent.h"
#include "VehicleEngineComponent.h"
#include "VehicleClutchComponent.h"
#include "VehicleGearboxComponent.h"
#include "VehiclePowerUnitBridge.h"
#include "VehiclePhysicsBodyBinding.h"
#include "VehiclePhysicsScene.h"
#include "VehiclePhysicsStep.h"
#include "VehicleUtilities.h"
#include "KinetiForge.h"
#include "Components/BoxComponent.h"
#include "Chaos/ParticleHandle.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PBDRigidsSolver.h"
#include "Engine/Engine.h"
#include "TimerManager.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#include "UObject/Script.h"
#endif

struct FVehicleDriveContactIntegrationProbe
{
	static TSharedPtr<FVehiclePhysicsStep, ESPMode::ThreadSafe> Step(UVehicleDriveAssemblyComponent& Drive)
	{
		return Drive.GetPhysicsStep();
	}
	static TSharedPtr<FVehiclePowerUnitBridge, ESPMode::ThreadSafe> PowerUnit(UVehicleDriveAssemblyComponent& Drive)
	{
		return Drive.GetPowerUnitBridge();
	}
};

namespace VehicleDriveContactIntegration
{
	struct FWorldOwner
	{
		UWorld* World = nullptr;
		~FWorldOwner() { if (World) World->DestroyWorld(false); }
	};

	UWorld* CreateWorld(FAutomationTestBase& Test, FWorldOwner& Owner, bool bSimulateRigidBodies = false)
	{
		Owner.World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("VehicleDriveContactIntegration"),
			nullptr, true, ERHIFeatureLevel::Num, nullptr, true);
		if (!Test.TestNotNull(TEXT("Contact integration world created"), Owner.World)) return nullptr;
		Owner.World->InitWorld(UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
			.RequiresHitProxies(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(bSimulateRigidBodies).SetTransactional(false));
		if (!Test.TestNotNull(TEXT("Contact integration Chaos scene created"), Owner.World->GetPhysicsScene())) return nullptr;
		Owner.World->GetPhysicsScene()->GetSolver()->DisableAsyncMode();
		Owner.World->GetPhysicsScene()->GetSolver()->SetThreadingMode_External(Chaos::EThreadingModeTemp::SingleThread);
		return Owner.World;
	}

	void Flush(UWorld& World)
	{
		const FVector Gravity(0.f, 0.f, -980.f);
		World.GetPhysicsScene()->SetUpForFrame(&Gravity, 1.f / 60.f, 0.f, 1.f / 60.f, 1.f / 60.f, 1, false);
		World.GetPhysicsScene()->StartFrame();
		World.GetPhysicsScene()->EndFrame();
		World.GetPhysicsScene()->WaitPhysScenes();
	}

	UBoxComponent* AddBox(UWorld& World, const TCHAR* Name, const FVector& Location,
		const FVector& Extent, const bool bDynamic)
	{
		AActor* Actor = World.SpawnActor<AActor>(Location, FRotator::ZeroRotator);
		if (!Actor) return nullptr;
		UBoxComponent* Box = NewObject<UBoxComponent>(Actor, Name);
		Actor->AddInstanceComponent(Box);
		Actor->SetRootComponent(Box);
		Box->SetBoxExtent(Extent);
		Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Box->SetCollisionObjectType(bDynamic ? ECC_PhysicsBody : ECC_WorldStatic);
		Box->SetCollisionResponseToAllChannels(ECR_Block);
		Box->SetMobility(bDynamic ? EComponentMobility::Movable : EComponentMobility::Static);
		Box->SetSimulatePhysics(bDynamic);
		Box->SetEnableGravity(false);
		if (bDynamic) Box->SetMassOverrideInKg(NAME_None, 10000.f, true);
		Box->RegisterComponent();
		Box->RecreatePhysicsState();
		Box->SetWorldLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
		return Box;
	}

	struct FVehicle
	{
		APawn* Actor = nullptr;
		UBoxComponent* Chassis = nullptr;
		UVehicleAxleAssemblyComponent* Axle = nullptr;
		UVehicleDriveAssemblyComponent* Drive = nullptr;
	};

	FVehicle CreateVehicle(UWorld& World, const FVector& Location)
	{
		FVehicle Vehicle;
		Vehicle.Actor = World.SpawnActor<APawn>(Location, FRotator::ZeroRotator);
		if (!Vehicle.Actor) return Vehicle;

		Vehicle.Chassis = NewObject<UBoxComponent>(Vehicle.Actor, TEXT("ContactChassis"));
		Vehicle.Actor->AddInstanceComponent(Vehicle.Chassis);
		Vehicle.Actor->SetRootComponent(Vehicle.Chassis);
		Vehicle.Chassis->SetBoxExtent(FVector(50.f));
		Vehicle.Chassis->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Vehicle.Chassis->SetCollisionObjectType(ECC_PhysicsBody);
		Vehicle.Chassis->SetCollisionResponseToAllChannels(ECR_Block);
		Vehicle.Chassis->SetSimulatePhysics(true);
		Vehicle.Chassis->SetEnableGravity(true);
		Vehicle.Chassis->SetMassOverrideInKg(NAME_None, 600.f, true);
		Vehicle.Chassis->RegisterComponent();
		Vehicle.Chassis->RecreatePhysicsState();
		Vehicle.Chassis->SetWorldLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);

		Vehicle.Axle = NewObject<UVehicleAxleAssemblyComponent>(Vehicle.Actor, TEXT("ContactAxle"));
		Vehicle.Actor->AddInstanceComponent(Vehicle.Axle);
		Vehicle.Axle->SetupAttachment(Vehicle.Chassis);
		Vehicle.Axle->SetRelativeLocation(FVector(0.f, 0.f, -55.f));
		FVehicleAxleConfig AxleConfig = Vehicle.Axle->GetAxleConfig();
		AxleConfig.SwaybarStiffness = 14000.f;
		Vehicle.Axle->SetAxleConfig(AxleConfig);
		Vehicle.Axle->SetAxleSuspensionType(EVehicleAxleSuspensionType::Independent);
		Vehicle.Axle->RegisterComponent();
		UVehicleWheelComponent* LeftWheel = nullptr;
		UVehicleWheelComponent* RightWheel = nullptr;
		Vehicle.Axle->GetWheels(LeftWheel, RightWheel);
		for (UVehicleWheelComponent* Wheel : {LeftWheel, RightWheel})
		{
			if (!Wheel) continue;
			FVehicleWheelConfig WheelConfig = Wheel->GetWheelConfig();
			WheelConfig.Radius = 33.f;
			WheelConfig.Width = 20.f;
			WheelConfig.Inertia = 1.3f;
			Wheel->SetWheelConfig(WheelConfig);
			FVehicleSuspensionKinematicsConfig Kinematics = Wheel->GetSuspensionKinematicsConfig();
			Kinematics.SuspensionType = EVehicleIndependentSuspensionType::StraightLine;
			Kinematics.TraceChannel = ECC_WorldStatic;
			Kinematics.RayCastMode = EVehicleSuspensionRayCastMode::SphereTrace;
			Wheel->SetSuspensionKinematicsConfig(Kinematics);
			Wheel->SetSprungMass(300.f);
		}

		Vehicle.Drive = NewObject<UVehicleDriveAssemblyComponent>(Vehicle.Actor, TEXT("ContactDrive"));
		Vehicle.Actor->AddInstanceComponent(Vehicle.Drive);
		Vehicle.Drive->SetupAttachment(Vehicle.Chassis);
		Vehicle.Drive->bUpdatePhysicsAutomatically = true;
		Vehicle.Drive->AutoGearboxConfig.bAutomaticGearbox = false;
		FVehicleAxleSpawnTemplate AxleTemplate;
		AxleTemplate.bUseExistingComponent = true;
		AxleTemplate.AxleComponentName = Vehicle.Axle->GetFName();
		Vehicle.Drive->AxleTemplates = {AxleTemplate};
		Vehicle.Drive->RegisterComponent();
		return Vehicle;
	}

	void Prepare(FVehicle& Vehicle)
	{
		Vehicle.Actor->DispatchBeginPlay();
		// The power bridge is deferred until BeginPlay; the second GT refresh publishes the bound entry.
		Vehicle.Drive->TickComponent(1.f / 60.f, LEVELTICK_All, nullptr);
		Vehicle.Drive->TickComponent(1.f / 60.f, LEVELTICK_All, nullptr);
		Vehicle.Drive->InputAssistConfig.bAutomaticClutch = false;
		Vehicle.Drive->InputAssistConfig.bAutoHold = false;
		Vehicle.Drive->GetEngine()->StartVehicleEngine();
		Vehicle.Drive->GetGearbox()->ShiftToTargetGear(1, true);
	}

	void RefreshPublishedState(FVehicle& Vehicle)
	{
		Vehicle.Drive->GetEngine()->RefreshPublishedRuntimeState();
		Vehicle.Axle->RefreshPublishedAxleState();
		for (UVehicleWheelComponent* Wheel : Vehicle.Drive->GetWheels()) Wheel->RefreshPublishedWheelState();
	}

	TSharedPtr<FVehiclePhysicsScene, ESPMode::ThreadSafe> GetScene(UWorld& World)
	{
		FKinetiForgeModule& Module = FModuleManager::Get().GetModuleChecked<FKinetiForgeModule>(TEXT("KinetiForge"));
		return Module.AcquirePhysicsScene(World.GetPhysicsScene());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleDriveGroundContactTest,
	"KinetiForge.Drivetrain.FixedDrive.StaticContactFrozenBaseline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleDriveGroundContactTest::RunTest(const FString& Parameters)
{
	using namespace VehicleDriveContactIntegration;
	FVehicleFrozenBaseline Baseline;
	if (!Baseline.Load(*this, TEXT("static-contact.csv"), 24, 20)) return false;
	FWorldOwner Owner;
	UWorld* World = CreateWorld(*this, Owner);
	if (!World) return false;
	if (!TestNotNull(TEXT("Static floor created"), AddBox(*World, TEXT("ContactFloor"),
		FVector(250.f, 0.f, -20.f), FVector(1000.f, 300.f, 20.f), false))) return false;
	// Raise only the left wheel track to exercise independent suspension and anti-roll coupling.
	if (!TestNotNull(TEXT("Raised left road strip created"), AddBox(*World, TEXT("RaisedStrip"),
		FVector(0.f, -80.f, 3.f), FVector(500.f, 25.f, 3.f), false))) return false;
	FVehicle Vehicle = CreateVehicle(*World, FVector(0.f, 0.f, 80.f));
	if (!TestTrue(TEXT("Complete contact vehicle registered"), Vehicle.Drive && Vehicle.Axle && Vehicle.Chassis)) return false;
	Flush(*World);
	Prepare(Vehicle);
	const auto Entry = FVehicleDriveContactIntegrationProbe::Step(*Vehicle.Drive);
	if (!TestTrue(TEXT("Contact runtime entry is active"), Entry && !Entry->IsStopped())) return false;
	if (!TestEqual(TEXT("Contact fixture has two wheels"), Vehicle.Drive->GetWheels().Num(), 2)) return false;
	int32 GroundSamples = 0;
	for (int32 Frame = 0; Frame < 24; ++Frame)
	{
		Vehicle.Drive->InputThrottle(0.35f, Frame == 0);
		Vehicle.Drive->InputBrake(Frame > 15 ? 0.1f : 0.f);
		Flush(*World);
		RefreshPublishedState(Vehicle);
		const auto Wheels = Vehicle.Drive->GetWheels();
		const auto& Left = Wheels[0]->GetSuspensionState();
		const auto& Right = Wheels[1]->GetSuspensionState();
		GroundSamples += int32(Left.bHitGround) + int32(Right.bHitGround);
		Baseline.CheckRow(*this, Frame, {
			Vehicle.Drive->GetEngine()->GetRPM(), Vehicle.Axle->GetAngularVelocity(),
			Vehicle.Chassis->GetComponentLocation().Z, Vehicle.Chassis->GetPhysicsLinearVelocity().Z,
			double(Left.bHitGround), Left.ForceAlongImpactNormal, Left.HubChassisLocation.X,
			Left.HubChassisLocation.Y, Left.HubChassisLocation.Z, Left.StrutCurrentLength,
			Wheels[0]->GetAngularVelocity(), Left.ImpactWorldLocation.Z,
			double(Right.bHitGround), Right.ForceAlongImpactNormal, Right.HubChassisLocation.X,
			Right.HubChassisLocation.Y, Right.HubChassisLocation.Z, Right.StrutCurrentLength,
			Wheels[1]->GetAngularVelocity(), Right.ImpactWorldLocation.Z},
			{0.02,0.02,0.15,0.15,0,1,0.05,0.05,0.05,0.05,0.05,0.05,0,1,0.05,0.05,0.05,0.05,0.05,0.05});
		if (Frame < 2)
		{
			TestTrue(TEXT("Both wheels have startup contact"), Left.bHitGround && Right.bHitGround);
			TestTrue(TEXT("Both wheels have startup load"), FMath::Abs(Left.ForceAlongImpactNormal) > 1.f
				&& FMath::Abs(Right.ForceAlongImpactNormal) > 1.f);
		}
		if (Frame == 0)
			TestTrue(TEXT("Left contact sees the raised surface"), Left.ImpactWorldLocation.Z > Right.ImpactWorldLocation.Z + 2.f);
	}
	TestTrue(TEXT("Ground-to-air run included both-wheel contact"), GroundSamples >= 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleDriveDynamicContactReactionTest,
	"KinetiForge.Drivetrain.FixedDrive.DynamicContactReactionSamePhase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVehicleDriveDynamicContactReactionTest::RunTest(const FString& Parameters)
{
	using namespace VehicleDriveContactIntegration;
	FVehicleFrozenBaseline Baseline;
	if (!Baseline.Load(*this, TEXT("dynamic-contact.csv"), 12, 11)) return false;
	FWorldOwner Owner;
	UWorld* World = CreateWorld(*this, Owner);
	if (!World) return false;
	FVehicle Vehicle = CreateVehicle(*World, FVector(0.f, 0.f, 80.f));
	UBoxComponent* Platform = AddBox(*World, TEXT("DynamicPlatform"), FVector(0.f, 0.f, -20.f), FVector(140.f, 120.f, 20.f), true);
	if (!TestTrue(TEXT("Complete vehicle and dynamic platform created"), Vehicle.Drive && Vehicle.Axle && Vehicle.Chassis && Platform)) return false;
	Platform->SetPhysicsLinearVelocity(FVector(0.f, 35.f, 0.f));
	Flush(*World);
	Prepare(Vehicle);
	if (!TestEqual(TEXT("Dynamic fixture has two wheels"), Vehicle.Drive->GetWheels().Num(), 2)) return false;
	const auto Entry = FVehicleDriveContactIntegrationProbe::Step(*Vehicle.Drive);
	if (!TestTrue(TEXT("Dynamic-contact runtime entry is active"), Entry && !Entry->IsStopped())) return false;
	const auto Scene = GetScene(*World);
	if (!TestNotNull(TEXT("Dynamic contact scene host"), Scene.Get())) return false;
	const auto PlatformIdentity = FVehiclePhysicsBodyIdentity::Capture(Platform->GetBodyInstance());
	if (!TestTrue(TEXT("Platform body identity captured"), PlatformIdentity.IsValid())) return false;
	TArray<FVector> PhaseImpulses;
	PhaseImpulses.Reserve(12);
	const auto Observer = Scene->RegisterStep([&PhaseImpulses, PlatformIdentity]
		(float, const FVehiclePhysicsExecutionContext& Context)
	{
		const auto* Handle = Context.ResolveBody(PlatformIdentity);
		PhaseImpulses.Add(Handle ? FVector(Handle->LinearImpulse()) : FVector::ZeroVector);
	});
	if (!TestNotNull(TEXT("Same-phase observer registered after vehicle"), Observer.Get())) return false;
	ON_SCOPE_EXIT { Scene->UnregisterStep(Observer); };
	int32 ContactSamples = 0;
	float PlatformDeltaY = 0.f;
	bool bSawLoadedReaction = false;
	bool bComparedLoadedReaction = false;
	for (int32 Frame = 0; Frame < 12; ++Frame)
	{
		Vehicle.Drive->InputThrottle(0.45f, Frame == 0);
		const float PreviousY = Platform->GetPhysicsLinearVelocity().Y;
		Flush(*World);
		RefreshPublishedState(Vehicle);
		PlatformDeltaY += Platform->GetPhysicsLinearVelocity().Y - PreviousY;
		const auto Wheels = Vehicle.Drive->GetWheels();
		const auto& Left = Wheels[0]->GetSuspensionState();
		const auto& Right = Wheels[1]->GetSuspensionState();
		const int32 Contacts = int32(Left.bHitGround) + int32(Right.bHitGround);
		const float Load = Left.ForceAlongImpactNormal + Right.ForceAlongImpactNormal;
		ContactSamples += Contacts;
		TestEqual(TEXT("Same-phase observer ran once per step"), PhaseImpulses.Num(), Frame + 1);
		if (!PhaseImpulses.IsValidIndex(Frame)) return false;
		TestTrue(TEXT("Left load matches frozen reference"), FMath::Abs(Left.ForceAlongImpactNormal - Baseline.Get(Frame,0)) <= 1.0);
		TestTrue(TEXT("Right load matches frozen reference"), FMath::Abs(Right.ForceAlongImpactNormal - Baseline.Get(Frame,1)) <= 1.0);
		if (Contacts > 0 && Load > 1.f)
			bSawLoadedReaction |= PhaseImpulses[Frame].Size() > 1.f;
		const FVector ExpectedImpulse(Baseline.Get(Frame,4), Baseline.Get(Frame,5), Baseline.Get(Frame,6));
		if (Contacts > 0 && Load > 1.f && Baseline.Get(Frame,2) > 0 && Baseline.Get(Frame,3) > 1.0
			&& PhaseImpulses[Frame].Size() > 1.f && ExpectedImpulse.Size() > 1.f)
		{
			bComparedLoadedReaction = true;
			TestTrue(TEXT("Loaded reaction matches frozen same-phase impulse"),
				PhaseImpulses[Frame].Equals(ExpectedImpulse, FMath::Max(1.0, ExpectedImpulse.Size() * 0.1)));
		}
	}
	TestTrue(TEXT("Vehicle had dynamic-platform contacts"), ContactSamples >= 8);
	TestTrue(TEXT("Loaded contacts produced same-phase reaction"), bSawLoadedReaction);
	TestTrue(TEXT("At least one loaded reaction was compared with frozen data"), bComparedLoadedReaction);
	TestTrue(TEXT("Platform velocity changed under contact"), FMath::Abs(PlatformDeltaY) > 0.01f);
	const double ExpectedDeltaY = Baseline.Get(11,7);
	TestTrue(TEXT("Accumulated platform response matches frozen reference"),
		FMath::Abs(PlatformDeltaY - ExpectedDeltaY) <= FMath::Max(0.1, FMath::Abs(ExpectedDeltaY) * 0.1));
	return true;
}

namespace
{
	struct FTurboRoadVehicle
	{
		AActor* Actor = nullptr;
		UVehicleDriveAssemblyComponent* Drive = nullptr;
		UVehicleEngineComponent* Engine = nullptr;
		UVehicleGearboxComponent* Gearbox = nullptr;
		UPrimitiveComponent* Chassis = nullptr;
		UVehicleWheelCoordinatorComponent* WheelCoordinator = nullptr;
		TSharedPtr<FVehiclePowerUnitBridge, ESPMode::ThreadSafe> Bridge;
		TArray<TSharedPtr<FVehicleWheelBridge, ESPMode::ThreadSafe>> WheelBridges;
		FVector StartLocation;
		int32 LiftFrame = INDEX_NONE;
		int32 ReapplyFrame = INDEX_NONE;
		int32 ShiftFrame = INDEX_NONE;
		int32 GroundedFrames = 0;
		int32 SparkCutFrames = 0;
		int32 RecoveryFrame = INDEX_NONE;
		float BeforeLiftPressure = 0.f;
		float BeforeLiftSpool = 0.f;
		float AfterLiftPressure = 0.f;
		float AfterLiftSpool = 0.f;
		float PeakLiftSpool = 0.f;
		float AfterLiftManifold = 0.f;
		float ReapplyPressure = 0.f;
		float BeforeShiftPressure = 0.f;
		float CutPressure = 0.f;
		float PeakClutchTorque = 0.f;
		float RatedClutchTorque = 0.f;
		float PeakSpeed = 0.f;
		float PeakDrivenTireForce = 0.f;
		float PeakWheelTorque = 0.f;
		float LiftTriggerBar = 0.2f;
		bool bSawAntiLagOnLift = false;
		bool bSawAntiLagOnCut = false;
		int32 RedlineFrame = INDEX_NONE;
		int32 SteadyFrames = 0;
		int32 FiringFrames = 0;
		float EntryManifold = 0.f;
		float EntrySpool = 0.f;
		float SteadyManifold = 0.f;
		float SteadySpool = 0.f;
		float SteadyClutchTorque = 0.f;
		float SteadyStartSpeed = 0.f;
	};

	struct FTurboRoadRun
	{
		VehicleDriveContactIntegration::FWorldOwner Owner;
		FAutomationTestBase* Test = nullptr;
		TArray<FTurboRoadVehicle> Vehicles;
		int32 Frame = 0;
		bool bHoldRedline = false;
		static constexpr int32 RedlineRate = 240;
		static constexpr float RollingStartMps = 9.f;

		~FTurboRoadRun()
		{
			if (!Owner.World) return;
			Owner.World->DestroyWorld(false);
			GEngine->DestroyWorldContext(Owner.World);
			Owner.World = nullptr;
		}

		void SampleRedline(FTurboRoadVehicle& Car)
		{
			constexpr int32 FramesPerRoadFrame = RedlineRate / 60;
			if (Frame == 60 * FramesPerRoadFrame)
			{
				Car.Chassis->SetPhysicsLinearVelocity(Car.Chassis->GetForwardVector() * (100.f * RollingStartMps));
				Car.Drive->InputThrottle(0.6f, true);
			}
			if (Frame >= 72 * FramesPerRoadFrame && Frame < 108 * FramesPerRoadFrame)
			{
				Car.Drive->InputClutch(1.f - (Frame - 72.f * FramesPerRoadFrame) / (36.f * FramesPerRoadFrame), true);
			}
			if (Frame < 108 * FramesPerRoadFrame) return;
			if (Frame == 108 * FramesPerRoadFrame)
			{
				Car.Drive->InputClutch(0.f, true);
				Car.Drive->InputThrottle(1.f, true);
			}

			const auto Result = Car.Bridge->ReadResult();
			const auto& Engine = Result.EngineState;
			if (Car.RedlineFrame == INDEX_NONE)
			{
				if (Engine.bRevLimiterActive)
				{
					Car.RedlineFrame = Frame;
				}
				else
				{
					Car.EntryManifold = Engine.TurboPressure;
					Car.EntrySpool = Engine.TurboSpool;
				}
				return;
			}
			const int32 FramesSinceRedline = Frame - Car.RedlineFrame;
			const float SpeedMps = Result.Telemetry.AbsoluteWorldLinearVelocity.Size2D();
			if (FramesSinceRedline == 2 * RedlineRate) Car.SteadyStartSpeed = SpeedMps;
			if (FramesSinceRedline <= 2 * RedlineRate || FramesSinceRedline > 4 * RedlineRate) return;

			++Car.SteadyFrames;
			Car.FiringFrames += Engine.bSpark && Engine.bFuelInjection;
			Car.SteadyManifold += Engine.TurboPressure;
			Car.SteadySpool += Engine.TurboSpool;
			Car.SteadyClutchTorque += Result.ClutchState.ClutchTorque;
			if (FramesSinceRedline == 4 * RedlineRate)
			{
				const float Factor = 1.f / Car.SteadyFrames;
				Test->AddInfo(FString::Printf(TEXT("ALS off, exhaust T95 %.3f s at redline: entry %.3f bar / %.3f shaft; steady %.3f bar / %.3f shaft, "
					"%.1f%% firing, %.1f Nm mean clutch torque, %.2f -> %.2f m/s"),
					Car.Engine->GetTurboConfig().ExhaustDriveResponseTime, Car.EntryManifold, Car.EntrySpool,
					Car.SteadyManifold * Factor, Car.SteadySpool * Factor, 100.f * Car.FiringFrames * Factor,
					Car.SteadyClutchTorque * Factor, Car.SteadyStartSpeed, SpeedMps));
			}
		}

		void Sample(FTurboRoadVehicle& Vehicle, bool bCanLift)
		{
			const FVehiclePowerUnitResult Result = Vehicle.Bridge->ReadResult();
			const auto& Engine = Result.EngineState;
			const float Pressure = Engine.TurboPressure;
			Vehicle.GroundedFrames += Result.Telemetry.NumOfWheelsOnGround >= 2;
			Vehicle.PeakSpeed = FMath::Max(Vehicle.PeakSpeed, Result.Telemetry.AbsoluteWorldLinearVelocity.Size2D());
			Vehicle.PeakClutchTorque = FMath::Max(Vehicle.PeakClutchTorque, FMath::Abs(Result.ClutchState.ClutchTorque));
			Vehicle.RatedClutchTorque = Result.ClutchState.MaxClutchTorque;
			for (const auto& Wheel : Vehicle.WheelBridges)
			{
				const auto WheelResult = Wheel->ReadResult();
				const float WheelTorque = FMath::Abs(WheelResult.WheelState.DriveTorque);
				Vehicle.PeakWheelTorque = FMath::Max(Vehicle.PeakWheelTorque, WheelTorque);
				if (WheelTorque > 5.f)
				{
					Vehicle.PeakDrivenTireForce = FMath::Max(Vehicle.PeakDrivenTireForce,
						FMath::Abs(WheelResult.WheelState.TireForce2D.X));
				}
			}
			if (Frame < 60) return;
			if (Frame == 60)
			{
				// Begin the in-gear pull already rolling, so clutch launch and
				// stall recovery do not decide the turbo comparison.
				Vehicle.Chassis->SetPhysicsLinearVelocity(Vehicle.Chassis->GetForwardVector() * (100.f * RollingStartMps));
				Vehicle.Drive->InputThrottle(0.6f, true);
			}
			if (Frame < 72) return;
			if (Frame < 108)
			{
				Vehicle.Drive->InputClutch(1.f - (Frame - 72.f) / 36.f, true);
				return;
			}
			if (Frame == 108)
			{
				Vehicle.Drive->InputClutch(0.f, true);
				Vehicle.Drive->InputThrottle(1.f, true);
			}
			if (bCanLift && Vehicle.LiftFrame == INDEX_NONE && Pressure > Vehicle.LiftTriggerBar && Engine.bSpark && Engine.bFuelInjection)
			{
				if (Engine.EngineRPM <= Vehicle.Engine->GetTurboConfig().AntiLagMinRPM) return;
				Vehicle.LiftFrame = Frame;
				Vehicle.BeforeLiftPressure = Pressure;
				Vehicle.BeforeLiftSpool = Engine.TurboSpool;
				Vehicle.Drive->InputThrottle(0.f, true);
			}
			if (Vehicle.LiftFrame != INDEX_NONE && Vehicle.ReapplyFrame == INDEX_NONE)
			{
				Vehicle.bSawAntiLagOnLift |= Engine.bIsAntiLagTriggered;
				Vehicle.PeakLiftSpool = FMath::Max(Vehicle.PeakLiftSpool, Engine.TurboSpool);
				if (Frame == Vehicle.LiftFrame + 12)
				{
					Vehicle.ReapplyFrame = Frame;
					Vehicle.AfterLiftPressure = Pressure;
					Vehicle.AfterLiftSpool = Engine.TurboSpool;
					Vehicle.AfterLiftManifold = Engine.TurboPressure;
					Vehicle.Drive->InputThrottle(1.f, true);
				}
			}
			if (Vehicle.ReapplyFrame != INDEX_NONE && Frame == Vehicle.ReapplyFrame + 6)
			{
				Vehicle.ReapplyPressure = Pressure;
			}
			const bool bReadyForShift = Pressure > FMath::Max(0.12f, Vehicle.AfterLiftPressure + 0.08f);
			if (Vehicle.ReapplyFrame != INDEX_NONE && Vehicle.ShiftFrame == INDEX_NONE
				&& Frame >= Vehicle.ReapplyFrame + 6 && bReadyForShift
				&& Engine.bSpark && Engine.bFuelInjection)
			{
				Vehicle.ShiftFrame = Frame;
				Vehicle.BeforeShiftPressure = Pressure;
				Vehicle.Drive->ShiftToTargetGear(2, 0.f, false);
				Test->TestTrue(TEXT("Sequential shift commands spark cut"), Vehicle.Gearbox->GetShouldCutSpark());
			}
			if (Vehicle.ShiftFrame != INDEX_NONE && Frame > Vehicle.ShiftFrame)
			{
				if (Vehicle.Gearbox->GetShouldCutSpark() && !Engine.bSpark && Engine.bFuelInjection)
				{
					++Vehicle.SparkCutFrames;
					Vehicle.bSawAntiLagOnCut |= Engine.bIsAntiLagTriggered;
					Vehicle.CutPressure = Pressure;
				}
				if (Vehicle.RecoveryFrame == INDEX_NONE && Vehicle.Gearbox->GetCurrentGear() == 2 && Engine.bSpark && Engine.bFuelInjection)
				{
					Vehicle.RecoveryFrame = Frame;
				}
			}
		}

		bool Advance()
		{
			constexpr int32 BatchSize = 4;
			const float DeltaTime = bHoldRedline ? 1.f / RedlineRate : 1.f / 60.f;
			for (int32 Index = 0; Index < BatchSize; ++Index)
			{
				for (auto& Vehicle : Vehicles) Vehicle.Drive->TickComponent(DeltaTime, LEVELTICK_All, nullptr);
				const FVector Gravity(0.f, 0.f, -980.f);
				auto* Physics = Owner.World->GetPhysicsScene();
				Physics->SetUpForFrame(&Gravity, DeltaTime, 0.f, DeltaTime, DeltaTime, 1, false);
				Physics->StartFrame();
				Physics->WaitPhysScenes();
				Physics->EndFrame();
				for (auto& Vehicle : Vehicles) Vehicle.WheelCoordinator->TickComponent(DeltaTime, LEVELTICK_All, nullptr);
				++Frame;
				if (bHoldRedline)
				{
					for (auto& Vehicle : Vehicles) SampleRedline(Vehicle);
					continue;
				}
				// The additional vehicle pairs lift together once both have boost, so
				// the driver input leading into the comparison is the same.
				bool bCanLift = true;
				if (Frame >= 108 && Vehicles[0].LiftFrame == INDEX_NONE)
				{
					for (const auto& Vehicle : Vehicles)
					{
						const auto Engine = Vehicle.Bridge->ReadResult().EngineState;
						const float Pressure = Engine.TurboPressure;
						bCanLift &= Pressure > Vehicle.LiftTriggerBar && Engine.EngineRPM > Vehicle.Engine->GetTurboConfig().AntiLagMinRPM && Engine.bSpark && Engine.bFuelInjection;
					}
				}
				for (auto& Vehicle : Vehicles) Sample(Vehicle, bCanLift);
			}
			// The game-thread gear timer ticks once per engine frame. Let the
			// latent command yield between batches while Chaos advances at 60 Hz.
			Owner.World->GetTimerManager().Tick(BatchSize * DeltaTime);
			if (bHoldRedline)
			{
				if (Frame < 15 * RedlineRate &&
					(Vehicles[0].SteadyFrames < 2 * RedlineRate || Vehicles[1].SteadyFrames < 2 * RedlineRate)) return false;
				for (const auto& Car : Vehicles)
				{
					Test->TestEqual(TEXT("In-gear full throttle supplies two seconds of redline telemetry"), Car.SteadyFrames, 2 * RedlineRate);
					Test->TestTrue(TEXT("Spark both cuts and returns during the measurement"),
						Car.FiringFrames > 0 && Car.FiringFrames < Car.SteadyFrames);
					if (Car.Engine->GetTurboConfig().BoostStartRPM > 0.f)
					{
						// With an onset threshold only the part of shaft drive above onset produces pressure.
						Test->TestTrue(TEXT("Repeated cuts retain positive boost and surplus shaft drive"),
							Car.SteadyManifold > 0.f && FMath::Square(Car.SteadySpool) > Car.FiringFrames * Car.SteadyFrames);
						continue;
					}
					Test->TestTrue(TEXT("High-RPM drive sustains more boost than entry pressure scaled by firing duty alone"),
						Car.SteadyManifold > Car.EntryManifold * Car.FiringFrames);
				}
				const auto& SlowResponse = Vehicles[1];
				if (SlowResponse.Engine->GetTurboConfig().BoostStartRPM > 0.f)
				{
					Test->TestTrue(TEXT("Slow exhaust response retains more pressure through cuts than the standard response"),
						SlowResponse.SteadyManifold > Vehicles[0].SteadyManifold);
					return true;
				}
				Test->TestTrue(TEXT("The ten-second exhaust response retains most entry boost through repeated cuts"),
					SlowResponse.SteadyManifold > 0.85f * SlowResponse.EntryManifold * SlowResponse.SteadyFrames);
				return true;
			}
			const bool bFinished = Vehicles[0].RecoveryFrame != INDEX_NONE && Vehicles[1].RecoveryFrame != INDEX_NONE
				&& Frame >= FMath::Max(Vehicles[0].RecoveryFrame, Vehicles[1].RecoveryFrame) + 60;
			if (Frame < 660 && !bFinished) return false;

			for (int32 Index = 0; Index < Vehicles.Num(); ++Index)
			{
				const auto& Car = Vehicles[Index];
				const auto Result = Car.Bridge->ReadResult();
				const TCHAR* Model = Index == 0 ? TEXT("ALS off") : TEXT("ALS on");
				const float Distance = FVector::Dist2D(Car.StartLocation, Car.Chassis->GetComponentLocation()) / 100.f;
				Test->AddInfo(FString::Printf(TEXT("%s TCR: %.1f m travel, %.1f m/s peak, %d grounded frames; "
					"lift %.3f -> %.3f bar, %.2f -> %.2f spool, %.3f bar manifold; reapply %.3f bar after 100 ms; "
					"shift %.3f -> %.3f bar over %d cut frames; "
					"clutch %.1f Nm peak / %.1f Nm rated; wheel torque %.0f Nm, tire force %.0f N, height %.0f cm; "
					"end %.0f RPM, gear %d, brake %.2f, handbrake %.2f"),
					Model, Distance, Car.PeakSpeed, Car.GroundedFrames, Car.BeforeLiftPressure, Car.AfterLiftPressure,
					Car.BeforeLiftSpool, Car.AfterLiftSpool, Car.AfterLiftManifold, Car.ReapplyPressure,
					Car.BeforeShiftPressure, Car.CutPressure, Car.SparkCutFrames, Car.PeakClutchTorque,
					Car.RatedClutchTorque, Car.PeakWheelTorque, Car.PeakDrivenTireForce, Car.Chassis->GetComponentLocation().Z,
					Result.EngineState.EngineRPM, Car.Gearbox->GetCurrentGear(),
					Result.InputValues.Final.Brake, Result.InputValues.Final.Handbrake));
				Test->TestTrue(FString::Printf(TEXT("%s drives under wheel load"), Model),
					Distance > 5.f && Car.GroundedFrames > 60 && Car.PeakSpeed > RollingStartMps + 0.5f
					&& Car.PeakClutchTorque > 50.f && Car.PeakDrivenTireForce > 100.f);
				Test->TestTrue(FString::Printf(TEXT("%s builds boost and enters vacuum on lift"), Model),
					Car.ReapplyFrame != INDEX_NONE && Car.AfterLiftManifold < 0.f);
				Test->TestTrue(FString::Printf(TEXT("%s completes the sequential shift and restores spark"), Model),
					Car.SparkCutFrames > 0 && Car.RecoveryFrame != INDEX_NONE);
				const float ExpectedCapacity = Car.Engine->GetMaxEngineTorque() * Car.Drive->GetClutch()->GetConfig().Capacity;
				Test->TestTrue(FString::Printf(TEXT("%s clutch uses the engine's reported torque rating"), Model),
					FMath::IsNearlyEqual(Car.RatedClutchTorque, ExpectedCapacity, 0.1f));
			}
			{
				const auto& Off = Vehicles[0];
				const auto& On = Vehicles[1];
				Test->TestTrue(TEXT("ALS activates on lift only in the enabled TCR"), On.bSawAntiLagOnLift && !Off.bSawAntiLagOnLift);
				Test->TestTrue(TEXT("ALS retains more shaft speed without holding manifold boost on lift"),
					On.AfterLiftSpool > Off.AfterLiftSpool + 0.05f && On.AfterLiftManifold < 0.f);
				Test->TestTrue(TEXT("Lifting early cannot spool the shaft past the speed built under load"),
					On.PeakLiftSpool <= On.BeforeLiftSpool + 0.02f);
				Test->TestTrue(TEXT("ALS builds more pressure during the first 100 ms after reapplying throttle"),
					On.ReapplyPressure > Off.ReapplyPressure + 0.05f);
				Test->TestTrue(TEXT("ALS retains shaft drive during the shift spark cut only in the enabled TCR"),
					On.bSawAntiLagOnCut && !Off.bSawAntiLagOnCut);
			}
			return true;
		}
	};
}

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FAdvanceTurboRoadRun, TSharedPtr<FTurboRoadRun>, Run);
bool FAdvanceTurboRoadRun::Update() { return Run->Advance(); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboRoadTest, "KinetiForge.Engine.Turbo.TCRRoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboRedlineRoadTest, "KinetiForge.Engine.RedlineRoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVehicleTurboZeroOnsetRoadTest, "KinetiForge.Engine.ZeroOnsetRedlineRoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static bool StartTurboRoadRun(FAutomationTestBase& Test, bool bHoldRedline, bool bZeroOnset = false)
{
	using namespace VehicleDriveContactIntegration;
	const auto Run = MakeShared<FTurboRoadRun>();
	Run->Test = &Test;
	Run->bHoldRedline = bHoldRedline;
	Run->Vehicles.SetNum(2);
	UWorld* World = CreateWorld(Test, Run->Owner, true);
	if (!World) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->GetPhysicsScene()->GetSolver()->SetThreadingMode_External(Chaos::EThreadingModeTemp::TaskGraph);
	UClass* CarClass = LoadClass<AActor>(nullptr, TEXT("/KinetiForge/Template/Vehicles/FWD/Sedan/BP_TCR.BP_TCR_C"));
	if (!Test.TestNotNull(TEXT("Vehicle Blueprint loads"), CarClass)) return false;
#if WITH_EDITOR
	FAssetCompilingManager::Get().FinishAllCompilation();
#endif
	UBoxComponent* Road = AddBox(*World, TEXT("TurboTestRoad"),
		FVector(0.f, 0.f, -20.f), FVector(50000.f, 8000.f, 20.f), false);
	if (!Test.TestNotNull(TEXT("Flat test road exists"), Road)) return false;
	for (int32 Index = 0; Index < Run->Vehicles.Num(); ++Index)
	{
		auto& Car = Run->Vehicles[Index];
		Car.StartLocation = FVector(0.f, Index == 0 ? -500.f : 500.f, 100.f);
		Car.Actor = World->SpawnActor<AActor>(CarClass, Car.StartLocation, FRotator::ZeroRotator);
		if (!Test.TestNotNull(TEXT("Vehicle spawns on the test road"), Car.Actor)) return false;
		Car.Drive = Car.Actor->FindComponentByClass<UVehicleDriveAssemblyComponent>();
		if (!Test.TestNotNull(TEXT("Vehicle drive assembly exists"), Car.Drive)) return false;
		Car.Drive->AutoGearboxConfig.bAutomaticGearbox = false;
		Car.Drive->InputAssistConfig.bAutomaticClutch = false;
		Car.Drive->InputAssistConfig.bAutoHold = false;
		Car.Actor->DispatchBeginPlay();
		Car.Drive->TickComponent(1.f / 60.f, LEVELTICK_All, nullptr);
		Car.Drive->TickComponent(1.f / 60.f, LEVELTICK_All, nullptr);
		Car.Engine = Car.Drive->GetEngine();
		Car.Gearbox = Car.Drive->GetGearbox();
		Car.Chassis = Car.Drive->GetChassis();
		Car.WheelCoordinator = Car.Drive->GetWheelCoordinator();
		Car.Bridge = FVehicleDriveContactIntegrationProbe::PowerUnit(*Car.Drive);
		if (!Test.TestTrue(TEXT("Vehicle binds its engine and gearbox to the runtime"), Car.Engine && Car.Gearbox && Car.Bridge)) return false;
		if (!Test.TestTrue(TEXT("Chassis simulates rigid-body physics"), Car.Chassis && Car.Chassis->IsSimulatingPhysics())) return false;
		if (!Test.TestNotNull(TEXT("Vehicle has a wheel coordinator for static sprung mass"), Car.WheelCoordinator)) return false;
		Car.StartLocation = Car.Chassis->GetComponentLocation();
		for (const UVehicleWheelComponent* Wheel : Car.Drive->GetWheels())
		{
			const auto Bridge = Wheel->GetWheelBridge();
			if (!Test.TestTrue(TEXT("Wheel binds to Chaos runtime"), Bridge.IsValid())) return false;
			Car.WheelBridges.Add(Bridge);
		}
		FVehicleEngineTurboConfig Turbo = Car.Engine->GetTurboConfig();
		if (!Test.TestTrue(TEXT("The TCR template loads with configured boost"),
			Turbo.MaxBoostPressure > 0.f)) return false;
		if (bHoldRedline)
		{
			Car.Drive->SubstepDeltaTime = 1.f / FTurboRoadRun::RedlineRate;
			Turbo.bEnableAntiLag = false;
			if (bZeroOnset) Turbo.BoostStartRPM = 0.f;
			if (Index == 1) Turbo.ExhaustDriveResponseTime = 10.f;
			Car.Engine->SetTurboConfig(Turbo);
		}
		else
		{
			Turbo.AntiLagArmingThrottle = 0.45f;
			Car.Engine->SetTurboConfig(Turbo);
			const bool bEnableAntiLag = Index == 1;
			if (Turbo.bEnableAntiLag != bEnableAntiLag)
			{
				UFunction* ToggleAntiLag = Car.Actor->FindFunction(TEXT("ToggleAntiLag"));
				if (!Test.TestTrue(TEXT("The template exposes a parameterless anti-lag toggle"),
					ToggleAntiLag && ToggleAntiLag->ParmsSize == 0)) return false;
#if WITH_EDITOR
				FEditorScriptExecutionGuard ScriptGuard;
#endif
				Car.Actor->ProcessEvent(ToggleAntiLag, nullptr);
			}
			const FVehicleEngineTurboConfig& UpdatedTurbo = Car.Engine->GetTurboConfig();
			if (!Test.TestEqual(TEXT("The Blueprint toggle updates the engine's anti-lag switch"),
				UpdatedTurbo.bEnableAntiLag, bEnableAntiLag)) return false;
			Test.TestEqual(TEXT("The toggle preserves boost target"), UpdatedTurbo.MaxBoostPressure, Turbo.MaxBoostPressure);
			Test.TestEqual(TEXT("The toggle preserves a custom arming position"),
				UpdatedTurbo.AntiLagArmingThrottle, Turbo.AntiLagArmingThrottle);
		}
		FVehicleGearboxConfig Gearbox = Car.Gearbox->GetConfig();
		Gearbox.bSequentialGearbox = true;
		Gearbox.ShiftDelay = 0.2f;
		Car.Gearbox->SetConfig(Gearbox);
		Car.Gearbox->ShiftToTargetGear(1, true);
		Car.Drive->InputClutch(1.f, true);
		Car.Drive->InputThrottle(0.f, true);
		Car.Drive->InputBrake(0.f, true);
		Car.Drive->InputHandbrake(0.f, true);
		Car.Engine->StartVehicleEngine();
	}
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FAdvanceTurboRoadRun>(Run));
	return true;
}

bool FVehicleTurboRoadTest::RunTest(const FString& Parameters) { return StartTurboRoadRun(*this, false); }
bool FVehicleTurboZeroOnsetRoadTest::RunTest(const FString& Parameters) { return StartTurboRoadRun(*this, true, true); }
bool FVehicleTurboRedlineRoadTest::RunTest(const FString& Parameters) { return StartTurboRoadRun(*this, true); }

#endif // WITH_DEV_AUTOMATION_TESTS
