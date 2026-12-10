// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckDriveManager.h"
#include "PlayCheckModule.h"
#include "PlayCheckPlayers.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#if WITH_EDITOR
#include "StaticMeshCompiler.h"
#endif
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

// Routes against a game the test plays itself: a transient Game world registered as a world context, with a floor and obstacles built
// from the engine cube, a local player with Enhanced Input whose move and look actions are mapped and bound, and a Character the
// controller possesses. Nothing ticks the world, so each test tick is the game's: the player input processes what the drive injected,
// the move is read as (right, forward) relative to the control yaw and the look turns the control yaw, as the third-person template's
// bindings do, and the Character's own CharacterMovement moves it, with its own step-up, floors, walls and braking. A drive manager of
// the test's own advances after each tick.
namespace PlayCheckRouteTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	class FScopedTestGameWorld
	{
	public:
		explicit FScopedTestGameWorld(const int32 PIEInstance)
		{
			check(GEngine);
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
			check(World);
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
			WorldContext.SetCurrentWorld(World);
			WorldContext.PIEInstance = PIEInstance;
			World->InitializeActorsForPlay(FURL());
			World->BeginPlay();
			// With no game mode to start play, the world would never count as having begun it, and CharacterMovement in the editor holds a
			// character that has not begun play on the ground rather than let it fall.
			World->GetWorldSettings()->NotifyBeginPlay();
		}

		~FScopedTestGameWorld()
		{
			World->EndPlay(EEndPlayReason::Quit);
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}

		UWorld& Get() const { return *World; }

	private:
		UWorld* World = nullptr;
	};

	// The engine cube (100 units a side, centred on its origin) scaled into a box of Size, centred on Center. Movable, since a static
	// component's mesh cannot be set once play has begun.
	AStaticMeshActor* SpawnBox(UWorld& World, const TCHAR* const Name, const FVector& Center, const FVector& Size)
	{
		UStaticMesh* const CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		check(CubeMesh);
#if WITH_EDITOR
		FStaticMeshCompilingManager::Get().FinishCompilation({ CubeMesh });
#endif
		FActorSpawnParameters Parameters;
		Parameters.Name = FName(Name);
		AStaticMeshActor* const Box = World.SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(FRotator::ZeroRotator, Center, Size / 100.0), Parameters);
		check(Box);
		Box->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
		verify(Box->GetStaticMeshComponent()->SetStaticMesh(CubeMesh));
		return Box;
	}

	// A floor 60 m square whose top is at Z = 0.
	void SpawnFloor(UWorld& World)
	{
		SpawnBox(World, TEXT("Floor"), FVector(0.0, 0.0, -50.0), FVector(6000.0, 6000.0, 100.0));
	}

	// A local player with Enhanced Input, its move (Gamepad_Left2D) and look (Mouse2D) actions mapped and bound, and a controller that
	// possesses a Character standing at Feet. The game instance, local player, actions and context are held for the test.
	class FScopedRoutePlayer
	{
	public:
		FScopedRoutePlayer(UWorld& World, const FVector& Feet, const double Yaw = 0.0)
		{
			FWorldContext* const WorldContext = GEngine->GetWorldContextFromWorld(&World);
			check(WorldContext);
			GameInstance.Reset(NewObject<UGameInstance>(GEngine));
			WorldContext->OwningGameInstance = GameInstance.Get();
			LocalPlayer.Reset(NewObject<ULocalPlayer>(GEngine));
			Controller = World.SpawnActor<APlayerController>(APlayerController::StaticClass(), FTransform::Identity);
			check(Controller);
			Controller->PlayerInput = NewObject<UEnhancedPlayerInput>(Controller);
			Controller->InputComponent = NewObject<UEnhancedInputComponent>(Controller);
			Controller->Player = LocalPlayer.Get();
			LocalPlayer->PlayerController = Controller;
			{
				// A project's CommonUI local player subsystem logs an error for a local player with no game viewport, as these have; its own
				// switch turns that off while the subsystems start.
				IConsoleVariable* const ViewportCheck = IConsoleManager::Get().FindConsoleVariable(TEXT("CommonUI.Debug.CheckGameViewportClientValid"));
				const bool bViewportChecked = ViewportCheck != nullptr && ViewportCheck->GetBool();
				if (bViewportChecked)
				{
					ViewportCheck->Set(false, ECVF_SetByCode);
				}
				LocalPlayer->PlayerAdded(nullptr, IPlatformInputDeviceMapper::Get().GetPrimaryPlatformUser());
				if (bViewportChecked)
				{
					ViewportCheck->Set(true, ECVF_SetByCode);
				}
			}
			Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer.Get());
			check(Subsystem);

			MoveAction.Reset(NewObject<UInputAction>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UInputAction::StaticClass(), TEXT("IA_RouteTestMove"))));
			MoveAction->ValueType = EInputActionValueType::Axis2D;
			LookAction.Reset(NewObject<UInputAction>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UInputAction::StaticClass(), TEXT("IA_RouteTestLook"))));
			LookAction->ValueType = EInputActionValueType::Axis2D;
			SprintAction.Reset(NewObject<UInputAction>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UInputAction::StaticClass(), TEXT("IA_RouteTestSprint"))));
			SprintAction->ValueType = EInputActionValueType::Boolean;
			Context.Reset(NewObject<UInputMappingContext>(GetTransientPackage()));
			Context->MapKey(MoveAction.Get(), EKeys::Gamepad_Left2D);
			Context->MapKey(LookAction.Get(), EKeys::Mouse2D);
			Context->MapKey(SprintAction.Get(), EKeys::Gamepad_LeftThumbstick);
			FModifyContextOptions Options;
			Options.bForceImmediately = true;
			Subsystem->AddMappingContext(Context.Get(), 0, Options);
			UEnhancedInputComponent* const InputComponent = CastChecked<UEnhancedInputComponent>(Controller->InputComponent);
			InputComponent->BindActionValue(MoveAction.Get());
			InputComponent->BindActionValue(LookAction.Get());
			InputComponent->BindActionValue(SprintAction.Get());

			Character = World.SpawnActor<ACharacter>(ACharacter::StaticClass(), FTransform(FRotator(0.0, Yaw, 0.0), Feet + FVector(0.0, 0.0, HalfHeight() + 2.0)));
			check(Character);
			Controller->Possess(Character);
		}

		~FScopedRoutePlayer()
		{
			FModifyContextOptions Options;
			Options.bForceImmediately = true;
			Subsystem->RemoveMappingContext(Context.Get(), Options);
			LocalPlayer->PlayerRemoved();
		}

		static double HalfHeight() { return GetDefault<ACharacter>()->GetCapsuleComponent()->GetScaledCapsuleHalfHeight(); }

		FVector Feet() const { return Character->GetActorLocation() - FVector(0.0, 0.0, Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()); }

		APlayerController* Controller = nullptr;
		ACharacter* Character = nullptr;
		UEnhancedInputLocalPlayerSubsystem* Subsystem = nullptr;
		TStrongObjectPtr<UInputAction> MoveAction;
		TStrongObjectPtr<UInputAction> LookAction;
		TStrongObjectPtr<UInputAction> SprintAction;

	private:
		TStrongObjectPtr<UGameInstance> GameInstance;
		TStrongObjectPtr<ULocalPlayer> LocalPlayer;
		TStrongObjectPtr<UInputMappingContext> Context;
	};

	// The game a route plays against, one world tick at a time.
	struct FSimulatedGame
	{
		double DeltaSeconds = 1.0 / 60.0;

		// Degrees of control yaw per unit of look x.
		double YawPerUnit = 1.0;

		// How much of its move the game applies: 0 ignores it, as a game holding the character in place does.
		double MoveScale = 1.0;

		// A game that reads its move as (forward, right).
		bool bSwapMoveAxes = false;

		// Unreal units per second the game carries the character by on top of its walk, as a conveyor would.
		FVector Drift = FVector::ZeroVector;

		// The world does not advance: no world time, no input read, nothing moves.
		bool bPaused = false;

		// A look read from the MouseX key, the legacy way, rather than from the look action.
		bool bLegacyMouseLook = false;

		// The walk speed while the sprint action is held, as a game's sprint ability sets it; 0 has no sprint.
		double SprintSpeed = 0.0;
		double WalkSpeed = 600.0;

		void Tick(UWorld& World, FScopedRoutePlayer& Player) const
		{
			if (bPaused)
			{
				return;
			}
			World.TimeSeconds += DeltaSeconds;
			World.UnpausedTimeSeconds += DeltaSeconds;
			World.RealTimeSeconds += DeltaSeconds;
			World.DeltaTimeSeconds = static_cast<float>(DeltaSeconds);
			World.DeltaRealTimeSeconds = static_cast<float>(DeltaSeconds);
			UEnhancedPlayerInput* const PlayerInput = CastChecked<UEnhancedPlayerInput>(Player.Controller->PlayerInput);
			PlayerInput->ProcessInputStack(TArray<UInputComponent*>(), static_cast<float>(DeltaSeconds), false);
			const FVector2D Move = PlayerInput->GetActionValue(Player.MoveAction.Get()).Get<FVector2D>();
			const FVector2D Look = bLegacyMouseLook ? FVector2D(PlayerInput->GetRawKeyValue(EKeys::MouseX), 0.0) : PlayerInput->GetActionValue(Player.LookAction.Get()).Get<FVector2D>();
			if (SprintSpeed > 0.0)
			{
				Player.Character->GetCharacterMovement()->MaxWalkSpeed = static_cast<float>(PlayerInput->GetActionValue(Player.SprintAction.Get()).Get<bool>() ? SprintSpeed : WalkSpeed);
			}
			// The move binding reads the control yaw before this tick's look turns it.
			const FRotator Control = Player.Controller->GetControlRotation();
			const FRotationMatrix YawMatrix(FRotator(0.0, Control.Yaw, 0.0));
			const FVector2D Read = bSwapMoveAxes ? FVector2D(Move.Y, Move.X) : Move;
			Player.Character->AddMovementInput(YawMatrix.GetUnitAxis(EAxis::Y), static_cast<float>(Read.X * MoveScale));
			Player.Character->AddMovementInput(YawMatrix.GetUnitAxis(EAxis::X), static_cast<float>(Read.Y * MoveScale));
			const FRotator Turned(Control.Pitch, Control.Yaw + Look.X * YawPerUnit, 0.0);
			Player.Controller->SetControlRotation(Turned);
			Player.Character->FaceRotation(Turned, static_cast<float>(DeltaSeconds));
			UCharacterMovementComponent* const Movement = Player.Character->GetCharacterMovement();
			Movement->TickComponent(static_cast<float>(DeltaSeconds), LEVELTICK_All, &Movement->PrimaryComponentTick);
			if (!Drift.IsZero())
			{
				Player.Character->AddActorWorldOffset(Drift * DeltaSeconds, true);
			}
		}
	};

	// The tests add a play world to the engine's context list, which a live PIE session or a capture in flight would then see as a player of
	// its own; refuse rather than disturb either.
	bool RefuseToStart(FAutomationTestBase& Test)
	{
		const FPlayCheckBurstManager& ModuleManager = FPlayCheckModule::Get();
		if (!ModuleManager.IsIdle())
		{
			Test.AddError(FString::Printf(TEXT("a capture is in flight (token=%llu) -- run this with no capture running"), ModuleManager.GetActiveRunToken()));
			return true;
		}
		if (!UE::PlayCheck::ListLivePlayers().IsEmpty())
		{
			Test.AddError(FString::Printf(TEXT("a play session is live (%s) -- run this with no PIE session open"), *UE::PlayCheck::DescribeLivePlayers()));
			return true;
		}
		return false;
	}

	struct FWatchedDrive
	{
		bool bFinished = false;
		FPlayCheckDriveResult Result;
		FString Error;
	};

	FWatchedDrive WatchNow(FPlayCheckDriveManager& Manager, const int32 DriveId)
	{
		const TSharedRef<FWatchedDrive> Watched = MakeShared<FWatchedDrive>();
		Manager.WatchDrive(DriveId, [Watched](const FPlayCheckDriveResult& Finished, const FString& Error)
		{
			Watched->Result = Finished;
			Watched->Error = Error;
			Watched->bFinished = true;
		});
		return *Watched;
	}

	// One engine frame: the game's world tick, then the manager, as its core ticker runs after the world tick.
	void TickFrame(FPlayCheckDriveManager& Manager, UWorld& World, FScopedRoutePlayer& Player, const FSimulatedGame& Game)
	{
		Game.Tick(World, Player);
		++GFrameCounter;
		Manager.Tick();
	}

	// Lets the character settle on the floor before a route starts.
	void Settle(UWorld& World, FScopedRoutePlayer& Player, const FSimulatedGame& Game, const int32 Ticks = 20)
	{
		for (int32 TickNumber = 0; TickNumber < Ticks; ++TickNumber)
		{
			Game.Tick(World, Player);
			++GFrameCounter;
		}
	}

	FPlayCheckRoutePoint MakePoint(const double X, const double Y, const double Z = 0.0, const double Radius = 0.0)
	{
		FPlayCheckRoutePoint Point;
		Point.Location = FVector(X, Y, Z);
		Point.Radius = Radius;
		return Point;
	}

	FPlayCheckDriveManager::FRouteRequest MakeRequest(const FScopedRoutePlayer& Player, const TArray<FPlayCheckRoutePoint>& Points,
		const FPlayCheckRouteOptions& Options = FPlayCheckRouteOptions())
	{
		FPlayCheckDriveManager::FRouteRequest Request;
		Request.MoveAction = Player.MoveAction.Get();
		Request.MoveAskedName = TEXT("move");
		Request.LookAction = Player.LookAction.Get();
		Request.LookAskedName = TEXT("look");
		Request.Points = Points;
		Request.Options = Options;
		return Request;
	}

	int32 StartRoute(FPlayCheckDriveManager& Manager, UWorld& World, const FScopedRoutePlayer& Player, const FPlayCheckDriveManager::FRouteRequest& Request, FString& OutError)
	{
		TArray<FPlayCheckDriveManager::FPreparedDrive> Batch;
		if (!Manager.PrepareRoute(World, *Player.Controller, Request, TEXT("test route"), Batch.AddDefaulted_GetRef(), OutError))
		{
			return 0;
		}
		const TArray<int32> DriveIds = Manager.BeginBatch(MoveTemp(Batch), OutError);
		return DriveIds.IsEmpty() ? 0 : DriveIds[0];
	}

	// The farthest the feet strayed, horizontally, from the polyline from Start through Points.
	double DistanceFromPath(const FVector& Feet, const FVector& Start, const TArray<FPlayCheckRoutePoint>& Points)
	{
		double Nearest = TNumericLimits<double>::Max();
		FVector From = Start;
		for (const FPlayCheckRoutePoint& Point : Points)
		{
			const FVector Closest = FMath::ClosestPointOnSegment(FVector(Feet.X, Feet.Y, 0.0), FVector(From.X, From.Y, 0.0), FVector(Point.Location->X, Point.Location->Y, 0.0));
			Nearest = FMath::Min(Nearest, FVector::Dist2D(Feet, Closest));
			From = *Point.Location;
		}
		return Nearest;
	}

	struct FRouteRun
	{
		FWatchedDrive Watched;
		int32 Ticks = 0;
		double MaxStray = 0.0;
	};

	// Ticks the game and the manager until the drive ends or MaxTicks have run. BeforeTick runs before each tick with its number.
	FRouteRun RunRoute(FPlayCheckDriveManager& Manager, UWorld& World, FScopedRoutePlayer& Player, FSimulatedGame& Game, const int32 DriveId, const int32 MaxTicks,
		const TArray<FPlayCheckRoutePoint>& Points, const TFunction<void(int32)>& BeforeTick = nullptr)
	{
		FRouteRun Run;
		const FVector Start = Player.Feet();
		for (; Run.Ticks < MaxTicks && !Run.Watched.bFinished; ++Run.Ticks)
		{
			if (BeforeTick)
			{
				BeforeTick(Run.Ticks);
			}
			TickFrame(Manager, World, Player, Game);
			Run.MaxStray = FMath::Max(Run.MaxStray, DistanceFromPath(Player.Feet(), Start, Points));
			Run.Watched = WatchNow(Manager, DriveId);
		}
		return Run;
	}

	FPlayCheckRouteStatus RouteStatus(FAutomationTestBase& Test, const FPlayCheckDriveManager& Manager, const int32 DriveId)
	{
		FPlayCheckRouteStatus Status;
		FString Error;
		const bool bFound = Manager.GetRouteStatus(DriveId, Status, Error);
		Test.TestTrue(FString::Printf(TEXT("drive %d has a route status (error: %s)"), DriveId, *Error), bFound);
		return Status;
	}

	int32 CountEvents(const FPlayCheckRouteStatus& Status, const EPlayCheckRouteEventKind Kind)
	{
		return static_cast<int32>(Status.Events.FilterByPredicate([Kind](const FPlayCheckRouteEvent& Event) { return Event.Kind == Kind; }).Num());
	}
}

