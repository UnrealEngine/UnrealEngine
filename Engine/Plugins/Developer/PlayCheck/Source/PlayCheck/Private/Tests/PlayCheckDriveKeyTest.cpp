// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Components/InputComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputAction.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckDriveManager.h"
#include "PlayCheckModule.h"
#include "PlayCheckPlayers.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

// The key channel and the legacy listing against a player the test sets up itself: a transient Game world registered as a
// world context, so the player resolver finds it, with a local player, a controller and a legacy player input of its own,
// and a drive manager of the test's own, so nothing a live session runs is touched. Nothing ticks, so every input a drive
// sends stays in the player input's accumulators, where the test reads it, and GFrameCounter holds still.
namespace PlayCheckDriveKeyTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	const FKey& HeldButton = EKeys::F6;
	const FKey& OtherButton = EKeys::F7;
	const FKey& BoundButton = EKeys::F8;
	const FKey& ForeignButton = EKeys::F10;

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
		}

		~FScopedTestGameWorld()
		{
			World->EndPlay(EEndPlayReason::Quit);
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}

		UWorld* Get() const { return World; }

	private:
		UWorld* World = nullptr;
	};

	// A local player and a player controller spawned in the world, linked both ways, the controller with a legacy player
	// input and an input component. The player input starts with none of the configured debug exec bindings, so no key a test
	// drives runs one unless the test adds it. The controller goes with its world; the game instance and local player are held
	// for the test and handed to the garbage collector after it.
	class FScopedTestPlayer
	{
	public:
		explicit FScopedTestPlayer(UWorld* const World)
		{
			check(World);
			FWorldContext* const WorldContext = GEngine->GetWorldContextFromWorld(World);
			check(WorldContext);
			GameInstance.Reset(NewObject<UGameInstance>(GEngine));
			LocalPlayer.Reset(NewObject<ULocalPlayer>(GEngine));
			WorldContext->OwningGameInstance = GameInstance.Get();
			Controller = SpawnControllerWithInput(*World);
			Controller->Player = LocalPlayer.Get();
			LocalPlayer->PlayerController = Controller;
		}

		static APlayerController* SpawnControllerWithInput(UWorld& World)
		{
			APlayerController* const SpawnedController = World.SpawnActor<APlayerController>(APlayerController::StaticClass(), FTransform::Identity);
			check(SpawnedController);
			SpawnedController->PlayerInput = NewObject<UPlayerInput>(SpawnedController);
			SpawnedController->PlayerInput->DebugExecBindings.Reset();
			SpawnedController->InputComponent = NewObject<UInputComponent>(SpawnedController);
			return SpawnedController;
		}

		APlayerController* Controller = nullptr;

	private:
		TStrongObjectPtr<UGameInstance> GameInstance;
		TStrongObjectPtr<ULocalPlayer> LocalPlayer;
	};

	// The tests add a play world to the engine's context list, which a live PIE session or a capture in flight would then see
	// as a player of its own; refuse rather than disturb either.
	bool RefuseWhileSomethingIsLive(FAutomationTestBase& Test)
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

	FPlayCheckDriveManager::FInjectionRequest MakeKeyRequest(const FKey& Key, const double Value, const int32 Frames, const FString& AskedName = FString())
	{
		FPlayCheckDriveManager::FInjectionRequest Request;
		Request.Key = Key;
		Request.Value = FVector(Value, 0.0, 0.0);
		Request.Frames = Frames;
		Request.AskedName = AskedName.IsEmpty() ? Key.GetFName().ToString() : AskedName;
		return Request;
	}

	// The events of one kind the player input holds for the key, unread.
	int32 CountUnreadEvents(const APlayerController& Controller, const FKey& Key, const EInputEvent Event)
	{
		const FKeyState* const KeyState = Controller.PlayerInput->GetKeyState(Key);
		return KeyState != nullptr ? KeyState->EventAccumulator[Event].Num() : 0;
	}

	void SendRawKey(APlayerController& Controller, const FKey& Key, const EInputEvent Event)
	{
		Controller.PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(Key, Event, Event == IE_Pressed ? 1.0f : 0.0f));
	}
}

// A cancel lands while the press it sent is still queued for the next tick, so the release waits until that tick has run, and
// the key is refused to a new drive until then; the release still owed goes out at shutdown. An axis key's zero sample waits
// the same way.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckDriveKeyCancelDefersReleaseTest, "PlayCheck.Drive.KeyCancelDefersRelease", PlayCheckDriveKeyTest::Flags)

bool FPlayCheckDriveKeyCancelDefersReleaseTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckDriveKeyTest;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	const FScopedTestPlayer TestPlayer(TestWorld.Get());
	APlayerController& Controller = *TestPlayer.Controller;
	FPlayCheckDriveManager Manager;
	AddExpectedMessagePlain(TEXT("was cancelled"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);

	FString Error;
	const int32 ButtonDrive = Manager.StartInjection(*TestWorld.Get(), Controller, { MakeKeyRequest(HeldButton, 1.0, 10) }, TEXT("hold F6"), Error);
	if (!TestTrue(FString::Printf(TEXT("the button drive starts (error: %s)"), *Error), ButtonDrive > 0))
	{
		return false;
	}
	TestEqual(TEXT("its press is queued"), CountUnreadEvents(Controller, HeldButton, IE_Pressed), 1);

	TestEqual(TEXT("Cancel ends the drive"), Manager.Cancel({ ButtonDrive }), 1);
	TestEqual(TEXT("no release is sent onto the press's own tick"), CountUnreadEvents(Controller, HeldButton, IE_Released), 0);
	TestFalse(TEXT("the release still owed keeps the manager busy"), Manager.IsIdle());

	const int32 Redrive = Manager.StartInjection(*TestWorld.Get(), Controller, { MakeKeyRequest(HeldButton, 1.0, 10) }, TEXT("hold F6 again"), Error);
	TestEqual(TEXT("the key is refused until the game has read its release"), Redrive, 0);
	TestTrue(FString::Printf(TEXT("the refusal says how long to wait (got: %s)"), *Error), Error.Contains(TEXT("has not read the release yet")) && Error.Contains(TEXT("WaitFrames 2")));

	const int32 AxisDrive = Manager.StartInjection(*TestWorld.Get(), Controller, { MakeKeyRequest(EKeys::MouseX, 2.5, 10) }, TEXT("hold MouseX"), Error);
	if (!TestTrue(FString::Printf(TEXT("the axis drive starts (error: %s)"), *Error), AxisDrive > 0))
	{
		return false;
	}
	TestEqual(TEXT("Cancel ends the axis drive"), Manager.Cancel({ AxisDrive }), 1);
	const FKeyState* const HeldMouseState = Controller.PlayerInput->GetKeyState(EKeys::MouseX);
	if (TestNotNull(TEXT("MouseX has key state"), HeldMouseState))
	{
		TestEqual(TEXT("only the held sample is queued: a zero now would be summed with it"), static_cast<int32>(HeldMouseState->SampleCountAccumulator), 1);
	}

	Manager.Shutdown();
	TestTrue(TEXT("shutdown sends the releases still owed"), Manager.IsIdle());
	TestEqual(TEXT("the button's release is sent once"), CountUnreadEvents(Controller, HeldButton, IE_Released), 1);
	const FKeyState* const ReleasedMouseState = Controller.PlayerInput->GetKeyState(EKeys::MouseX);
	if (TestNotNull(TEXT("MouseX still has key state"), ReleasedMouseState))
	{
		TestEqual(TEXT("the axis gets its zero sample"), static_cast<int32>(ReleasedMouseState->SampleCountAccumulator), 2);
		TestEqual(TEXT("the zero sample adds nothing"), ReleasedMouseState->RawValueAccumulator.X, 2.5);
	}
	return true;
}

// A key a running drive holds is refused, naming the drive, and a batch with one refused drive applies no input at all; so is
// a batch two of whose drives hold the same key.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckDriveHeldKeyAndAtomicBatchTest, "PlayCheck.Drive.HeldKeyAndAtomicBatch", PlayCheckDriveKeyTest::Flags)