// A straight route and one with two right-angle corners: each arrives, reaching every point in order, close to its path all the way, the
// view turned toward the last leg, and the control rotation written only by the game's own look.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteWalksStraightAndCornersTest, "PlayCheck.Route.WalksStraightAndCorners", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteWalksStraightAndCornersTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;
	TestEqual(TEXT("the character stands on the floor"), Player.Character->GetCharacterMovement()->MovementMode.GetValue(), MOVE_Walking);

	const TArray<FPlayCheckRoutePoint> Straight = { MakePoint(1500.0, 0.0) };
	FString Error;
	const int32 StraightDrive = StartRoute(Manager, World, Player, MakeRequest(Player, Straight), Error);
	if (!TestTrue(FString::Printf(TEXT("the straight route starts (error: %s)"), *Error), StraightDrive > 0))
	{
		return false;
	}
	const FRouteRun StraightRun = RunRoute(Manager, World, Player, Game, StraightDrive, 600, Straight);
	TestTrue(FString::Printf(TEXT("it arrives (error: %s)"), *StraightRun.Watched.Error), StraightRun.Watched.bFinished && StraightRun.Watched.Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("in about the time 15 m takes at 600 cm/s (%d frames)"), StraightRun.Watched.Result.Frames),
		StraightRun.Watched.Result.Frames > 140 && StraightRun.Watched.Result.Frames < 190);
	TestTrue(FString::Printf(TEXT("straight along its path (%.1f cm off at most)"), StraightRun.MaxStray), StraightRun.MaxStray < 5.0);
	const FPlayCheckRouteStatus StraightStatus = RouteStatus(*this, Manager, StraightDrive);
	TestEqual(TEXT("its status says it arrived"), StraightStatus.State, EPlayCheckRouteState::Arrived);
	TestEqual(TEXT("having reached its one point"), StraightStatus.PointsReached, 1);
	TestEqual(TEXT("with an arrival event"), CountEvents(StraightStatus, EPlayCheckRouteEventKind::Arrived), 1);
	TestTrue(FString::Printf(TEXT("the result names the move and look it steered (%s)"), *FString::Join(StraightRun.Watched.Result.Inputs, TEXT(", "))),
		StraightRun.Watched.Result.Inputs.Num() == 2 && StraightRun.Watched.Result.Inputs[0].StartsWith(TEXT("IA_RouteTestMove")));
	Settle(World, Player, Game, 30);

	// From (1500, 0): north, then west, then south.
	const TArray<FPlayCheckRoutePoint> Corners = { MakePoint(1500.0, 900.0), MakePoint(600.0, 900.0), MakePoint(600.0, 200.0) };
	const FVector CornerStart = Player.Feet();
	const int32 CornerDrive = StartRoute(Manager, World, Player, MakeRequest(Player, Corners), Error);
	if (!TestTrue(FString::Printf(TEXT("the corner route starts (error: %s)"), *Error), CornerDrive > 0))
	{
		return false;
	}
	const FRouteRun CornerRun = RunRoute(Manager, World, Player, Game, CornerDrive, 900, Corners);
	TestTrue(FString::Printf(TEXT("it arrives round two corners (error: %s)"), *CornerRun.Watched.Error), CornerRun.Watched.bFinished && CornerRun.Watched.Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("cutting each corner only a little (%.1f cm off its path at most)"), CornerRun.MaxStray), CornerRun.MaxStray < 90.0);
	const FPlayCheckRouteStatus CornerStatus = RouteStatus(*this, Manager, CornerDrive);
	TestEqual(TEXT("every point reached"), CornerStatus.PointsReached, 3);
	TestEqual(TEXT("three point events"), CountEvents(CornerStatus, EPlayCheckRouteEventKind::PointReached), 3);
	for (int32 EventIndex = 0, PointIndex = 0; EventIndex < CornerStatus.Events.Num(); ++EventIndex)
	{
		if (CornerStatus.Events[EventIndex].Kind == EPlayCheckRouteEventKind::PointReached)
		{
			TestEqual(FString::Printf(TEXT("points reached in order (event %d)"), EventIndex), CornerStatus.Events[EventIndex].PointIndex, PointIndex++);
		}
	}
	const double FinalYaw = FRotator::NormalizeAxis(Player.Controller->GetControlRotation().Yaw);
	TestTrue(FString::Printf(TEXT("the view faces the last leg, south (yaw %.1f)"), FinalYaw), FMath::Abs(FRotator::NormalizeAxis(FinalYaw + 90.0)) < 15.0);
	TestTrue(FString::Printf(TEXT("its notes give the look response measured (%s)"), *FString::Join(CornerRun.Watched.Result.Notes, TEXT("; "))),
		CornerRun.Watched.Result.Notes.ContainsByPredicate([](const FString& Note) { return Note.Contains(TEXT("look response measured: yaw 1 degrees per unit")); }));
	UE_LOGF(LogPlayCheck, Display, "route test: straight %d frames, %.1f cm stray; corners %d frames from %ls, %.1f cm stray, yaw %.1f", StraightRun.Watched.Result.Frames,
		StraightRun.MaxStray, CornerRun.Watched.Result.Frames, *CornerStart.ToCompactString(), CornerRun.MaxStray, FinalYaw);
	Manager.Shutdown();
	return true;
}