bool FPlayCheckDriveHeldKeyAndAtomicBatchTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckDriveKeyTest;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	const FScopedTestPlayer TestPlayer(TestWorld.Get());
	APlayerController& Controller = *TestPlayer.Controller;
	UWorld& World = *TestWorld.Get();
	FPlayCheckDriveManager Manager;
	AddExpectedMessagePlain(TEXT("was cancelled"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	FString Error;
	const int32 HoldingDrive = Manager.StartInjection(World, Controller, { MakeKeyRequest(HeldButton, 1.0, 10) }, TEXT("hold F6"), Error);
	if (!TestTrue(FString::Printf(TEXT("the first drive starts (error: %s)"), *Error), HoldingDrive > 0))
	{
		return false;
	}

	TArray<FPlayCheckDriveManager::FPreparedDrive> Batch;
	TestTrue(FString::Printf(TEXT("a drive on another key prepares (error: %s)"), *Error),
		Manager.PrepareInjection(World, Controller, { MakeKeyRequest(OtherButton, 1.0, 10) }, TEXT("hold F7"), Batch.AddDefaulted_GetRef(), Error));
	TestTrue(FString::Printf(TEXT("a drive on the held key prepares, the hold being checked as the batch begins (error: %s)"), *Error),
		Manager.PrepareInjection(World, Controller, { MakeKeyRequest(HeldButton, 1.0, 10) }, TEXT("hold F6 again"), Batch.AddDefaulted_GetRef(), Error));
	const TArray<int32> BatchIds = Manager.BeginBatch(MoveTemp(Batch), Error);
	TestTrue(TEXT("the batch is refused"), BatchIds.IsEmpty());
	TestTrue(FString::Printf(TEXT("the refusal names the holding drive (got: %s)"), *Error),
		Error.Contains(FString::Printf(TEXT("in drive %d"), HoldingDrive)) && Error.Contains(TEXT("already holds F6")));
	TestEqual(TEXT("the other key of the refused batch was never pressed"), CountUnreadEvents(Controller, OtherButton, IE_Pressed), 0);

	FPlayCheckDriveManager::FPreparedDrive Twice;
	TestFalse(TEXT("a key named twice in one drive is refused"),
		Manager.PrepareInjection(World, Controller, { MakeKeyRequest(OtherButton, 1.0, 10), MakeKeyRequest(OtherButton, 1.0, 5) }, TEXT("twice"), Twice, Error));
	TestTrue(FString::Printf(TEXT("the refusal says so (got: %s)"), *Error), Error.Contains(TEXT("named more than once")));

	TArray<FPlayCheckDriveManager::FPreparedDrive> SameKeyBatch;
	TestTrue(FString::Printf(TEXT("a drive on a free key prepares (error: %s)"), *Error),
		Manager.PrepareInjection(World, Controller, { MakeKeyRequest(OtherButton, 1.0, 10) }, TEXT("hold F7"), SameKeyBatch.AddDefaulted_GetRef(), Error));
	TestTrue(FString::Printf(TEXT("a second drive on the same key prepares, the batch being checked as it begins (error: %s)"), *Error),
		Manager.PrepareInjection(World, Controller, { MakeKeyRequest(OtherButton, 1.0, 5) }, TEXT("hold F7 again"), SameKeyBatch.AddDefaulted_GetRef(), Error));
	TestTrue(TEXT("two drives of one batch on one key are refused"), Manager.BeginBatch(MoveTemp(SameKeyBatch), Error).IsEmpty());
	TestTrue(FString::Printf(TEXT("the refusal names the shared key (got: %s)"), *Error), Error.Contains(TEXT("F7 is held by two drives of one batch")));
	TestEqual(TEXT("neither drive of that batch pressed the key"), CountUnreadEvents(Controller, OtherButton, IE_Pressed), 0);

	Manager.Cancel({ HoldingDrive });
	Manager.Shutdown();
	return true;
}

// What PrepareInjection refuses before any drive begins: a controller with no local player, an action with no Enhanced Input
// subsystem, a key with no player input, and a button something else holds down until it is up again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckDrivePrepareKeyRefusalsTest, "PlayCheck.Drive.PrepareKeyRefusals", PlayCheckDriveKeyTest::Flags)

bool FPlayCheckDrivePrepareKeyRefusalsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckDriveKeyTest;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	const FScopedTestPlayer TestPlayer(TestWorld.Get());
	APlayerController& Controller = *TestPlayer.Controller;
	UWorld& World = *TestWorld.Get();
	FPlayCheckDriveManager Manager;
	FString Error;

	// The shape a controller is left in once the debug camera has taken its local player.
	APlayerController* const Orphan = FScopedTestPlayer::SpawnControllerWithInput(World);
	FPlayCheckDriveManager::FPreparedDrive Refused;
	TestFalse(TEXT("a controller with no local player is refused"),
		Manager.PrepareInjection(World, *Orphan, { MakeKeyRequest(HeldButton, 1.0, 10) }, TEXT("orphan"), Refused, Error));
	TestTrue(FString::Printf(TEXT("the refusal says why (got: %s)"), *Error), Error.Contains(TEXT("has no local player")));

	FPlayCheckDriveManager::FInjectionRequest ActionRequest;
	TStrongObjectPtr<UInputAction> Action(NewObject<UInputAction>());
	ActionRequest.Action = Action.Get();
	ActionRequest.Value = FVector(1.0, 0.0, 0.0);
	ActionRequest.Frames = 1;
	TestFalse(TEXT("an action with no Enhanced Input subsystem is refused"),
		Manager.PrepareInjection(World, Controller, { ActionRequest }, TEXT("action"), Refused, Error));
	TestTrue(FString::Printf(TEXT("the refusal says why (got: %s)"), *Error), Error.Contains(TEXT("no Enhanced Input subsystem")));

	UPlayerInput* const PlayerInput = Controller.PlayerInput;
	Controller.PlayerInput = nullptr;
	TestFalse(TEXT("a key with no player input is refused"),
		Manager.PrepareInjection(World, Controller, { MakeKeyRequest(HeldButton, 1.0, 10) }, TEXT("no input"), Refused, Error));
	TestTrue(FString::Printf(TEXT("the refusal says why (got: %s)"), *Error), Error.Contains(TEXT("no player input")));
	Controller.PlayerInput = PlayerInput;

	SendRawKey(Controller, ForeignButton, IE_Pressed);
	TestFalse(TEXT("a button something else pressed is refused"),
		Manager.PrepareInjection(World, Controller, { MakeKeyRequest(ForeignButton, 1.0, 10) }, TEXT("foreign"), Refused, Error));
	TestTrue(FString::Printf(TEXT("the refusal says why (got: %s)"), *Error), Error.Contains(TEXT("already held down by something other than PlayCheck")));
	SendRawKey(Controller, ForeignButton, IE_Released);
	FPlayCheckDriveManager::FPreparedDrive Allowed;
	TestTrue(FString::Printf(TEXT("once released it can be driven (error: %s)"), *Error),
		Manager.PrepareInjection(World, Controller, { MakeKeyRequest(ForeignButton, 1.0, 10) }, TEXT("foreign released"), Allowed, Error));

	FVector Value;
	TestFalse(TEXT("a key value a float cannot hold is refused"), FPlayCheckDriveManager::KeyValueFromComponents(EKeys::MouseX, FVector(1.0e40, 0.0, 0.0), Value, Error));
	Manager.Shutdown();
	return true;
}