// The move eases off as the last point comes within the distance the character slides to a stop, so it comes to rest inside a tight radius;
// and a character that slides into the last point's radius with more speed than it can lose there does not arrive until it will stop in it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteArrivesWithBrakingTest, "PlayCheck.Route.ArrivesWithBraking", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteArrivesWithBrakingTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	FPlayCheckRouteOptions Options;
	Options.FinalRadius = 20.0;
	Options.Look = EPlayCheckRouteLook::Keep;
	const TArray<FPlayCheckRoutePoint> Points = { MakePoint(1000.0, 300.0) };
	FString Error;
	const int32 DriveId = StartRoute(Manager, World, Player, MakeRequest(Player, Points, Options), Error);
	if (!TestTrue(FString::Printf(TEXT("the route starts (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	const FRouteRun Run = RunRoute(Manager, World, Player, Game, DriveId, 600, Points);
	TestTrue(FString::Printf(TEXT("it arrives (error: %s)"), *Run.Watched.Error), Run.Watched.bFinished && Run.Watched.Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("its result holds only the move, with Keep (%s)"), *FString::Join(Run.Watched.Result.Inputs, TEXT(", "))), Run.Watched.Result.Inputs.Num() == 1);
	Settle(World, Player, Game, 60);
	const double Rest = FVector::Dist2D(Player.Feet(), *Points[0].Location);
	TestTrue(FString::Printf(TEXT("it comes to rest within the 20 cm radius (%.1f cm away)"), Rest), Rest <= 20.0);
	TestTrue(FString::Printf(TEXT("and has stopped (%.1f cm/s)"), Player.Character->GetVelocity().Size2D()), Player.Character->GetVelocity().Size2D() < 1.0);
	TestTrue(TEXT("Keep never turned the view"), Player.Controller->GetControlRotation().IsNearlyZero(0.01));

	// Braking weakly, it would slide more than a metre from 400 cm/s: sent toward a point 40 cm ahead with a 60 cm radius, it is inside the
	// radius at once, but would slide out of it, so it brakes, slides out, and is steered back.
	UCharacterMovementComponent* const CharacterMovement = Player.Character->GetCharacterMovement();
	CharacterMovement->GroundFriction = 1.0f;
	CharacterMovement->BrakingDecelerationWalking = 200.0f;
	const FVector SlideStart = Player.Feet();
	FPlayCheckRouteOptions Sliding;
	Sliding.FinalRadius = 60.0;
	Sliding.Look = EPlayCheckRouteLook::Keep;
	const TArray<FPlayCheckRoutePoint> Ahead = { MakePoint(SlideStart.X + 40.0, SlideStart.Y) };
	const int32 SlideDrive = StartRoute(Manager, World, Player, MakeRequest(Player, Ahead, Sliding), Error);
	if (!TestTrue(FString::Printf(TEXT("the route for the sliding character starts (error: %s)"), *Error), SlideDrive > 0))
	{
		return false;
	}
	CharacterMovement->Velocity = FVector(400.0, 0.0, 0.0);
	double Farthest = 0.0;
	const FRouteRun Slide = RunRoute(Manager, World, Player, Game, SlideDrive, 900, Ahead, [&Player, &Ahead, &Farthest](const int32 TickNumber)
	{
		Farthest = FMath::Max(Farthest, FVector::Dist2D(Player.Feet(), *Ahead[0].Location));
	});
	TestTrue(FString::Printf(TEXT("it arrives (error: %s)"), *Slide.Watched.Error), Slide.Watched.bFinished && Slide.Watched.Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("not on the first tick, inside the radius at speed (%d frames)"), Slide.Watched.Result.Frames), Slide.Watched.Result.Frames > 10);
	TestTrue(FString::Printf(TEXT("having slid out of the radius (%.0f cm away at the farthest)"), Farthest), Farthest > Sliding.FinalRadius);
	Settle(World, Player, Game, 240);
	const double SlideRest = FVector::Dist2D(Player.Feet(), *Ahead[0].Location);
	TestTrue(FString::Printf(TEXT("and comes to rest within the 60 cm radius (%.1f cm away)"), SlideRest), SlideRest <= 60.0);
	Manager.Shutdown();
	return true;
}

// At 15 ticks a second the walk covers 40 cm a tick, so small radii are passed between ticks rather than entered; each is still reached,
// in order, and it arrives.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteOvershootAtLowTickRateTest, "PlayCheck.Route.OvershootAtLowTickRate", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteOvershootAtLowTickRateTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Game.DeltaSeconds = 1.0 / 15.0;
	Settle(World, Player, Game, 10);
	FPlayCheckDriveManager Manager;

	const TArray<FPlayCheckRoutePoint> Points = { MakePoint(400.0, 0.0, 0.0, 8.0), MakePoint(800.0, 150.0, 0.0, 8.0), MakePoint(1200.0, 0.0, 0.0, 8.0),
		MakePoint(1600.0, 150.0, 0.0, 30.0) };
	FString Error;
	const int32 DriveId = StartRoute(Manager, World, Player, MakeRequest(Player, Points), Error);
	if (!TestTrue(FString::Printf(TEXT("the route starts (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	const FRouteRun Run = RunRoute(Manager, World, Player, Game, DriveId, 300, Points);
	TestTrue(FString::Printf(TEXT("it arrives at 15 ticks a second (error: %s)"), *Run.Watched.Error), Run.Watched.bFinished && Run.Watched.Error.IsEmpty());
	const FPlayCheckRouteStatus Status = RouteStatus(*this, Manager, DriveId);
	TestEqual(TEXT("every point reached"), Status.PointsReached, 4);
	TestTrue(FString::Printf(TEXT("close to its path (%.1f cm off at most)"), Run.MaxStray), Run.MaxStray < 120.0);
	Manager.Shutdown();
	return true;
}

// At 8 ticks a second the walk covers 75 cm a tick: a point with a 10 cm radius at the edge of a walkway, before the drop to the floor, is
// still reached between two ticks, and the walk goes on without turning back for it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRoutePassesAnEdgeAtLowTickRateTest, "PlayCheck.Route.PassesAnEdgeAtLowTickRate", PlayCheckRouteTest::Flags)

bool FPlayCheckRoutePassesAnEdgeAtLowTickRateTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	SpawnBox(World, TEXT("Walkway"), FVector(500.0, 0.0, 100.0), FVector(1400.0, 300.0, 200.0));
	FScopedRoutePlayer Player(World, FVector(0.0, 0.0, 200.0));
	FSimulatedGame Game;
	Game.DeltaSeconds = 1.0 / 8.0;
	Settle(World, Player, Game, 10);
	FPlayCheckDriveManager Manager;

	// The walkway ends at x 1200.
	const TArray<FPlayCheckRoutePoint> Points = { MakePoint(1150.0, 0.0, 200.0, 10.0), MakePoint(1700.0, 0.0, 0.0) };
	FString Error;
	const int32 DriveId = StartRoute(Manager, World, Player, MakeRequest(Player, Points), Error);
	if (!TestTrue(FString::Printf(TEXT("the route starts (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	double FarthestBack = 0.0;
	bool bPassedTheEdgePoint = false;
	const FRouteRun Run = RunRoute(Manager, World, Player, Game, DriveId, 200, Points, [&Player, &FarthestBack, &bPassedTheEdgePoint](const int32 TickNumber)
	{
		const double X = Player.Feet().X;
		bPassedTheEdgePoint |= X > 1160.0;
		if (bPassedTheEdgePoint)
		{
			FarthestBack = FMath::Max(FarthestBack, 1160.0 - X);
		}
	});
	TestTrue(FString::Printf(TEXT("it arrives on the floor at 8 ticks a second (error: %s)"), *Run.Watched.Error), Run.Watched.bFinished && Run.Watched.Error.IsEmpty());
	const FPlayCheckRouteStatus Status = RouteStatus(*this, Manager, DriveId);
	TestEqual(TEXT("both points reached"), Status.PointsReached, 2);
	TestTrue(FString::Printf(TEXT("never walking back for the edge point once past it (%.0f cm back at most)"), FarthestBack), FarthestBack < 1.0);
	TestTrue(FString::Printf(TEXT("in about the time the walk takes (%d frames)"), Run.Watched.Result.Frames), Run.Watched.Result.Frames < 45);
	Manager.Shutdown();
	return true;
}

// A 32 cm step is walked up by CharacterMovement's own step-up, with its points at the step's height; a 64 cm one stalls the walk, the
// report naming it and the height of its top against the height the character steps up.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteStepsTest, "PlayCheck.Route.Steps", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteStepsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	AddExpectedMessagePlain(TEXT("failed: test route failed: stalled (blocked)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	SpawnBox(World, TEXT("LowStep"), FVector(800.0, 0.0, 16.0), FVector(400.0, 800.0, 32.0));
	const AStaticMeshActor* const TallStep = SpawnBox(World, TEXT("TallStep"), FVector(1200.0, 2000.0, 32.0), FVector(1200.0, 800.0, 64.0));
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	const TArray<FPlayCheckRoutePoint> UpTheStep = { MakePoint(800.0, 0.0, 32.0), MakePoint(1300.0, 0.0, 0.0) };
	FString Error;
	const int32 StepDrive = StartRoute(Manager, World, Player, MakeRequest(Player, UpTheStep), Error);
	if (!TestTrue(FString::Printf(TEXT("the route over the 32 cm step starts (error: %s)"), *Error), StepDrive > 0))
	{
		return false;
	}
	const FRouteRun StepRun = RunRoute(Manager, World, Player, Game, StepDrive, 600, UpTheStep);
	TestTrue(FString::Printf(TEXT("it walks up and over the 32 cm step (error: %s)"), *StepRun.Watched.Error), StepRun.Watched.bFinished && StepRun.Watched.Error.IsEmpty());
	TestEqual(TEXT("both points reached"), RouteStatus(*this, Manager, StepDrive).PointsReached, 2);
	Settle(World, Player, Game, 30);

	// From (1300, 0) north across the 64 cm step at x 600..1800, y 1600..2400.
	const TArray<FPlayCheckRoutePoint> OverTheTallStep = { MakePoint(1300.0, 2900.0) };
	const int32 TallDrive = StartRoute(Manager, World, Player, MakeRequest(Player, OverTheTallStep), Error);
	if (!TestTrue(FString::Printf(TEXT("the route over the 64 cm step starts (error: %s)"), *Error), TallDrive > 0))
	{
		return false;
	}
	const FRouteRun TallRun = RunRoute(Manager, World, Player, Game, TallDrive, 600, OverTheTallStep);
	TestTrue(FString::Printf(TEXT("the 64 cm step stalls it (error: %s)"), *TallRun.Watched.Error), TallRun.Watched.bFinished && TallRun.Watched.Error.Contains(TEXT("stalled (blocked)")));
	const FPlayCheckRouteStatus Status = RouteStatus(*this, Manager, TallDrive);
	TestEqual(TEXT("its status says it stalled"), Status.State, EPlayCheckRouteState::Stalled);
	TestEqual(TEXT("blocked"), Status.StallReport.Reason, FString(TEXT("blocked")));
	TestEqual(TEXT("by the tall step"), Status.StallReport.BlockingActor, TallStep->GetName());
	TestTrue(FString::Printf(TEXT("its top 64 cm above the floor (%.1f)"), Status.StallReport.BlockingTopHeight), FMath::IsNearlyEqual(Status.StallReport.BlockingTopHeight, 64.0, 1.5));
	TestTrue(FString::Printf(TEXT("the error gives its top against the step height (%s)"), *TallRun.Watched.Error),
		TallRun.Watched.Error.Contains(TEXT("its top 64 cm above the floor: higher than the 45 cm the pawn steps up -- the walk cannot pass it")));
	TestFalse(FString::Printf(TEXT("and says nothing of a jump (%s)"), *TallRun.Watched.Error), TallRun.Watched.Error.Contains(TEXT("jump")));
	TestTrue(FString::Printf(TEXT("stopped at the step's face (%.0f)"), Status.StallReport.Position.Y), Status.StallReport.Position.Y > 1450.0 && Status.StallReport.Position.Y < 1600.0);
	TestTrue(TEXT("the report gives the floor it stands on"), !Status.StallReport.FloorActor.IsEmpty() && Status.StallReport.bFloorWalkable);
	Manager.Shutdown();
	return true;
}

// A wall too high to step up stalls the walk as soon as it is pinned against it, the report naming the wall and its height.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteStallsAtAWallTest, "PlayCheck.Route.StallsAtAWall", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteStallsAtAWallTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	AddExpectedMessagePlain(TEXT("failed: test route failed: stalled (blocked)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	const AStaticMeshActor* const Wall = SpawnBox(World, TEXT("Wall"), FVector(600.0, 0.0, 150.0), FVector(40.0, 1200.0, 300.0));
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	const TArray<FPlayCheckRoutePoint> Points = { MakePoint(1200.0, 0.0) };
	FString Error;
	const int32 DriveId = StartRoute(Manager, World, Player, MakeRequest(Player, Points), Error);
	if (!TestTrue(FString::Printf(TEXT("the route starts (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	const FRouteRun Run = RunRoute(Manager, World, Player, Game, DriveId, 600, Points);
	TestTrue(FString::Printf(TEXT("the wall stalls it (error: %s)"), *Run.Watched.Error), Run.Watched.bFinished && Run.Watched.Error.Contains(TEXT("stalled (blocked)")));
	TestTrue(FString::Printf(TEXT("soon after it reaches the wall, not after the whole stall window (%d frames)"), Run.Watched.Result.Frames), Run.Watched.Result.Frames < 120);
	const FPlayCheckRouteStatus Status = RouteStatus(*this, Manager, DriveId);
	TestEqual(TEXT("by the wall"), Status.StallReport.BlockingActor, Wall->GetName());
	TestTrue(FString::Printf(TEXT("300 cm tall (%.1f)"), Status.StallReport.BlockingTopHeight), FMath::IsNearlyEqual(Status.StallReport.BlockingTopHeight, 300.0, 1.5));
	TestTrue(FString::Printf(TEXT("the error says so (%s)"), *Run.Watched.Error), Run.Watched.Error.Contains(TEXT("its top 300 cm above the floor: higher than the 45 cm the pawn steps up -- the walk cannot pass it")));
	TestTrue(FString::Printf(TEXT("its face toward the walk (%s)"), *Status.StallReport.BlockingNormal.ToCompactString()), Status.StallReport.BlockingNormal.X < -0.9);
	TestEqual(TEXT("walking to points[0]"), Status.StallReport.TargetIndex, 0);
	TestEqual(TEXT("its stall event"), CountEvents(Status, EPlayCheckRouteEventKind::Stalled), 1);
	Manager.Shutdown();
	return true;
}

// A game that moves the character at a tenth of its walk stalls it for no progress once StallSeconds have passed; one that carries it
// sideways faster than it walks stalls it off its route; and a character that drops from where its route runs, 4 m up, below its path
// with no point that low, stalls as it falls, its point in the air noted as the route started.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteNoProgressAndOffRouteTest, "PlayCheck.Route.NoProgressAndOffRoute", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteNoProgressAndOffRouteTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	AddExpectedMessagePlain(TEXT("failed: test route failed: stalled (no_progress)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("failed: test route failed: stalled (off_route)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	AddExpectedMessagePlain(TEXT("points[0] is 400 cm above the ground under it"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	Game.MoveScale = 0.1;
	const TArray<FPlayCheckRoutePoint> Slow = { MakePoint(1500.0, 0.0) };
	FString Error;
	const int32 SlowDrive = StartRoute(Manager, World, Player, MakeRequest(Player, Slow), Error);
	if (!TestTrue(FString::Printf(TEXT("the sluggish route starts (error: %s)"), *Error), SlowDrive > 0))
	{
		return false;
	}
	const FRouteRun SlowRun = RunRoute(Manager, World, Player, Game, SlowDrive, 600, Slow);
	TestTrue(FString::Printf(TEXT("it stalls for no progress (error: %s)"), *SlowRun.Watched.Error), SlowRun.Watched.bFinished && SlowRun.Watched.Error.Contains(TEXT("stalled (no_progress)")));
	TestTrue(FString::Printf(TEXT("once its 2 s window has passed (%d frames)"), SlowRun.Watched.Result.Frames), SlowRun.Watched.Result.Frames >= 120 && SlowRun.Watched.Result.Frames < 140);
	TestEqual(TEXT("its report says no_progress"), RouteStatus(*this, Manager, SlowDrive).StallReport.Reason, FString(TEXT("no_progress")));
	Game.MoveScale = 1.0;
	Settle(World, Player, Game, 30);

	Game.Drift = FVector(0.0, 900.0, 0.0);
	const FVector DriftStart = Player.Feet();
	const TArray<FPlayCheckRoutePoint> Drifting = { MakePoint(DriftStart.X + 2000.0, DriftStart.Y) };
	const int32 DriftDrive = StartRoute(Manager, World, Player, MakeRequest(Player, Drifting), Error);
	if (!TestTrue(FString::Printf(TEXT("the drifting route starts (error: %s)"), *Error), DriftDrive > 0))
	{
		return false;
	}
	const FRouteRun DriftRun = RunRoute(Manager, World, Player, Game, DriftDrive, 600, Drifting);
	TestTrue(FString::Printf(TEXT("it stalls off its route (error: %s)"), *DriftRun.Watched.Error), DriftRun.Watched.bFinished && DriftRun.Watched.Error.Contains(TEXT("stalled (off_route)")));
	const FPlayCheckRouteStall DriftReport = RouteStatus(*this, Manager, DriftDrive).StallReport;
	TestEqual(TEXT("its report says off_route"), DriftReport.Reason, FString(TEXT("off_route")));
	TestTrue(TEXT("more than 3 m beside its leg"), DriftReport.Text.Contains(TEXT("beside its leg")));
	Game.Drift = FVector::ZeroVector;

	// Lifted 4 m into the air, on a route that runs on at that height.
	Player.Character->SetActorLocation(FVector(0.0, -2000.0, 400.0 + FScopedRoutePlayer::HalfHeight()), false, nullptr, ETeleportType::TeleportPhysics);
	const TArray<FPlayCheckRoutePoint> InTheAir = { MakePoint(1500.0, -2000.0, 400.0) };
	const int32 FallDrive = StartRoute(Manager, World, Player, MakeRequest(Player, InTheAir), Error);
	if (!TestTrue(FString::Printf(TEXT("the route in the air starts (error: %s)"), *Error), FallDrive > 0))
	{
		return false;
	}
	const FRouteRun FallRun = RunRoute(Manager, World, Player, Game, FallDrive, 600, InTheAir);
	const FPlayCheckRouteStall FallReport = RouteStatus(*this, Manager, FallDrive).StallReport;
	TestTrue(TEXT("dropping below its path, it stalls"), FallRun.Watched.bFinished && !FallRun.Watched.Error.IsEmpty());
	TestEqual(TEXT("off its route"), FallReport.Reason, FString(TEXT("off_route")));
	TestTrue(TEXT("below its leg"), FallReport.Text.Contains(TEXT("below its leg")));
	TestEqual(TEXT("while Falling"), FallReport.MovementMode, FString(TEXT("Falling")));
	TestTrue(FString::Printf(TEXT("as soon as it is the step height below (feet at %.0f)"), FallReport.Position.Z), FallReport.Position.Z > 300.0 && FallReport.Position.Z < 352.0);
	Manager.Shutdown();
	return true;
}

// A route that walks off the end of a raised walkway down to a point on the floor below falls there without stalling, and arrives.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteDropsToALowerPointTest, "PlayCheck.Route.DropsToALowerPoint", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteDropsToALowerPointTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	SpawnBox(World, TEXT("Walkway"), FVector(500.0, 0.0, 100.0), FVector(1400.0, 300.0, 200.0));
	FScopedRoutePlayer Player(World, FVector(0.0, 0.0, 200.0));
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;
	TestTrue(FString::Printf(TEXT("the character stands on the walkway (feet at %.0f)"), Player.Feet().Z), Player.Feet().Z > 195.0);

	// The walkway ends at x 1200.
	const TArray<FPlayCheckRoutePoint> Points = { MakePoint(1000.0, 0.0, 200.0), MakePoint(1800.0, 0.0, 0.0) };
	FString Error;
	const int32 DriveId = StartRoute(Manager, World, Player, MakeRequest(Player, Points), Error);
	if (!TestTrue(FString::Printf(TEXT("the route starts (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	bool bFell = false;
	const FRouteRun Run = RunRoute(Manager, World, Player, Game, DriveId, 600, Points, [&Player, &bFell](const int32 TickNumber)
	{
		bFell |= Player.Character->GetCharacterMovement()->IsFalling();
	});
	TestTrue(FString::Printf(TEXT("it drops off the end and arrives on the floor (error: %s)"), *Run.Watched.Error), Run.Watched.bFinished && Run.Watched.Error.IsEmpty());
	TestTrue(TEXT("having fallen on the way"), bFell);
	TestEqual(TEXT("both points reached"), RouteStatus(*this, Manager, DriveId).PointsReached, 2);
	TestTrue(FString::Printf(TEXT("standing on the floor (feet at %.0f)"), Player.Feet().Z), Player.Feet().Z < 5.0);
	Manager.Shutdown();
	return true;
}

// A character moved by something other than the walk stalls the route at once; it never puts the character back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteTeleportStallsTest, "PlayCheck.Route.TeleportStalls", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteTeleportStallsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	AddExpectedMessagePlain(TEXT("failed: test route failed: stalled (teleported)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	const TArray<FPlayCheckRoutePoint> Points = { MakePoint(1500.0, 0.0) };
	FString Error;
	const int32 DriveId = StartRoute(Manager, World, Player, MakeRequest(Player, Points), Error);
	if (!TestTrue(FString::Printf(TEXT("the route starts (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	FVector Teleported = FVector::ZeroVector;
	const FRouteRun Run = RunRoute(Manager, World, Player, Game, DriveId, 600, Points, [&Player, &Teleported](const int32 TickNumber)
	{
		if (TickNumber == 40)
		{
			Player.Character->SetActorLocation(Player.Character->GetActorLocation() + FVector(0.0, 1000.0, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
			Teleported = Player.Feet();
		}
	});
	TestTrue(FString::Printf(TEXT("it stalls as teleported (error: %s)"), *Run.Watched.Error), Run.Watched.bFinished && Run.Watched.Error.Contains(TEXT("stalled (teleported)")));
	TestTrue(FString::Printf(TEXT("on the tick after the move (%d ticks)"), Run.Ticks), Run.Ticks == 41);
	TestTrue(TEXT("and leaves the character where it was put"), FVector::Dist2D(Player.Feet(), Teleported) < 20.0);
	Manager.Shutdown();
	return true;
}

// Frames a paused world does not advance carry no progress and no stall: a pause far longer than StallSeconds, mid-route, changes nothing
// but the frames the drive spans.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteSurvivesAPauseTest, "PlayCheck.Route.SurvivesAPause", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteSurvivesAPauseTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	const TArray<FPlayCheckRoutePoint> Points = { MakePoint(600.0, 0.0), MakePoint(600.0, 600.0) };
	FString Error;
	const int32 DriveId = StartRoute(Manager, World, Player, MakeRequest(Player, Points), Error);
	if (!TestTrue(FString::Printf(TEXT("the route starts (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	const FRouteRun Run = RunRoute(Manager, World, Player, Game, DriveId, 900, Points, [&Game](const int32 TickNumber)
	{
		Game.bPaused = TickNumber >= 40 && TickNumber < 340;
	});
	TestTrue(FString::Printf(TEXT("it arrives after the pause (error: %s)"), *Run.Watched.Error), Run.Watched.bFinished && Run.Watched.Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("its frames span the 300 paused ones (%d)"), Run.Watched.Result.Frames), Run.Watched.Result.Frames > 300);
	TestTrue(FString::Printf(TEXT("its world seconds do not (%.2f)"), Run.Watched.Result.WorldSeconds), Run.Watched.Result.WorldSeconds < 4.0);
	TestEqual(TEXT("both points reached"), RouteStatus(*this, Manager, DriveId).PointsReached, 2);
	Manager.Shutdown();
	return true;
}

// UpdateRoute replaces the points left on a running route, which goes on as the same drive to the new points, walked from the first: one
// the character stands at is reached on the next tick, and one behind it is walked back to. A finished route, a drive that is not a route
// and bad points are refused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteUpdateRouteTest, "PlayCheck.Route.UpdateRoute", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteUpdateRouteTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	const TArray<FPlayCheckRoutePoint> First = { MakePoint(2000.0, 0.0) };
	const TArray<FPlayCheckRoutePoint> Replanned = { MakePoint(800.0, 700.0), MakePoint(0.0, 1000.0) };
	FString Error;
	const int32 DriveId = StartRoute(Manager, World, Player, MakeRequest(Player, First), Error);
	if (!TestTrue(FString::Printf(TEXT("the route starts (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	bool bUpdated = false;
	const FRouteRun Run = RunRoute(Manager, World, Player, Game, DriveId, 900, Replanned, [this, &Manager, &Replanned, &bUpdated, DriveId](const int32 TickNumber)
	{
		if (TickNumber == 40)
		{
			FString UpdateError;
			bUpdated = Manager.UpdateRoute(DriveId, Replanned, UpdateError);
			TestTrue(FString::Printf(TEXT("the update is taken (error: %s)"), *UpdateError), bUpdated);
		}
	});
	TestTrue(FString::Printf(TEXT("the same drive arrives at the new last point (error: %s)"), *Run.Watched.Error), bUpdated && Run.Watched.bFinished && Run.Watched.Error.IsEmpty());
	const FPlayCheckRouteStatus Status = RouteStatus(*this, Manager, DriveId);
	TestEqual(TEXT("its status holds the new points"), Status.Points.Num(), 2);
	TestEqual(TEXT("both new points reached"), Status.PointsReached, 2);
	TestEqual(TEXT("one update event"), CountEvents(Status, EPlayCheckRouteEventKind::Updated), 1);
	TestTrue(FString::Printf(TEXT("ending at the new point (%s)"), *Player.Feet().ToCompactString()), FVector::Dist2D(Player.Feet(), *Replanned.Last().Location) < 80.0);

	TestFalse(TEXT("a finished route is refused"), Manager.UpdateRoute(DriveId, Replanned, Error));
	TestTrue(FString::Printf(TEXT("saying it has ended (%s)"), *Error), Error.Contains(TEXT("has already ended")));
	Settle(World, Player, Game, 30);

	const TArray<FPlayCheckRoutePoint> Straight = { MakePoint(1500.0, 1000.0) };
	const int32 SecondDrive = StartRoute(Manager, World, Player, MakeRequest(Player, Straight), Error);
	if (!TestTrue(FString::Printf(TEXT("the second route starts (error: %s)"), *Error), SecondDrive > 0))
	{
		return false;
	}
	for (int32 TickNumber = 0; TickNumber < 60; ++TickNumber)
	{
		TickFrame(Manager, World, Player, Game);
	}
	TestFalse(TEXT("an empty route is refused"), Manager.UpdateRoute(SecondDrive, TArray<FPlayCheckRoutePoint>(), Error));
	TestTrue(FString::Printf(TEXT("naming what it needs (%s)"), *Error), Error.Contains(TEXT("at least one point")));
	const FVector Standing = Player.Feet();
	const TArray<FPlayCheckRoutePoint> FromHere = { MakePoint(Standing.X, Standing.Y), MakePoint(3000.0, 1000.0) };
	const bool bTakenHere = Manager.UpdateRoute(SecondDrive, FromHere, Error);
	TestTrue(FString::Printf(TEXT("a route starting where it stands is taken (error: %s)"), *Error), bTakenHere);
	const FPlayCheckRouteStatus Taken = RouteStatus(*this, Manager, SecondDrive);
	TestEqual(TEXT("it walks from the first point"), Taken.CurrentPoint, 0);
	TestEqual(TEXT("as its update event says"), Taken.Events.Last().PointIndex, 0);
	TickFrame(Manager, World, Player, Game);
	const FPlayCheckRouteStatus Reached = RouteStatus(*this, Manager, SecondDrive);
	TestEqual(TEXT("the point it stands at is reached on the next tick"), Reached.CurrentPoint, 1);
	const TArray<FPlayCheckRoutePoint> Behind = { MakePoint(-500.0, 1000.0), MakePoint(3000.0, 1000.0) };
	const bool bTakenBehind = Manager.UpdateRoute(SecondDrive, Behind, Error);
	TestTrue(FString::Printf(TEXT("a route starting behind it is taken (error: %s)"), *Error), bTakenBehind);
	for (int32 TickNumber = 0; TickNumber < 30; ++TickNumber)
	{
		TickFrame(Manager, World, Player, Game);
	}
	const FPlayCheckRouteStatus Back = RouteStatus(*this, Manager, SecondDrive);
	TestEqual(TEXT("it still walks to the point behind it"), Back.CurrentPoint, 0);
	TestTrue(FString::Printf(TEXT("heading back for it (%.0f cm/s along x)"), Player.Character->GetVelocity().X), Player.Character->GetVelocity().X < -100.0);
	TestFalse(TEXT("an unknown drive is refused"), Manager.UpdateRoute(SecondDrive + 100, Behind, Error));
	TestTrue(FString::Printf(TEXT("as such (%s)"), *Error), Error.Contains(TEXT("no running drive")));
	Manager.Cancel({ SecondDrive });
	Manager.Shutdown();
	return true;
}

// ReleaseInputs cancels a route mid-walk: its input is released, it is no failure, and its status says it was cancelled.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteReleaseMidRouteTest, "PlayCheck.Route.ReleaseMidRoute", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteReleaseMidRouteTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	const TArray<FPlayCheckRoutePoint> Points = { MakePoint(2000.0, 0.0) };
	FString Error;
	const int32 DriveId = StartRoute(Manager, World, Player, MakeRequest(Player, Points), Error);
	if (!TestTrue(FString::Printf(TEXT("the route starts (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	for (int32 TickNumber = 0; TickNumber < 40; ++TickNumber)
	{
		TickFrame(Manager, World, Player, Game);
	}
	FPlayCheckRouteStatus Walking = RouteStatus(*this, Manager, DriveId);
	TestEqual(TEXT("it walks"), Walking.State, EPlayCheckRouteState::Walking);
	TestTrue(FString::Printf(TEXT("at speed (%.0f cm/s)"), Walking.Speed), Walking.Speed > 400.0);
	FPlayCheckPlayer TestPlayer;
	UE::PlayCheck::FindPlayerForWorld(World, TestPlayer);
	TestEqual(TEXT("ReleaseInputs for the player cancels it"), Manager.Release({ TestPlayer.Number }), 1);
	const FWatchedDrive Cancelled = WatchNow(Manager, DriveId);
	TestTrue(FString::Printf(TEXT("its watchers hear it was cancelled (error: %s)"), *Cancelled.Error), Cancelled.bFinished && Cancelled.Error.Contains(TEXT("was cancelled")));
	TestEqual(TEXT("its status says cancelled"), RouteStatus(*this, Manager, DriveId).State, EPlayCheckRouteState::Cancelled);
	Settle(World, Player, Game, 60);
	TestTrue(FString::Printf(TEXT("the character stops once its move is released (%.1f cm/s)"), Player.Character->GetVelocity().Size2D()),
		Player.Character->GetVelocity().Size2D() < 1.0);
	TestTrue(TEXT("nothing is left running"), Manager.GetActiveDrives().IsEmpty());
	Manager.Shutdown();
	return true;
}

// Two players' routes begun in one batch start on the same frame, each in its own world, and each arrives at its own point.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteTwoPlayersOnOneFrameTest, "PlayCheck.Route.TwoPlayersOnOneFrame", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteTwoPlayersOnOneFrameTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld FirstWorld(7);
	const FScopedTestGameWorld SecondWorld(8);
	SpawnFloor(FirstWorld.Get());
	SpawnFloor(SecondWorld.Get());
	FScopedRoutePlayer First(FirstWorld.Get(), FVector::ZeroVector);
	FScopedRoutePlayer Second(SecondWorld.Get(), FVector(0.0, 500.0, 0.0), 90.0);
	FSimulatedGame Game;
	Settle(FirstWorld.Get(), First, Game);
	Settle(SecondWorld.Get(), Second, Game);
	FPlayCheckDriveManager Manager;

	const TArray<FPlayCheckRoutePoint> FirstPoints = { MakePoint(1000.0, 0.0) };
	const TArray<FPlayCheckRoutePoint> SecondPoints = { MakePoint(0.0, 1500.0), MakePoint(-600.0, 1500.0) };
	TArray<FPlayCheckDriveManager::FPreparedDrive> Batch;
	FString Error;
	const bool bPrepared = Manager.PrepareRoute(FirstWorld.Get(), *First.Controller, MakeRequest(First, FirstPoints), TEXT("first route"), Batch.AddDefaulted_GetRef(), Error)
		&& Manager.PrepareRoute(SecondWorld.Get(), *Second.Controller, MakeRequest(Second, SecondPoints), TEXT("second route"), Batch.AddDefaulted_GetRef(), Error);
	if (!TestTrue(FString::Printf(TEXT("both routes prepare (error: %s)"), *Error), bPrepared))
	{
		return false;
	}
	const TArray<int32> DriveIds = Manager.BeginBatch(MoveTemp(Batch), Error);
	if (!TestEqual(FString::Printf(TEXT("both begin (error: %s)"), *Error), DriveIds.Num(), 2))
	{
		return false;
	}
	FWatchedDrive FirstWatched;
	FWatchedDrive SecondWatched;
	for (int32 TickNumber = 0; TickNumber < 900 && !(FirstWatched.bFinished && SecondWatched.bFinished); ++TickNumber)
	{
		Game.Tick(FirstWorld.Get(), First);
		Game.Tick(SecondWorld.Get(), Second);
		++GFrameCounter;
		Manager.Tick();
		FirstWatched = WatchNow(Manager, DriveIds[0]);
		SecondWatched = WatchNow(Manager, DriveIds[1]);
	}
	TestTrue(FString::Printf(TEXT("the first player arrives (error: %s)"), *FirstWatched.Error), FirstWatched.bFinished && FirstWatched.Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("the second player arrives (error: %s)"), *SecondWatched.Error), SecondWatched.bFinished && SecondWatched.Error.IsEmpty());
	TestEqual(TEXT("both started on the same frame"), FirstWatched.Result.StartFrame, SecondWatched.Result.StartFrame);
	TestNotEqual(TEXT("each on its own player"), FirstWatched.Result.PlayerNumber, SecondWatched.Result.PlayerNumber);
	TestTrue(TEXT("each at its own last point"), FVector::Dist2D(First.Feet(), *FirstPoints.Last().Location) < 80.0
		&& FVector::Dist2D(Second.Feet(), *SecondPoints.Last().Location) < 80.0);
	Manager.Shutdown();
	return true;
}

// The game moves the character with something other than the move it was sent: ignoring it stalls the walk as move_ignored, and reading it
// as (forward, right) stalls it as move_mismatch, rather than steer by guesswork.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteMoveResponseTest, "PlayCheck.Route.MoveResponse", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteMoveResponseTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	AddExpectedMessagePlain(TEXT("failed: test route failed: stalled (move_ignored)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("failed: test route failed: stalled (move_mismatch)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	Game.MoveScale = 0.0;
	const TArray<FPlayCheckRoutePoint> Points = { MakePoint(1500.0, 0.0) };
	FString Error;
	const int32 IgnoredDrive = StartRoute(Manager, World, Player, MakeRequest(Player, Points), Error);
	if (!TestTrue(FString::Printf(TEXT("the route starts (error: %s)"), *Error), IgnoredDrive > 0))
	{
		return false;
	}
	const FRouteRun Ignored = RunRoute(Manager, World, Player, Game, IgnoredDrive, 120, Points);
	TestTrue(FString::Printf(TEXT("a move the game ignores stalls it (error: %s)"), *Ignored.Watched.Error), Ignored.Watched.bFinished && Ignored.Watched.Error.Contains(TEXT("stalled (move_ignored)")));
	TestTrue(FString::Printf(TEXT("within a few ticks (%d)"), Ignored.Watched.Result.Frames), Ignored.Watched.Result.Frames <= 12);
	Game.MoveScale = 1.0;
	Settle(World, Player, Game, 5);

	Game.bSwapMoveAxes = true;
	const int32 MismatchedDrive = StartRoute(Manager, World, Player, MakeRequest(Player, Points), Error);
	if (!TestTrue(FString::Printf(TEXT("the second route starts (error: %s)"), *Error), MismatchedDrive > 0))
	{
		return false;
	}
	const FRouteRun Mismatched = RunRoute(Manager, World, Player, Game, MismatchedDrive, 120, Points);
	TestTrue(FString::Printf(TEXT("a move read as (forward, right) stalls it (error: %s)"), *Mismatched.Watched.Error),
		Mismatched.Watched.bFinished && Mismatched.Watched.Error.Contains(TEXT("stalled (move_mismatch)")) && Mismatched.Watched.Error.Contains(TEXT("(right, forward)")));
	TestTrue(FString::Printf(TEXT("within a few ticks (%d)"), Mismatched.Watched.Result.Frames), Mismatched.Watched.Result.Frames <= 12);
	Manager.Shutdown();
	return true;
}

// A route is refused, starting nothing, for bad points or options, a pawn no movement model reads, no pawn, a move action that is not 2D, a
// look action Travel cannot turn with, a look target named twice, a path too long for the route cap, and a move another drive holds; a drive on a move a route steers is refused too, and a drive that is not a route has no route status and takes no route update.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteRefusalsTest, "PlayCheck.Route.Refusals", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteRefusalsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;
	const TArray<FPlayCheckRoutePoint> Points = { MakePoint(1000.0, 0.0) };

	const auto ExpectRefused = [this, &Manager, &World, &Player](const TCHAR* const What, const FPlayCheckDriveManager::FRouteRequest& Request, const TCHAR* const Expected)
	{
		FString Error;
		const int32 DriveId = StartRoute(Manager, World, Player, Request, Error);
		TestTrue(FString::Printf(TEXT("%s is refused, saying '%s' (got: %s)"), What, Expected, *Error), DriveId == 0 && Error.Contains(Expected));
	};

	ExpectRefused(TEXT("no points"), MakeRequest(Player, TArray<FPlayCheckRoutePoint>()), TEXT("at least one point"));
	FPlayCheckRoutePoint NotFinite = MakePoint(0.0, 0.0);
	NotFinite.Location->X = std::numeric_limits<double>::quiet_NaN();
	ExpectRefused(TEXT("a point that is not finite"), MakeRequest(Player, { NotFinite }), TEXT("points[0]: the location must be finite"));
	FPlayCheckRoutePoint NoLocation;
	NoLocation.Radius = 40.0;
	ExpectRefused(TEXT("a point with no location"), MakeRequest(Player, { MakePoint(500.0, 0.0), NoLocation }), TEXT("points[1] has no location"));
	ExpectRefused(TEXT("a negative radius"), MakeRequest(Player, { MakePoint(100.0, 0.0, 0.0, -1.0) }), TEXT("points[0]: the radius"));
	FPlayCheckRouteOptions LongTimeout;
	LongTimeout.TimeoutSeconds = 301.0;
	ExpectRefused(TEXT("a timeout over the route cap"), MakeRequest(Player, Points, LongTimeout), TEXT("TimeoutSeconds must not exceed 300"));
	FPlayCheckRouteOptions NoSpeed;
	NoSpeed.Speed = 0.0;
	ExpectRefused(TEXT("no speed"), MakeRequest(Player, Points, NoSpeed), TEXT("Speed must be more than 0"));
	FPlayCheckRouteOptions ShortStall;
	ShortStall.StallSeconds = 0.1;
	ExpectRefused(TEXT("a stall window too short"), MakeRequest(Player, Points, ShortStall), TEXT("StallSeconds must be"));
	ExpectRefused(TEXT("a path longer than 300 s of walking"), MakeRequest(Player, { MakePoint(200000.0, 0.0) }), TEXT("more than the 300 world s a route may take"));

	FPlayCheckDriveManager::FRouteRequest OneAxisMove = MakeRequest(Player, Points);
	TStrongObjectPtr<UInputAction> AxisAction(NewObject<UInputAction>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UInputAction::StaticClass(), TEXT("IA_RouteTestAxis"))));
	AxisAction->ValueType = EInputActionValueType::Axis1D;
	OneAxisMove.MoveAction = AxisAction.Get();
	ExpectRefused(TEXT("a move that is not 2D"), OneAxisMove, TEXT("sends its move as (right, forward)"));
	FPlayCheckDriveManager::FRouteRequest ButtonLook = MakeRequest(Player, Points);
	TStrongObjectPtr<UInputAction> ButtonAction(NewObject<UInputAction>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UInputAction::StaticClass(), TEXT("IA_RouteTestButton"))));
	ButtonAction->ValueType = EInputActionValueType::Boolean;
	ButtonLook.LookAction = ButtonAction.Get();
	ExpectRefused(TEXT("Travel through a button"), ButtonLook, TEXT("or pass Look Keep"));

	FString Error;
	FPlayCheckDriveManager::FInjectionRequest Hold;
	Hold.Action = Player.MoveAction.Get();
	Hold.Value = FVector(0.0, 1.0, 0.0);
	Hold.Frames = 100;
	Hold.AskedName = TEXT("move");
	const int32 HoldDrive = Manager.StartInjection(World, *Player.Controller, { Hold }, TEXT("hold move"), Error);
	if (TestTrue(FString::Printf(TEXT("a move hold starts (error: %s)"), *Error), HoldDrive > 0))
	{
		ExpectRefused(TEXT("a route on a move another drive holds"), MakeRequest(Player, Points), TEXT("a route its move and look, every tick"));
		Manager.Cancel({ HoldDrive });
	}
	TickFrame(Manager, World, Player, Game);
	TickFrame(Manager, World, Player, Game);
	const int32 RouteDrive = StartRoute(Manager, World, Player, MakeRequest(Player, Points), Error);
	if (TestTrue(FString::Printf(TEXT("a route starts once the hold has gone (error: %s)"), *Error), RouteDrive > 0))
	{
		const int32 OverRoute = Manager.StartInjection(World, *Player.Controller, { Hold }, TEXT("hold move"), Error);
		TestTrue(FString::Printf(TEXT("a hold on the move a route steers is refused (got: %s)"), *Error), OverRoute == 0 && Error.Contains(TEXT("a route its move and look, every tick")));
		Manager.Cancel({ RouteDrive });
	}
	TickFrame(Manager, World, Player, Game);
	TickFrame(Manager, World, Player, Game);
	const int32 PlainHold = Manager.StartInjection(World, *Player.Controller, { Hold }, TEXT("hold move"), Error);
	if (TestTrue(FString::Printf(TEXT("a plain hold starts (error: %s)"), *Error), PlainHold > 0))
	{
		FPlayCheckRouteStatus NotARoute;
		const bool bHasStatus = Manager.GetRouteStatus(PlainHold, NotARoute, Error);
		TestTrue(FString::Printf(TEXT("a drive that is not a route has no route status (%s)"), *Error), !bHasStatus && Error.Contains(TEXT("is not a route")));
		const bool bUpdated = Manager.UpdateRoute(PlainHold, Points, Error);
		TestTrue(FString::Printf(TEXT("nor takes a route update (%s)"), *Error), !bUpdated && Error.Contains(TEXT("is not a route")));
		Manager.Cancel({ PlainHold });
	}
	FPlayCheckRouteOptions TargetWithNothing;
	TargetWithNothing.Look = EPlayCheckRouteLook::Target;
	ExpectRefused(TEXT("Target with nothing to look at"), MakeRequest(Player, Points, TargetWithNothing), TEXT("give one"));
	FPlayCheckRouteOptions LocationWithoutTarget;
	LocationWithoutTarget.LookLocation = FVector(100.0, 0.0, 0.0);
	ExpectRefused(TEXT("a look location without Target"), MakeRequest(Player, Points, LocationWithoutTarget), TEXT("go with Look Target"));
	FPlayCheckRouteOptions TargetTwice;
	TargetTwice.Look = EPlayCheckRouteLook::Target;
	TargetTwice.LookTarget = TEXT("Floor");
	TargetTwice.LookLocation = FVector::ZeroVector;
	ExpectRefused(TEXT("both a look target and a look location"), MakeRequest(Player, Points, TargetTwice), TEXT("give one, not both"));
	TickFrame(Manager, World, Player, Game);
	TickFrame(Manager, World, Player, Game);

	APawn* const Pawn = World.SpawnActor<APawn>(APawn::StaticClass(), FTransform(FVector(0.0, 300.0, 100.0)));
	Player.Controller->Possess(Pawn);
	ExpectRefused(TEXT("a pawn no movement model reads"), MakeRequest(Player, Points), TEXT("a route has no movement model for it"));
	Player.Controller->UnPossess();
	ExpectRefused(TEXT("no pawn at all"), MakeRequest(Player, Points), TEXT("possesses no pawn to walk"));
	Player.Controller->Possess(Player.Character);
	Manager.Shutdown();
	return true;
}

// A route that runs out of its TimeoutSeconds before it arrives fails as timed out, its report saying how far it got; one whose pawn is
// destroyed mid-walk fails as the pawn lost.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteTimeoutAndPawnLostTest, "PlayCheck.Route.TimeoutAndPawnLost", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteTimeoutAndPawnLostTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	AddExpectedMessagePlain(TEXT("failed: test route failed: stalled (timeout)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("longer than its 1 s TimeoutSeconds"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("failed: test route failed: stalled (pawn_lost)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	FPlayCheckRouteOptions Short;
	Short.TimeoutSeconds = 1.0;
	const TArray<FPlayCheckRoutePoint> Far = { MakePoint(2500.0, 0.0) };
	FString Error;
	const int32 TimedDrive = StartRoute(Manager, World, Player, MakeRequest(Player, Far, Short), Error);
	if (!TestTrue(FString::Printf(TEXT("the short route starts (error: %s)"), *Error), TimedDrive > 0))
	{
		return false;
	}
	const FRouteRun Timed = RunRoute(Manager, World, Player, Game, TimedDrive, 300, Far);
	const FPlayCheckRouteStatus TimedStatus = RouteStatus(*this, Manager, TimedDrive);
	TestTrue(TEXT("it fails"), Timed.Watched.bFinished && !Timed.Watched.Error.IsEmpty());
	TestEqual(TEXT("as timed out"), TimedStatus.State, EPlayCheckRouteState::TimedOut);
	TestEqual(TEXT("its report says timeout"), TimedStatus.StallReport.Reason, FString(TEXT("timeout")));
	TestTrue(TEXT("saying its time ran out"), TimedStatus.StallReport.Text.Contains(TEXT("its 1 world s ran out")));
	TestTrue(FString::Printf(TEXT("after about a second of world time (%.2f)"), Timed.Watched.Result.WorldSeconds), FMath::IsNearlyEqual(Timed.Watched.Result.WorldSeconds, 1.0, 0.05));
	Settle(World, Player, Game, 30);

	const int32 LostDrive = StartRoute(Manager, World, Player, MakeRequest(Player, { MakePoint(0.0, 2000.0) }), Error);
	if (!TestTrue(FString::Printf(TEXT("the second route starts (error: %s)"), *Error), LostDrive > 0))
	{
		return false;
	}
	for (int32 TickNumber = 0; TickNumber < 20; ++TickNumber)
	{
		TickFrame(Manager, World, Player, Game);
	}
	Player.Character->Destroy();
	++GFrameCounter;
	Manager.Tick();
	const FWatchedDrive Lost = WatchNow(Manager, LostDrive);
	const FPlayCheckRouteStatus LostStatus = RouteStatus(*this, Manager, LostDrive);
	TestTrue(TEXT("a destroyed pawn fails the route at once"), Lost.bFinished && !Lost.Error.IsEmpty());
	TestEqual(TEXT("as failed"), LostStatus.State, EPlayCheckRouteState::Failed);
	TestEqual(TEXT("its report says pawn_lost"), LostStatus.StallReport.Reason, FString(TEXT("pawn_lost")));
	TestTrue(TEXT("because the pawn is gone"), LostStatus.StallReport.Text.Contains(TEXT("the pawn it walked is gone")));
	Manager.Shutdown();
	return true;
}

// Travel through a legacy look, the MouseX and MouseY keys, turns the view as it does through a look action; Target holds the view on a
// location while the walk goes past it, the world origin as well as any other.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteLooksTest, "PlayCheck.Route.Looks", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteLooksTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	Game.bLegacyMouseLook = true;
	const TArray<FPlayCheckRoutePoint> LeftTurn = { MakePoint(600.0, 0.0), MakePoint(600.0, 800.0) };
	FPlayCheckDriveManager::FRouteRequest LegacyLook = MakeRequest(Player, LeftTurn);
	LegacyLook.LookAction = nullptr;
	FString Error;
	const int32 LegacyDrive = StartRoute(Manager, World, Player, LegacyLook, Error);
	if (!TestTrue(FString::Printf(TEXT("the route through the mouse keys starts (error: %s)"), *Error), LegacyDrive > 0))
	{
		return false;
	}
	const FRouteRun Legacy = RunRoute(Manager, World, Player, Game, LegacyDrive, 600, LeftTurn);
	TestTrue(FString::Printf(TEXT("it arrives (error: %s)"), *Legacy.Watched.Error), Legacy.Watched.bFinished && Legacy.Watched.Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("steering the move and both mouse keys (%s)"), *FString::Join(Legacy.Watched.Result.Inputs, TEXT(", "))),
		Legacy.Watched.Result.Inputs.Num() == 3 && Legacy.Watched.Result.Inputs[1] == TEXT("MouseX") && Legacy.Watched.Result.Inputs[2] == TEXT("MouseY"));
	const double LegacyYaw = FRotator::NormalizeAxis(Player.Controller->GetControlRotation().Yaw);
	TestTrue(FString::Printf(TEXT("the view faces the last leg, +y (yaw %.1f)"), LegacyYaw), FMath::Abs(LegacyYaw - 90.0) < 15.0);
	Game.bLegacyMouseLook = false;
	Settle(World, Player, Game, 30);

	// From (600, 800) back to (600, -400), past a location 500 to its east.
	const FVector Watched(1100.0, 200.0, Player.Character->GetActorLocation().Z);
	const TArray<FPlayCheckRoutePoint> PastIt = { MakePoint(600.0, -400.0) };
	FPlayCheckRouteOptions Target;
	Target.Look = EPlayCheckRouteLook::Target;
	Target.LookLocation = Watched;
	const FPlayCheckDriveManager::FRouteRequest TargetRequest = MakeRequest(Player, PastIt, Target);
	const int32 TargetDrive = StartRoute(Manager, World, Player, TargetRequest, Error);
	if (!TestTrue(FString::Printf(TEXT("the route watching a location starts (error: %s)"), *Error), TargetDrive > 0))
	{
		return false;
	}
	double WorstOffTarget = 0.0;
	const FRouteRun Targeted = RunRoute(Manager, World, Player, Game, TargetDrive, 600, PastIt, [&Player, &Watched, &WorstOffTarget](const int32 TickNumber)
	{
		if (TickNumber > 40)
		{
			const FVector ToWatched = Watched - Player.Character->GetActorLocation();
			const double Off = FMath::Abs(FRotator::NormalizeAxis(ToWatched.Rotation().Yaw - Player.Controller->GetControlRotation().Yaw));
			WorstOffTarget = FMath::Max(WorstOffTarget, Off);
		}
	});
	TestTrue(FString::Printf(TEXT("it arrives (error: %s)"), *Targeted.Watched.Error), Targeted.Watched.bFinished && Targeted.Watched.Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("the view held on the location while it walked past (%.1f degrees off at most)"), WorstOffTarget), WorstOffTarget < 8.0);
	Settle(World, Player, Game, 30);

	// An actor held in view that goes mid-walk: the walk goes on with no look input, and says so.
	AStaticMeshActor* const Watchtower = SpawnBox(World, TEXT("Watchtower"), FVector(1500.0, -400.0, 100.0), FVector(100.0, 100.0, 200.0));
	FPlayCheckRouteOptions OnTheTower;
	OnTheTower.Look = EPlayCheckRouteLook::Target;
	OnTheTower.LookTarget = Watchtower->GetName();
	FPlayCheckDriveManager::FRouteRequest TowerRequest = MakeRequest(Player, { MakePoint(600.0, 600.0) }, OnTheTower);
	TowerRequest.LookActor = Watchtower;
	const int32 TowerDrive = StartRoute(Manager, World, Player, TowerRequest, Error);
	if (!TestTrue(FString::Printf(TEXT("the route watching an actor starts (error: %s)"), *Error), TowerDrive > 0))
	{
		return false;
	}
	const FRouteRun Towered = RunRoute(Manager, World, Player, Game, TowerDrive, 600, { MakePoint(600.0, 600.0) }, [Watchtower](const int32 TickNumber)
	{
		if (TickNumber == 30)
		{
			Watchtower->Destroy();
		}
	});
	TestTrue(FString::Printf(TEXT("it arrives with the actor gone (error: %s)"), *Towered.Watched.Error), Towered.Watched.bFinished && Towered.Watched.Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("its notes say the actor went (%s)"), *FString::Join(Towered.Watched.Result.Notes, TEXT("; "))),
		Towered.Watched.Result.Notes.ContainsByPredicate([](const FString& Note) { return Note.Contains(TEXT("the actor it held the view on, went")); }));
	Settle(World, Player, Game, 30);

	// From (600, 600) to (600, -600), past the world origin 600 to its west.
	const TArray<FPlayCheckRoutePoint> PastTheOrigin = { MakePoint(600.0, -600.0) };
	FPlayCheckRouteOptions OnTheOrigin;
	OnTheOrigin.Look = EPlayCheckRouteLook::Target;
	OnTheOrigin.LookLocation = FVector::ZeroVector;
	const int32 OriginDrive = StartRoute(Manager, World, Player, MakeRequest(Player, PastTheOrigin, OnTheOrigin), Error);
	if (!TestTrue(FString::Printf(TEXT("the route watching the world origin starts (error: %s)"), *Error), OriginDrive > 0))
	{
		return false;
	}
	double WorstOffOrigin = 0.0;
	const FRouteRun OriginRun = RunRoute(Manager, World, Player, Game, OriginDrive, 600, PastTheOrigin, [&Player, &WorstOffOrigin](const int32 TickNumber)
	{
		if (TickNumber > 40)
		{
			const FVector ToOrigin = -Player.Character->GetActorLocation();
			const double Off = FMath::Abs(FRotator::NormalizeAxis(ToOrigin.Rotation().Yaw - Player.Controller->GetControlRotation().Yaw));
			WorstOffOrigin = FMath::Max(WorstOffOrigin, Off);
		}
	});
	TestTrue(FString::Printf(TEXT("it arrives (error: %s)"), *OriginRun.Watched.Error), OriginRun.Watched.bFinished && OriginRun.Watched.Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("the view held on the origin while it walked past (%.1f degrees off at most)"), WorstOffOrigin), WorstOffOrigin < 8.0);
	Manager.Shutdown();
	return true;
}

// A sprint is held by a drive of its own alongside the route, as HoldInput holds it: the route starts beside the hold, steering only its
// move and look, and arrives at the sprint's speed, the hold going on until it ends.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRouteBesideAHoldTest, "PlayCheck.Route.BesideAHold", PlayCheckRouteTest::Flags)

bool FPlayCheckRouteBesideAHoldTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckRouteTest;
	if (RefuseToStart(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	UWorld& World = TestWorld.Get();
	SpawnFloor(World);
	FScopedRoutePlayer Player(World, FVector::ZeroVector);
	FSimulatedGame Game;
	Game.SprintSpeed = 900.0;
	Settle(World, Player, Game);
	FPlayCheckDriveManager Manager;

	FString Error;
	FPlayCheckDriveManager::FInjectionRequest Sprint;
	Sprint.Action = Player.SprintAction.Get();
	Sprint.Value = FVector(1.0, 0.0, 0.0);
	Sprint.Frames = 600;
	Sprint.AskedName = TEXT("sprint");
	const int32 SprintDrive = Manager.StartInjection(World, *Player.Controller, { Sprint }, TEXT("hold sprint"), Error);
	if (!TestTrue(FString::Printf(TEXT("a sprint hold starts (error: %s)"), *Error), SprintDrive > 0))
	{
		return false;
	}
	TickFrame(Manager, World, Player, Game);
	TickFrame(Manager, World, Player, Game);

	const TArray<FPlayCheckRoutePoint> Points = { MakePoint(1800.0, 0.0), MakePoint(1800.0, 900.0) };
	const int32 DriveId = StartRoute(Manager, World, Player, MakeRequest(Player, Points), Error);
	if (!TestTrue(FString::Printf(TEXT("the route starts beside the sprint hold (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	TestFalse(TEXT("leaving the sprint hold running"), WatchNow(Manager, SprintDrive).bFinished);
	double TopSpeed = 0.0;
	const FRouteRun Run = RunRoute(Manager, World, Player, Game, DriveId, 600, Points, [&Player, &TopSpeed](const int32 TickNumber)
	{
		TopSpeed = FMath::Max(TopSpeed, Player.Character->GetVelocity().Size2D());
	});
	TestTrue(FString::Printf(TEXT("it arrives at sprint speed (error: %s)"), *Run.Watched.Error), Run.Watched.bFinished && Run.Watched.Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("running at the sprint's 900 cm/s (%.0f)"), TopSpeed), TopSpeed > 850.0);
	TestTrue(FString::Printf(TEXT("its result names only the move and look it steered (%s)"), *FString::Join(Run.Watched.Result.Inputs, TEXT(", "))),
		Run.Watched.Result.Inputs.Num() == 2);
	TestFalse(TEXT("the sprint hold still runs once the route has arrived"), WatchNow(Manager, SprintDrive).bFinished);
	Settle(World, Player, Game, 10);
	TestTrue(FString::Printf(TEXT("and it stops within its last point's radius (%.0f cm away)"), FVector::Dist2D(Player.Feet(), *Points.Last().Location)),
		FVector::Dist2D(Player.Feet(), *Points.Last().Location) <= 64.0);
	Manager.Cancel({ SprintDrive });
	Manager.Shutdown();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