// A driven key is recorded under the engine's name for it, with what the agent asked for, as a key with no game reading; a
// trigger axis key is marked as one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckDriveKeyRecordDescriptionTest, "PlayCheck.Drive.KeyRecordDescription", PlayCheckDriveKeyTest::Flags)

bool FPlayCheckDriveKeyRecordDescriptionTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckDriveKeyTest;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	const FScopedTestPlayer TestPlayer(TestWorld.Get());
	APlayerController& Controller = *TestPlayer.Controller;
	FPlayCheckDriveManager Manager;
	AddExpectedMessagePlain(TEXT("was cancelled"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	FString Error;
	const int32 DriveId = Manager.StartInjection(*TestWorld.Get(), Controller,
		{ MakeKeyRequest(HeldButton, 1.0, 3, TEXT("f6")), MakeKeyRequest(EKeys::Gamepad_LeftTriggerAxis, 0.5, 3) }, TEXT("record"), Error);
	if (!TestTrue(FString::Printf(TEXT("the drive starts (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	FPlayCheckPlayer Player;
	TestTrue(TEXT("the test world is a player"), UE::PlayCheck::FindPlayerForWorld(*TestWorld.Get(), Player));
	const FPlayCheckPlayerInputRecord* const Record = Manager.GetInputRecorder().FindRecord(Player.Number);
	if (TestNotNull(TEXT("the player has a record"), Record) && TestEqual(TEXT("both keys are described"), Record->Inputs.Num(), 2))
	{
		const FPlayCheckRecordedInputDesc& Button = Record->Inputs[0];
		TestEqual(TEXT("the button is named as the engine names it"), Button.Name, FString(TEXT("F6")));
		TestEqual(TEXT("with what was asked for"), Button.AskedName, FString(TEXT("f6")));
		TestEqual(TEXT("its source is key"), Button.Source, FString(TEXT("key")));
		TestTrue(TEXT("it has no asset path"), Button.Path.IsEmpty());
		TestEqual(TEXT("a button is Boolean"), Button.ValueType, EPlayCheckInputValueType::Boolean);
		TestFalse(TEXT("a key has no game reading"), Button.bReadsGameRegistration);
		TestTrue(TEXT("with no Enhanced Input, the key reaches no action"), Button.ReachedActionPaths.IsEmpty());
		const FPlayCheckRecordedInputDesc& Trigger = Record->Inputs[1];
		TestEqual(TEXT("an axis key is Axis1D"), Trigger.ValueType, EPlayCheckInputValueType::Axis1D);
		TestTrue(TEXT("a trigger axis key is marked as one"), Trigger.bTriggerAxis);
		TestFalse(TEXT("a button is not a trigger axis"), Button.bTriggerAxis);
	}
	Manager.Cancel({ DriveId });
	Manager.Shutdown();
	return true;
}

// A key reaches every action that maps it, or maps the paired 2D axis it feeds; a key nothing maps reaches nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckDriveKeyReachTest, "PlayCheck.Drive.KeyReach", PlayCheckDriveKeyTest::Flags)

bool FPlayCheckDriveKeyReachTest::RunTest(const FString& Parameters)
{
	const TStrongObjectPtr<UInputAction> Move(NewObject<UInputAction>());
	const TStrongObjectPtr<UInputAction> Look(NewObject<UInputAction>());
	const TStrongObjectPtr<UInputAction> Fire(NewObject<UInputAction>());
	const TStrongObjectPtr<UInputAction> FireAuto(NewObject<UInputAction>());
	const auto MakeAction = [](const UInputAction* const Action, TArray<FKey> Keys)
	{
		FPlayCheckInputAction Info;
		Info.Action = Action;
		Info.Keys = MoveTemp(Keys);
		return Info;
	};
	const TArray<FPlayCheckInputAction> Actions = {
		MakeAction(Move.Get(), { EKeys::W, EKeys::Gamepad_Left2D }),
		MakeAction(Look.Get(), { EKeys::Mouse2D }),
		MakeAction(Fire.Get(), { EKeys::LeftMouseButton }),
		MakeAction(FireAuto.Get(), { EKeys::LeftMouseButton }),
	};
	TestTrue(TEXT("W reaches Move"), FPlayCheckDriveManager::FindReachedActions(Actions, EKeys::W) == TArray<int32>({ 0 }));
	TestTrue(TEXT("Gamepad_LeftY reaches Move through Gamepad_Left2D"), FPlayCheckDriveManager::FindReachedActions(Actions, EKeys::Gamepad_LeftY) == TArray<int32>({ 0 }));
	TestTrue(TEXT("MouseX reaches Look through Mouse2D"), FPlayCheckDriveManager::FindReachedActions(Actions, EKeys::MouseX) == TArray<int32>({ 1 }));
	TestTrue(TEXT("the left mouse button reaches both fire actions"), FPlayCheckDriveManager::FindReachedActions(Actions, EKeys::LeftMouseButton) ==
		TArray<int32>({ 2, 3 }));
	TestTrue(TEXT("F6 reaches nothing"), FPlayCheckDriveManager::FindReachedActions(Actions, EKeys::F6).IsEmpty());
	return true;
}

// The legacy listing: an action and an axis of one name are bound apart, an axis key keeps its scale, an action key its
// modifiers, an inverted axis says so, the engine's own mappings are listed as such, and keys bound straight to the input
// component are listed too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckDriveLegacyMappingsTest, "PlayCheck.Drive.LegacyMappings", PlayCheckDriveKeyTest::Flags)

bool FPlayCheckDriveLegacyMappingsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckDriveKeyTest;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	const FScopedTestPlayer TestPlayer(TestWorld.Get());
	APlayerController& Controller = *TestPlayer.Controller;
	UPlayerInput& PlayerInput = *Controller.PlayerInput;
	const FName LookName(TEXT("PlayCheckTestLook"));
	const FName UseName(TEXT("PlayCheckTestUse"));
	PlayerInput.AxisMappings.Add(FInputAxisKeyMapping(LookName, EKeys::MouseY, -1.0f));
	PlayerInput.ActionMappings.Add(FInputActionKeyMapping(LookName, EKeys::F12));
	PlayerInput.ActionMappings.Add(FInputActionKeyMapping(UseName, EKeys::E, /*bInShift=*/true));
	PlayerInput.InvertedAxis.Add(LookName);
	Controller.InputComponent->BindAxis(LookName);
	Controller.InputComponent->KeyBindings.Add(FInputKeyBinding(FInputChord(BoundButton), IE_Pressed));
	Controller.InputComponent->AxisKeyBindings.Add(FInputAxisKeyBinding(EKeys::Gamepad_LeftX));

	const TArray<FPlayCheckLegacyMapping> Mappings = FPlayCheckDriveManager::GetLegacyMappings(Controller);
	const auto FindMapping = [&Mappings](const FName Name, const bool bAxis, const bool bEngineDefined)
	{
		return Mappings.FindByPredicate([Name, bAxis, bEngineDefined](const FPlayCheckLegacyMapping& Mapping)
		{
			return Mapping.Name == Name && Mapping.bAxis == bAxis && Mapping.bEngineDefined == bEngineDefined;
		});
	};
	const FPlayCheckLegacyMapping* const LookAxis = FindMapping(LookName, true, false);
	if (TestNotNull(TEXT("the axis mapping is listed"), LookAxis) && TestEqual(TEXT("with its one key"), LookAxis->Keys.Num(), 1))
	{
		TestTrue(TEXT("the axis is bound"), LookAxis->bBound);
		TestTrue(TEXT("the axis is inverted"), LookAxis->bInverted);
		TestTrue(TEXT("its key is MouseY"), LookAxis->Keys[0].Key == EKeys::MouseY);
		TestEqual(TEXT("with its scale"), LookAxis->Keys[0].Scale, -1.0f);
	}
	const FPlayCheckLegacyMapping* const LookAction = FindMapping(LookName, false, false);
	if (TestNotNull(TEXT("the action mapping of the same name is listed apart"), LookAction))
	{
		TestFalse(TEXT("binding the axis does not bind the action"), LookAction->bBound);
		TestFalse(TEXT("an action is never inverted"), LookAction->bInverted);
	}
	const FPlayCheckLegacyMapping* const Use = FindMapping(UseName, false, false);
	if (TestNotNull(TEXT("the chorded action is listed"), Use) && TestEqual(TEXT("with its one key"), Use->Keys.Num(), 1))
	{
		TestTrue(TEXT("its key is E"), Use->Keys[0].Key == EKeys::E);
		TestTrue(TEXT("it needs LeftShift held"), Use->Keys[0].Modifiers == TArray<FKey>({ EKeys::LeftShift }));
		TestEqual(TEXT("an action key's scale is 1"), Use->Keys[0].Scale, 1.0f);
	}
	// The engine's own mappings are process-wide and added only when a DefaultPawn first spawns, so the test lists whichever exist.
	for (const FInputAxisKeyMapping& EngineMapping : UPlayerInput::GetEngineDefinedAxisMappings())
	{
		TestNotNull(FString::Printf(TEXT("the engine's %s is listed as engine-defined"), *EngineMapping.AxisName.ToString()), FindMapping(EngineMapping.AxisName, true, true));
	}

	const TArray<FKey> BoundKeys = FPlayCheckDriveManager::GetBoundKeys(Controller);
	TestTrue(TEXT("a key binding's key is listed"), BoundKeys.Contains(BoundButton));
	TestTrue(TEXT("an axis key binding's key is listed"), BoundKeys.Contains(EKeys::Gamepad_LeftX));
	return true;
}

// A button with a debug exec binding says so in the drive's notes whatever modifiers the binding needs, and the log warns once
// per binding, not once per drive.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckDriveDebugBindingNoteTest, "PlayCheck.Drive.DebugBindingNote", PlayCheckDriveKeyTest::Flags)

bool FPlayCheckDriveDebugBindingNoteTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckDriveKeyTest;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("NoDebugExecBindings")))
	{
		AddInfo(TEXT("-NoDebugExecBindings turns debug exec bindings off, so there is nothing to note"));
		return true;
	}
	const FScopedTestGameWorld TestWorld(7);
	const FScopedTestPlayer TestPlayer(TestWorld.Get());
	APlayerController& Controller = *TestPlayer.Controller;
	FPlayCheckDriveManager Manager;
	// Needing Control, which nothing holds here, it is noted without running.
	FKeyBind Binding;
	Binding.Key = BoundButton;
	Binding.Command = TEXT("PlayCheckDriveKeyTestCommand");
	Binding.Control = true;
	Controller.PlayerInput->DebugExecBindings.Add(Binding);

	const TArray<FPlayCheckDebugBinding> Bindings = FPlayCheckDriveManager::GetDebugBindings(Controller);
	const FPlayCheckDebugBinding* const Listed = Bindings.FindByPredicate([](const FPlayCheckDebugBinding& Candidate) { return Candidate.Command == TEXT("PlayCheckDriveKeyTestCommand"); });
	if (TestNotNull(TEXT("the binding is listed"), Listed))
	{
		TestTrue(TEXT("on its key"), Listed->Key == BoundButton);
		TestTrue(TEXT("needing LeftControl"), Listed->Modifiers == TArray<FKey>({ EKeys::LeftControl }));
	}

	AddExpectedMessagePlain(TEXT("has the debug exec binding 'PlayCheckDriveKeyTestCommand'"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("was cancelled"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	for (int32 DriveNumber = 1; DriveNumber <= 2; ++DriveNumber)
	{
		FString Error;
		const int32 DriveId = Manager.StartInjection(*TestWorld.Get(), Controller, { MakeKeyRequest(BoundButton, 1.0, 5) }, TEXT("press F8"), Error);
		if (!TestTrue(FString::Printf(TEXT("drive %d starts (error: %s)"), DriveNumber, *Error), DriveId > 0))
		{
			return false;
		}
		const TArray<FString> Notes = Manager.GetStartNotes(DriveId);
		TestTrue(FString::Printf(TEXT("drive %d notes the binding (notes: %s)"), DriveNumber, *FString::Join(Notes, TEXT(" | "))),
			Notes.ContainsByPredicate([](const FString& Note) { return Note.Contains(TEXT("PlayCheckDriveKeyTestCommand")) && Note.Contains(TEXT("LeftControl")); }));
		Manager.Cancel({ DriveId });
		// The release still owed goes out here, so the next drive finds the key up.
		Manager.Shutdown();
	}
	return true;
}

// The tests below advance their drives by hand: one engine frame is counted on and the manager ticked, as its core ticker
// does after a world tick. The player input is never processed, so what the drive sends stays queued where the test reads it.
namespace PlayCheckDriveKeyTest
{
	// What a watch delivered; shared with the watch, so one delivered after the test has moved on writes nowhere it should not.
	struct FWatchedDrive
	{
		bool bFinished = false;
		FPlayCheckDriveResult Result;
		FString Error;
	};

	FWatchedDrive TickAndWatch(FPlayCheckDriveManager& Manager, const int32 DriveId)
	{
		++GFrameCounter;
		Manager.Tick();
		const TSharedRef<FWatchedDrive> Watched = MakeShared<FWatchedDrive>();
		Manager.WatchDrive(DriveId, [Watched](const FPlayCheckDriveResult& Finished, const FString& Error)
		{
			Watched->Result = Finished;
			Watched->Error = Error;
			Watched->bFinished = true;
		});
		return *Watched;
	}
}

// A key drive whose controller another controller takes the local player from (the debug camera does) fails on its next tick
// rather than drive a controller nobody plays, and its release still reaches that controller's player input.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckDriveOrphanedControllerTest, "PlayCheck.Drive.OrphanedControllerFailsKeyDrive", PlayCheckDriveKeyTest::Flags)

bool FPlayCheckDriveOrphanedControllerTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckDriveKeyTest;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	const FScopedTestPlayer TestPlayer(TestWorld.Get());
	APlayerController& Controller = *TestPlayer.Controller;
	FPlayCheckDriveManager Manager;
	AddExpectedMessagePlain(TEXT("no longer has the local player"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	FString Error;
	const int32 DriveId = Manager.StartInjection(*TestWorld.Get(), Controller, { MakeKeyRequest(HeldButton, 1.0, 10) }, TEXT("hold F6"), Error);
	if (!TestTrue(FString::Printf(TEXT("the drive starts (error: %s)"), *Error), DriveId > 0))
	{
		return false;
	}
	UPlayer* const LocalPlayer = Controller.Player;
	Controller.Player = nullptr;
	const FWatchedDrive Watched = TickAndWatch(Manager, DriveId);
	Controller.Player = LocalPlayer;
	TestTrue(TEXT("the drive has ended"), Watched.bFinished);
	TestTrue(FString::Printf(TEXT("it failed for losing the local player (got: %s)"), *Watched.Error), Watched.Error.Contains(TEXT("no longer has the local player")));
	TestEqual(TEXT("the release reached the player input"), CountUnreadEvents(Controller, HeldButton, IE_Released), 1);
	Manager.Shutdown();
	return true;
}

// A button something else releases during the drive's last tick is not released a second time, and the drive completes with a
// note saying so. The release a drive sends keeps the key refused until the game has read it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckDriveReleasedButtonTest, "PlayCheck.Drive.ReleasedButtonNotedOnce", PlayCheckDriveKeyTest::Flags)

bool FPlayCheckDriveReleasedButtonTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckDriveKeyTest;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(7);
	const FScopedTestPlayer TestPlayer(TestWorld.Get());
	APlayerController& Controller = *TestPlayer.Controller;
	FPlayCheckDriveManager Manager;
	AddExpectedMessagePlain(TEXT("released the button during its last tick"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	FString Error;
	const int32 TapId = Manager.StartInjection(*TestWorld.Get(), Controller, { MakeKeyRequest(OtherButton, 1.0, 1) }, TEXT("tap F7"), Error);
	if (!TestTrue(FString::Printf(TEXT("the tap starts (error: %s)"), *Error), TapId > 0))
	{
		return false;
	}
	SendRawKey(Controller, OtherButton, IE_Released);
	const FWatchedDrive Tap = TickAndWatch(Manager, TapId);
	TestTrue(TEXT("the tap has ended"), Tap.bFinished);
	TestTrue(FString::Printf(TEXT("it completed (error: %s)"), *Tap.Error), Tap.Error.IsEmpty());
	TestEqual(TEXT("only the other release is queued"), CountUnreadEvents(Controller, OtherButton, IE_Released), 1);
	TestTrue(FString::Printf(TEXT("the result notes it (notes: %s)"), *FString::Join(Tap.Result.Notes, TEXT(" | "))),
		Tap.Result.Notes.ContainsByPredicate([](const FString& Note) { return Note.Contains(TEXT("released the button during its last tick")); }));
	TestTrue(TEXT("a button has no game reading, so no unregistered frames"), Tap.Result.UnregisteredFrames == TArray<int32>({ 0 }));

	const int32 HoldId = Manager.StartInjection(*TestWorld.Get(), Controller, { MakeKeyRequest(HeldButton, 1.0, 1) }, TEXT("tap F6"), Error);
	TestTrue(FString::Printf(TEXT("a second tap starts (error: %s)"), *Error), HoldId > 0);
	const FWatchedDrive SecondTap = TickAndWatch(Manager, HoldId);
	TestTrue(FString::Printf(TEXT("and completes (error: %s)"), *SecondTap.Error), SecondTap.bFinished && SecondTap.Error.IsEmpty());
	TestEqual(TEXT("its own release is sent"), CountUnreadEvents(Controller, HeldButton, IE_Released), 1);
	const int32 Redrive = Manager.StartInjection(*TestWorld.Get(), Controller, { MakeKeyRequest(HeldButton, 1.0, 1) }, TEXT("tap F6 again"), Error);
	TestEqual(TEXT("re-driving it before the game reads the release is refused"), Redrive, 0);
	TestTrue(FString::Printf(TEXT("for one frame (got: %s)"), *Error), Error.Contains(TEXT("WaitFrames 1")));
	Manager.Shutdown();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
