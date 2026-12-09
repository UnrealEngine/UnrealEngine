// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnhancedActionKeyMapping.h"
#include "EnhancedInputComponent.h"
#include "EnhancedPlayerInput.h"
#include "HAL/IConsoleManager.h"
#include "InputMappingContext.h"
#include "InputTriggers.h"
#include "Misc/AutomationTest.h"
#include "InputMappingQuery.h"
#include "InputTestFramework.h"

// Tests focused on the underlying enhanced input system



constexpr auto BasicSystemTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;	// TODO: Run as Smoke/Client? No world on RunSmokeTests startup...

UControllablePlayer& ABasicSystemTest(FAutomationTestBase* Test, EInputActionValueType ForValueType)
{
	// Initialise
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	Test->TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());	// TODO: Can we early out on a failed Test?

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, ForValueType));

	return Data;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputActionValueMatchesTriggerValue, "Input.System.ActionValueMatchesTriggerValue", BasicSystemTestFlags)

bool FInputActionValueMatchesTriggerValue::RunTest(const FString& Parameters)
{
	// Initialise
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());	// TODO: Can we early out on a failed Test?
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));

	// Test 1 - Boolean
	GIVEN(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));
	AND(TestTrue(TEXT("Desired bool"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<bool>()));
	AND(TestEqual(TEXT("Matching bool"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<bool>(), FInputTestHelper::GetTriggered<bool>(Data, TestAction)));

	// Test 2 - Axis1D
	float Test1DValue = 1.5f;
	GIVEN(AnInputAction(Data, TestAction2, EInputActionValueType::Axis1D));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction2, TestAxis));
	WHEN(AKeyIsActuated(Data, TestAxis, Test1DValue));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction2));
	AND(TestEqual(TEXT("Desired 1D"), FInputTestHelper::GetActionData(Data, TestAction2).GetValue().Get<float>(), Test1DValue));
	AND(TestEqual(TEXT("Matching 1D"), FInputTestHelper::GetActionData(Data, TestAction2).GetValue().Get<float>(), FInputTestHelper::GetTriggered<float>(Data, TestAction2)));

	// Test 3 - Axis2D
	FVector2D Test2DValue(1.5f, -0.25f);
	GIVEN(AnInputAction(Data, TestAction3, EInputActionValueType::Axis2D));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction3, EKeys::Gamepad_Left2D));
	WHEN(AKeyIsActuated(Data, EKeys::Gamepad_LeftX, Test2DValue.X));
	AND(AKeyIsActuated(Data, EKeys::Gamepad_LeftY, Test2DValue.Y));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction3));
	// TestEqual can't handle printing out FVector2Ds so promote to FVector here
	AND(TestEqual(TEXT("Desired 2D"), FInputTestHelper::GetActionData(Data, TestAction3).GetValue().Get<FVector>(), FVector(Test2DValue, 0.f)));
	AND(TestEqual(TEXT("Matching 2D"), FInputTestHelper::GetActionData(Data, TestAction3).GetValue().Get<FVector>(), FInputTestHelper::GetTriggered<FVector>(Data, TestAction3)));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputModifierPairedAxisTest, "Input.System.PairedAxis", BasicSystemTestFlags)

bool FInputModifierPairedAxisTest::RunTest(const FString& Parameters)
{
	GIVEN(UControllablePlayer & Data = ABasicSystemTest(this, EInputActionValueType::Axis2D));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, EKeys::Gamepad_Left2D));

	// 2D axis is driven by the 1D component keys, rather than directly.
	WHEN(AKeyIsActuated(Data, EKeys::Gamepad_LeftX, 1.f));
	AND(AKeyIsActuated(Data, EKeys::Gamepad_LeftY, 1.f));
	AND(InputIsTicked(Data));

	FVector2D Result = FInputTestHelper::GetTriggered<FVector2D>(Data, TestAction);
	THEN(Result.X == 1.f && Result.Y == 1.f);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputMappingQueryTest, "Input.System.MappingQuery", BasicSystemTestFlags)

bool FInputMappingQueryTest::RunTest(const FString& Parameters)
{
	UWorld* World = AnEmptyWorld();
	UControllablePlayer& Data =
	GIVEN(AControllablePlayer(World));
	UInputMappingContext* BaseConfig =
	AND(AnInputContextIsAppliedToAPlayer(Data, TEXT("BaseConfig"), 0));
	UInputMappingContext* CollisionContext =
	AND(AnInputContextIsAppliedToAPlayer(Data, TEXT("CollisionContext"), 10));
	UInputMappingContext* TopConfig =
	AND(AnInputContextIsAppliedToAPlayer(Data, TEXT("TopConfig"), 20));
	UInputAction* Collision =
	AND(AnInputAction(Data, TEXT("Collision"), EInputActionValueType::Boolean));
	UInputAction* TestActionBase =
	AND(AnInputAction(Data, TEXT("TestActionBase"), EInputActionValueType::Boolean));
	UInputAction* TestActionTop =
	AND(AnInputAction(Data, TEXT("TestActionTop"), EInputActionValueType::Boolean));


	// Bind collidable key mapping
	WHEN(AnActionIsMappedToAKey(Data, TEXT("CollisionContext"), TEXT("Collision"), TestKey));

	// Bind alternative keys for these actions
	AND(AnActionIsMappedToAKey(Data, TEXT("BaseConfig"), TEXT("TestActionBase"), TestKey2));
	AND(AnActionIsMappedToAKey(Data, TEXT("TopConfig"), TEXT("TestActionTop"), TestKey3));

	TArray<FMappingQueryIssue> BaseIssues;
	THEN(Data.Subsystem->QueryMapKeyInActiveContextSet(BaseConfig, TestActionBase, TestKey, BaseIssues, EMappingQueryIssue::NoIssue) == EMappingQueryResult::MappingAvailable);
	AND(TestEqual(TEXT("Single issue"), BaseIssues.Num(), 1));
	AND(TestEqual(TEXT("Hidden by existing"), BaseIssues[0].Issue, EMappingQueryIssue::HiddenByExistingMapping));
	ANDALSO(BaseIssues[0].BlockingAction == Collision);
	ANDALSO(BaseIssues[0].BlockingContext == CollisionContext);

	TArray<FMappingQueryIssue> TopIssues;
	THEN(Data.Subsystem->QueryMapKeyInActiveContextSet(TopConfig, TestActionTop, TestKey, TopIssues, EMappingQueryIssue::HidesExistingMapping) == EMappingQueryResult::NotMappable);
	AND(TestEqual(TEXT("Single issue"), TopIssues.Num(), 1));
	AND(TestEqual(TEXT("Hides existing"), TopIssues[0].Issue, EMappingQueryIssue::HidesExistingMapping));
	ANDALSO(TopIssues[0].BlockingAction == Collision);
	ANDALSO(TopIssues[0].BlockingContext == CollisionContext);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputInjectionTest, "Input.System.InputInjection", BasicSystemTestFlags)

bool FInputInjectionTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(ABasicSystemTest(this, EInputActionValueType::Axis1D));

	// Test 1 - Pre first input tick injection is okay
	WHEN(AnInputIsInjected(Data, TestAction, FInputActionValue(0.5f)));
	AND(InputIsTicked(Data));
	/*THEN*/(TestEqual(TEXT("Pre first tick"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<float>(), 0.5f));


	// Test 2 - Player has no mapped actions at all
	WHEN(AnInputIsInjected(Data, TestAction, FInputActionValue(0.5f)));
	AND(InputIsTicked(Data));
	/*THEN*/(TestEqual(TEXT("None mapped"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<float>(), 0.5f));

	// Test 3 - Injection over a mapped action can override action when magnitude exceeds action.
	GIVEN(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(AKeyIsActuated(Data, TestKey));

	WHEN(AnInputIsInjected(Data, TestAction, FInputActionValue(0.5f)));
	AND(InputIsTicked(Data));
	/*THEN*/(TestEqual(TEXT("Mapped action overrides"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<float>(), 1.0f));

	WHEN(AnInputIsInjected(Data, TestAction, FInputActionValue(1.5f)));
	AND(InputIsTicked(Data));
	/*THEN*/(TestEqual(TEXT("Mapped action overridden"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<float>(), 1.5f));

	// Release test key for further tests
	AKeyIsReleased(Data, TestKey);

	// Test 4 - Injection into an unmapped action, but player has a (different) mapped action
	GIVEN(AnInputAction(Data, TestAction2, EInputActionValueType::Axis1D));
	WHEN(AnInputIsInjected(Data, TestAction2, FInputActionValue(0.5f)));
	AND(InputIsTicked(Data));
	/*THEN*/(TestEqual(TEXT("Unmapped with mapped action"), FInputTestHelper::GetActionData(Data, TestAction2).GetValue().Get<float>(), 0.5f));

	// Test 5 - Post tick injection will not affect the action data results!
	WHEN(InputIsTicked(Data));
	AND(AnInputIsInjected(Data, TestAction, FInputActionValue(0.5f)));
	/*THEN*/(TestEqual(TEXT("Post tick"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<float>(), 0.0f));

	// ...until the next tick
	WHEN(InputIsTicked(Data));
	/*THEN*/(TestEqual(TEXT("Post second tick"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<float>(), 0.5f));


	// TODO: Held vs pressed vs released.
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContinuousInjectionSameFrameTest, "Input.System.ContinuousInjectionSameFrame", BasicSystemTestFlags)

bool FInputContinuousInjectionSameFrameTest::RunTest(const FString& Parameters)
{
	// Continuous injection is re-asserted at the top of ProcessInputStack (EnhancedInput.ApplyForcedInputAtConsumeTime),
	// so a change must be reflected the SAME tick it is made -- not one frame later, as it was when the Enhanced
	// Input module ticked forced input after the world tick. Force the CVar on so the test does not depend on the
	// ambient value, and restore it afterwards. (With the CVar off there is no module tick in this harness, so
	// continuous injection would never be applied here at all.)
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EnhancedInput.ApplyForcedInputAtConsumeTime"));
	const bool bRestoreValue = CVar ? CVar->GetBool() : true;
	if (CVar)
	{
		CVar->Set(true);
	}

	UControllablePlayer& Data =
	GIVEN(ABasicSystemTest(this, EInputActionValueType::Axis1D));

	UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
	TestNotNull(TEXT("TestAction exists"), Action);

	// Register the mock as the player input's owning subsystem so ProcessInputStack re-asserts its
	// continuous injection at consume time -- the runtime path this test exists to cover. The harness
	// controller has no local player, so without this the override cannot resolve the subsystem. Scoped
	// to this test: other tests keep driving forced input explicitly via FInputTestHelper::TickForcedInput,
	// and registering globally would double-apply (once explicitly, once via the override).
	Data.PlayerInput->SetOwningInputSubsystem(Data.Subsystem.Get());

	// Starting injection is visible the same tick it starts.
	WHEN(Data.Subsystem->StartContinuousInputInjectionForAction(Action, FInputActionValue(0.5f), {}, {}));
	AND(InputIsTicked(Data));
	/*THEN*/(TestEqual(TEXT("Continuous injection applies same tick"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<float>(), 0.5f));

	// ...and persists while active.
	WHEN(InputIsTicked(Data));
	/*THEN*/(TestEqual(TEXT("Continuous injection persists"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<float>(), 0.5f));

	// Stopping injection releases the value the same tick, with no lingering one-frame residue.
	WHEN(Data.Subsystem->StopContinuousInputInjectionForAction(Action));
	AND(InputIsTicked(Data));
	/*THEN*/(TestEqual(TEXT("Continuous injection released same tick"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<float>(), 0.0f));

	if (CVar)
	{
		CVar->Set(bRestoreValue);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextRegistrationTrackingTest, "Input.System.ContextRegistrationTracking", BasicSystemTestFlags)
bool FInputContextRegistrationTrackingTest::RunTest(const FString& Parameters)
{
	UWorld* World = AnEmptyWorld();
	UControllablePlayer& Data =
	GIVEN(AControllablePlayer(World));
	AND(const FName UntrackedMappingName = TEXT("UntrackedMapping"));
	AND(const FName CountedMappingName = TEXT("CountedMapping"));

	// Test 1 - An untracked mapping that is added twice then removed once is no longer applied
	WHEN(AnInputContextWithTrackingModeIsAppliedToAPlayer(Data, UntrackedMappingName, 0, EMappingContextRegistrationTrackingMode::Untracked));
	AND(AnInputContextIsReappliedToAPlayer(Data, UntrackedMappingName, 0));
	AND(AnInputContextIsRemovedFromAPlayer(Data, UntrackedMappingName));
	THEN(InputContextIsNotApplied(Data, UntrackedMappingName));

	// Test 2a - A registration counted mapping is added twice and then removed once is still applied
	WHEN(AnInputContextWithTrackingModeIsAppliedToAPlayer(Data, CountedMappingName, 0, EMappingContextRegistrationTrackingMode::CountRegistrations));
	AND(AnInputContextIsReappliedToAPlayer(Data, CountedMappingName, 0));
	AND(AnInputContextIsRemovedFromAPlayer(Data, CountedMappingName));
	THEN(InputContextIsApplied(Data, CountedMappingName));

	// Test 2b - The registration counted mapping is removed once more and then no longer applied
	WHEN(AnInputContextIsRemovedFromAPlayer(Data, CountedMappingName));
	THEN(InputContextIsNotApplied(Data, CountedMappingName));

	return true;
}

// Event transition tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputEventTransitionTest, "Input.System.Events.Transitions", BasicSystemTestFlags)	// TODO: Split into individual transition tests?

bool FInputEventTransitionTest::RunTest(const FString& Parameters)
{
	// Event transition tests
	UControllablePlayer& Data =
	GIVEN(ABasicSystemTest(this, EInputActionValueType::Boolean));

	// TODO: We should create a mocked trigger object similar to Hold for this but we don't want UHT doing reflection on it so just assume Hold's behavior. Create a blueprinted trigger for this?
	const float FrameTime = 1.f / 60.f;
	const int TriggerFrames = 3;

	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(UInputTriggerHold * TestTrigger = Cast<UInputTriggerHold>(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerHold>(), TestAction))); // Reassign test trigger to the trigger instance so we can change it later
	check(TestTrigger);	// Need to apply trigger after setting up the mapping or we won't get a valid trigger instance back

	TestTrigger->HoldTimeThreshold = FrameTime * TriggerFrames;
	TestTrigger->bIsOneShot = true;

	// Test 1 - Started -> Canceled

	// Pressing triggers "Started" event
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	// Releasing cancels
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyTriggersCanceled(Data, TestAction));

	// But only once!
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyDoesNotTrigger(Data, TestAction));

	// Test 2 - Started -> Ongoing -> Canceled
	InputIsTicked(Data, FrameTime);	// Clear state

	// Pressing
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	// Holding until trigger frame
	for (int HoldFrame = 1; HoldFrame < TriggerFrames - 1; ++HoldFrame)
	{
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersOngoing(Data, TestAction));
	}

	// Holding over the trigger frame - hold threshold is inclusive
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyTriggersCanceled(Data, TestAction));

	// Test 3 - Started -> Ongoing -> Triggered -> Completed
	InputIsTicked(Data, FrameTime);	// Clear state

	// Pressing
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	// Holding until trigger frame
	for (int HoldFrame = 1; HoldFrame < TriggerFrames - 1; ++HoldFrame)
	{
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersOngoing(Data, TestAction));
	}

	// Holding for a further frame triggers
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(HoldingKeyTriggersAction(Data, TestAction));

	// And then completes
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyTriggersCompleted(Data, TestAction));


	// Test 4 Started + Triggered on same frame -> Completed
	TestTrigger->HoldTimeThreshold = 0.f;
	InputIsTicked(Data, FrameTime);	// Clear state

	// Pressing triggers both Started and Triggered
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));
	ANDALSO(PressingKeyTriggersAction(Data, TestAction));

	// And complete
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(HoldingKeyTriggersCompleted(Data, TestAction));


	// TODO: Triggered -> Ongoing via multiple keys with differing triggers (should be Triggered -> Ongoing + Completed!)

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputEventCompletedTest, "Input.System.Events.Completed", BasicSystemTestFlags)

bool FInputEventCompletedTest::RunTest(const FString& Parameters)
{
	// Holding two mapped keys triggers an action
	GIVEN(UControllablePlayer & Data = ABasicSystemTest(this, EInputActionValueType::Boolean));
	WHEN(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey2));
	AND(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsActuated(Data, TestKey2));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	// Releasing one leaves the action triggered
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(ReleasingKeyTriggersAction(Data, TestAction));

	// Releasing both transitions to Completed
	WHEN(AKeyIsReleased(Data, TestKey2));
	AND(InputIsTicked(Data));
	THEN(ReleasingKeyTriggersCompleted(Data, TestAction));

	// Completed transitions to None the next tick
	WHEN(InputIsTicked(Data));
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemContextChangeIgnoreHeldKeysTest, "Input.System.ContextChange.IgnoreHeldKeys", BasicSystemTestFlags)

bool FInputSystemContextChangeIgnoreHeldKeysTest::RunTest(const FString& Parameters)
{
	// Test that a Pressed trigger does not re-fire when a different input context is added while
	// the key is still held. The UE-270589 fix replaces triggers with fresh instances during
	// rebuild, but runtime state (LastValue) is transferred from old to new triggers so that
	// Pressed correctly sees "already actuated" rather than a false edge. (UE-372464)

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerPressed>(), TestAction));

	// 1 - Press key, Pressed trigger fires once
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	// 2 - Hold tick, trigger transitions to Completed
	WHEN(InputIsTicked(Data));
	THEN(HoldingKeyTriggersCompleted(Data, TestAction));

	// 3 - Hold tick, action is quiet (Pressed fires only once)
	WHEN(InputIsTicked(Data));
	THEN(HoldingKeyDoesNotTrigger(Data, TestAction));

	// 4 - Add a second context while key is held, forcing a mapping rebuild.
	// Using bForceImmediately to rebuild synchronously, like a runtime context change.
	// NOT using ControlMappingsAreRebuilt() — that clears ActionInstanceData (trigger state),
	// which is the data we are testing here.
	// bIgnoreAllPressedKeysUntilRelease defaults to true in FModifyContextOptions.
	{
		UInputMappingContext* SecondContext = NewObject<UInputMappingContext>();
		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->AddMappingContext(SecondContext, 10, Options);
	}

	// 5 - Tick after context change, Pressed must NOT re-fire (MAIN TEST)
	// Without the fix: fresh triggers have LastValue=0, so Pressed sees
	// IsActuated(current)=true AND !IsActuated(LastValue=0)=true -> re-fires.
	// With the fix: LastValue is transferred from old triggers, so Pressed correctly
	// sees !IsActuated(LastValue)=false and does not re-fire.
	WHEN(InputIsTicked(Data));
	THEN(HoldingKeyDoesNotTrigger(Data, TestAction));

	// 6 - Release key
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data));

	// 7 - Re-press key, Pressed trigger fires again normally.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemContextChangeNoHeldKeysTest, "Input.System.ContextChange.NoHeldKeys", BasicSystemTestFlags)

bool FInputSystemContextChangeNoHeldKeysTest::RunTest(const FString& Parameters)
{
	// Regression test: adding a context while no keys are held must not suppress subsequent
	// trigger firing. bShouldBeIgnored should only be set when a key is actually down.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerPressed>(), TestAction));

	// 1 - Add a second context with no keys held
	{
		UInputMappingContext* SecondContext = NewObject<UInputMappingContext>();
		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->AddMappingContext(SecondContext, 10, Options);
	}

	// 2 - Press key, Pressed trigger fires normally (not incorrectly suppressed)
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemContextChangeDownTriggerTest, "Input.System.ContextChange.DownTriggerContinuesAfterRebuild", BasicSystemTestFlags)

bool FInputSystemContextChangeDownTriggerTest::RunTest(const FString& Parameters)
{
	// Test that a Down trigger continues to fire every tick after a mapping rebuild caused by
	// adding a second IMC while the key is held. The previous bShouldBeIgnored-based fix for
	// UE-372464 would skip the entire mapping, causing the Down action to fire Completed and
	// go dead. The correct fix transfers trigger runtime state so no mapping skip is needed.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerDown>(), TestAction));

	// 1 - Press key, Down trigger fires Triggered
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	// 2 - Hold tick, Down continues to fire Triggered
	WHEN(InputIsTicked(Data));
	THEN(HoldingKeyTriggersAction(Data, TestAction));

	// 3 - Add a second context while key is held, forcing a mapping rebuild
	{
		UInputMappingContext* SecondContext = NewObject<UInputMappingContext>();
		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->AddMappingContext(SecondContext, 10, Options);
	}

	// 4 - Tick after context change, Down must STILL fire Triggered (MAIN TEST)
	// Without the fix: bShouldBeIgnored skips the mapping -> Triggered->None -> Completed -> dead
	// With the fix: trigger state is transferred, no mapping skip, Down continues normally
	WHEN(InputIsTicked(Data));
	THEN(HoldingKeyTriggersAction(Data, TestAction));

	// 5 - Another hold tick, still firing
	WHEN(InputIsTicked(Data));
	THEN(HoldingKeyTriggersAction(Data, TestAction));

	// 6 - Release key, Down transitions to Completed
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(ReleasingKeyTriggersCompleted(Data, TestAction));

	// 7 - Next tick quiet
	WHEN(InputIsTicked(Data));
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemContextChangeSharedKeyNoCollateralSuppressionTest, "Input.System.ContextChange.SharedKeyNoCollateralSuppression", BasicSystemTestFlags)

bool FInputSystemContextChangeSharedKeyNoCollateralSuppressionTest::RunTest(const FString& Parameters)
{
	// Regression test: when a key drives MORE THAN ONE action, adding a new held mapping for that key
	// must NOT collaterally suppress an existing, preserved mapping that shares the key. Ignored state
	// is tracked per (Key, Action), so marking the newly added mapping ignored leaves the sibling
	// action untouched.
	//
	// Repro shape from Fortnite (gliding double-jump): SpaceBar -> IA_Jump (consuming, from
	// IMC_Traversal) is held when IMC_GliderRelease adds SpaceBar -> IA_GliderRelease (non-consuming).
	// A per-FKey ignore set suppressed IA_Jump too, dropping it to None -> Completed, which reset the
	// jump guard and let the held key re-fire -> OnJumpPressed fired twice. The glider action is
	// non-consuming so it coexists with the jump mapping rather than evicting it during consolidation.

	const FName GliderContext(TEXT("GliderContext"));

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	// "Jump"-like action: held across the rebuild, must keep firing. A Down trigger is an unambiguous
	// probe — if its mapping is skipped for even one tick it goes Triggered->None->Completed and dies.
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerDown>(), TestAction));

	// "GliderRelease"-like action on the SAME key: non-consuming so it coexists with TestAction. We
	// configure it in its own context (which binds its listeners and the Pressed trigger), then remove
	// that context so the mapping is absent until we add it back while TestKey is held.
	UInputAction* GliderAction =
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	GliderAction->bConsumeInput = false;
	AND(AnInputContextIsAppliedToAPlayer(Data, GliderContext, 10));
	AND(AnActionIsMappedToAKey(Data, GliderContext, TestAction2, TestKey));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerPressed>(), TestAction2));
	AND(AnInputContextIsRemovedFromAPlayer(Data, GliderContext));
	{
		// Force the removal to take effect now (no key held yet) so the first press sees only TestAction.
		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->RequestRebuildControlMappings(Options);
	}

	// 1 - Press the key; Down fires. The glider action is not mapped yet.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	// 2 - Hold; Down keeps firing.
	WHEN(InputIsTicked(Data));
	THEN(HoldingKeyTriggersAction(Data, TestAction));

	// 3 - Add the glider context (same key, NEW mapping) WHILE the key is held, forcing a rebuild.
	{
		UInputMappingContext* GliderCtx = FInputTestHelper::FindContext(Data, GliderContext);
		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->AddMappingContext(GliderCtx, 10, Options);
	}

	// 4 - Tick after the rebuild (MAIN TEST):
	//   - TestAction (preserved, held) must STILL fire Triggered, NOT be collaterally suppressed.
	//     Without the fix the per-FKey ignore set skips it -> Down reports Completed instead of Triggered.
	//   - TestAction2 (the newly added held mapping) must be correctly suppressed until release.
	WHEN(InputIsTicked(Data));
	THEN(HoldingKeyTriggersAction(Data, TestAction));
	ANDALSO(FInputTestHelper::TestNoTrigger(Data, TestAction2));

	// 5 - Release the key; clears the ignored state for the whole key.
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data));

	// 6 - Re-press; both actions now fire normally (the glider suppression has cleared on release).
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));
	ANDALSO(PressingKeyTriggersAction(Data, TestAction2));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemFlushWithQueuedReleaseTest, "Input.System.FlushPressedKeys.QueuedReleaseExempt", BasicSystemTestFlags)

bool FInputSystemFlushWithQueuedReleaseTest::RunTest(const FString& Parameters)
{
	// Regression test for the mobile-touch / scripted Press+Release case where a flush during the
	// same tick as a press should not strand the mapping in the "ignored until released" state.
	// Mirrors the real symptom seen with UI mapping rebuilds firing FlushPressedKeys while a
	// simulated key tap is in flight: without the exemption the next press is silently dropped
	// until bShouldBeIgnored clears.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerPressed>(), TestAction));

	// 1 - Press the key and tick so bDown becomes true and the Pressed trigger fires.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	// 2 - Queue a release for the same tick and then flush before the next tick processes events.
	// The release lives in EventAccumulator at this point; the fix must see it and skip marking
	// the mapping as ignored.
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(Data.PlayerInput->FlushPressedKeys());

	// 3 - Key must NOT be flagged as ignored.
	TestFalse(TEXT("Key must not be marked ignored when a release was queued this tick"), Data.PlayerInput->IsKeyIgnored(TestKey));

	// 4 - A subsequent press must fire Triggered immediately on the next tick. Without the fix,
	// bShouldBeIgnored would be set and the next Pressed would be silently consumed for two ticks
	// (one to swap bDown, one to clear bWasJustFlushed).
	WHEN(InputIsTicked(Data));
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemFlushWithKeyHeldStillIgnoresTest, "Input.System.FlushPressedKeys.HeldKeyStillIgnored", BasicSystemTestFlags)

bool FInputSystemFlushWithKeyHeldStillIgnoresTest::RunTest(const FString& Parameters)
{
	// Control test: when a key is genuinely held (no release queued) during a flush, the original
	// bIgnoreHeldDigitalActionKeysOnFlush behavior must still apply. The new exemption must not
	// regress this path.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerPressed>(), TestAction));

	// 1 - Press the key, tick so bDown is true; no release queued.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	// 2 - Flush while the key is still held.
	WHEN(Data.PlayerInput->FlushPressedKeys());

	// 3 - Key SHOULD be flagged ignored (held-key behavior preserved).
	TestTrue(TEXT("Key must be marked ignored when held during flush"), Data.PlayerInput->IsKeyIgnored(TestKey));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemFlushHeldKeyCompletesWithReleasedValueTest, "Input.System.FlushPressedKeys.HeldKeyCompletesWithReleasedValue", BasicSystemTestFlags)

bool FInputSystemFlushHeldKeyCompletesWithReleasedValueTest::RunTest(const FString& Parameters)
{
	// Regression test: flushing while a key is held marks the mapping ignored, which skips it in
	// PrepareInputDelegatesForEvaluation - so the mapping can never evaluate the action back to
	// zero. The post-tick Triggered -> None transition still fires Completed, but it used to carry
	// the stale pre-flush value. Consumers that latch action values (physics-thread vehicle input
	// holds the last applied value between events) then keep acting on the pre-flush value forever:
	// hold-W-and-alt-tab left the vehicle driving at full throttle in the background.
	//
	// The value reset under test is gated behind EnhancedInput.ResetActionValuesForIgnoredKeysOnFlush.
	// Force the CVar on so the test does not depend on the ambient value, and restore it afterwards.
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EnhancedInput.ResetActionValuesForIgnoredKeysOnFlush"));
	const bool bRestoreValue = CVar ? CVar->GetBool() : true;
	if (CVar)
	{
		CVar->Set(true);
	}

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	// No explicit trigger: the action triggers while actuated, like a vehicle throttle held down.
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));

	// 1 - Press and hold; the action triggers with a pressed value.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));
	TestTrue(TEXT("Held action value must be pressed before the flush"), FInputTestHelper::GetTriggered<bool>(Data, TestAction));

	// 2 - Flush while held, then tick so the post-tick state change runs.
	WHEN(Data.PlayerInput->FlushPressedKeys());
	AND(InputIsTicked(Data));

	// 3 - The flush must complete the action, and the Completed event must carry a released value.
	THEN(ReleasingKeyTriggersCompleted(Data, TestAction));
	TestFalse(TEXT("Completed event fired by a flush must carry a released value"), FInputTestHelper::GetCompleted<bool>(Data, TestAction));

	// 4 - Polling the action value after the flush must also report released.
	TestFalse(TEXT("Action value polled after a flush must be released"),
		Data.PlayerInput->GetActionValue(FInputTestHelper::FindAction(Data, TestAction)).Get<bool>());

	if (CVar)
	{
		CVar->Set(bRestoreValue);
	}

	return true;
}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemFlushIgnoreClearsOnReleaseTest, "Input.System.FlushPressedKeys.IgnoreClearsImmediatelyOnRelease", BasicSystemTestFlags)

bool FInputSystemFlushIgnoreClearsOnReleaseTest::RunTest(const FString& Parameters)
{
	// Regression test: after a flush has marked a mapping ignored (held key during a mapping
	// rebuild), arrival of an IE_Released event for that key must clear bShouldBeIgnored
	// immediately rather than waiting for the next tick. The 1-tick lag is the window where a
	// fast re-press lands "ignored" and is silently consumed — the symptom users see as
	// "have to press Enter twice to toggle the chat".

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerPressed>(), TestAction));

	// 1 - Press, tick — mapping fires Pressed, bDown is true.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	// 2 - Flush while still held — key is marked ignored.
	WHEN(Data.PlayerInput->FlushPressedKeys());
	TestTrue(TEXT("Key is marked ignored after flush while held"), Data.PlayerInput->IsKeyIgnored(TestKey));

	// 3 - Release the key. The InputKey override must clear the ignored marker RIGHT NOW, not
	// at the next tick. The 1-tick lag is the window where a fast re-press lands "ignored" and is
	// silently consumed — the symptom users see as "have to press Enter twice to toggle the chat".
	//
	// Note: this test stops at the immediate-clear assertion on purpose. Verifying that the next
	// press *fires* would require an intermediate tick between release and re-press so that
	// UInputTriggerPressed.UpdateState observes the not-actuated value once and clears its
	// LastValue; without that, the trigger never sees an actuation edge and returns None
	// regardless of whether the ignored marker was cleared. That's a trigger-state-machine
	// property, not a property of the flush/ignore mechanism this test guards.
	WHEN(AKeyIsReleased(Data, TestKey));
	TestFalse(TEXT("Key must be cleared of ignore state immediately on release event"), Data.PlayerInput->IsKeyIgnored(TestKey));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemFlushCancelsOngoingHoldTriggerTest, "Input.System.FlushPressedKeys.CancelsOngoingHoldTrigger", BasicSystemTestFlags)

bool FInputSystemFlushCancelsOngoingHoldTriggerTest::RunTest(const FString& Parameters)
{
	// Regression test for UE-218210's observable requirement: whenever a genuine flush event occurs
	// (window loses focus, input mode changes, etc.), an action with a timed/Ongoing trigger must fire
	// Canceled and have its value reset - the same as if the key had actually been released. This is
	// already implemented by FlushPressedKeys()/AddIgnoredKey(); this test proves it holds today for a
	// Hold trigger so a future change can't silently regress it.
	const float FrameTime = 1.f / 60.f;
	const int TriggerFrames = 3;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(UInputTriggerHold* TestTrigger = Cast<UInputTriggerHold>(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerHold>(), TestAction)));
	check(TestTrigger);	// Need to apply trigger after setting up the mapping or we won't get a valid trigger instance back

	TestTrigger->HoldTimeThreshold = FrameTime * TriggerFrames;
	TestTrigger->bIsOneShot = true;

	// 1 - Press and hold up to, but not through, the Hold threshold - the trigger reaches Ongoing, never Triggered.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	for (int HoldFrame = 1; HoldFrame < TriggerFrames - 1; ++HoldFrame)
	{
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersOngoing(Data, TestAction));
	}
	TestTrue(TEXT("Action must read as actuated while Ongoing, before the flush"), FInputTestHelper::GetOngoing<bool>(Data, TestAction));

	// 2 - Flush while the key is still physically held and the trigger is Ongoing. The key is never
	// actually released - this is the "alt-tab while holding a Hold-triggered action" scenario.
	WHEN(Data.PlayerInput->FlushPressedKeys());
	AND(InputIsTicked(Data, FrameTime));

	// 3 - The flush must Cancel the Ongoing trigger, exactly as a real key release would, and the
	// Canceled event's value must be reset (not the stale pre-flush actuated value).
	THEN(ReleasingKeyTriggersCanceled(Data, TestAction));
	TestFalse(TEXT("Canceled event fired by a flush must carry a released value"), FInputTestHelper::GetCanceled<bool>(Data, TestAction));

	// 4 - Polling the action value after the flush must also report released, and the mapping must not
	// resurrect the action on a later tick without a fresh physical press.
	TestFalse(TEXT("Action value polled after a flush must be released"),
		Data.PlayerInput->GetActionValue(FInputTestHelper::FindAction(Data, TestAction)).Get<bool>());

	WHEN(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyDoesNotTrigger(Data, TestAction));

	return true;
}

// Shared setup for the UE-373710 tests below: builds a context that maps TestKey -> TestAction
// (Boolean) with a Pressed trigger and bound listeners, then removes the context so the mapping is
// absent. Returns with the player set up so the test can press TestKey and add the context back while
// the press is in flight. Mirrors AnActionIsMappedToAKey but tears the mapping down afterwards so the
// later AddMappingContext produces a genuinely NEW mapping (the path that consults
// bIgnoreAllPressedKeysUntilRelease).
static void GivenAReleasedContextMappingTestKeyToABooleanAction(UControllablePlayer& Data)
{
	AnInputContextIsAppliedToAPlayer(Data, TestContext, 0);
	AnInputAction(Data, TestAction, EInputActionValueType::Boolean);
	AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey);
	ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerPressed>(), TestAction);

	AnInputContextIsRemovedFromAPlayer(Data, TestContext);
	{
		// Force the removal to take effect now, while no key is held, so the mapping is genuinely gone.
		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->RequestRebuildControlMappings(Options);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemAddContextIgnoresKeyPressedSameFrameTest, "Input.System.ContextChange.IgnoresKeyPressedSameFrameAsAdd", BasicSystemTestFlags)

bool FInputSystemAddContextIgnoresKeyPressedSameFrameTest::RunTest(const FString& Parameters)
{
	// UE-373710 (MAIN TEST): FModifyContextOptions::bIgnoreAllPressedKeysUntilRelease must suppress a
	// key that is pressed in the SAME frame the mapping context is added, until the key is released and
	// re-pressed. The common pattern is to add the IMC synchronously (bForceImmediately) in response to
	// the very press that opened it - at that moment the IE_Pressed event is still queued in the key
	// state accumulator and FKeyState::bDown has not been set yet, so the previous bDown-only check
	// missed the key entirely and the action triggered immediately (option behaved as if always false).

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	GIVEN(GivenAReleasedContextMappingTestKeyToABooleanAction(Data));

	// 1 - Press the key. Crucially we do NOT tick before adding the context, so bDown is still false and
	// only the pending IE_Pressed accumulator carries the press - the exact UE-373710 condition.
	WHEN(AKeyIsActuated(Data, TestKey));

	// 2 - Add the context back WHILE the press is in flight. bIgnoreAllPressedKeysUntilRelease defaults
	// to true. The newly added held mapping must be flagged ignored.
	{
		UInputMappingContext* Context = FInputTestHelper::FindContext(Data, TestContext);
		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->AddMappingContext(Context, 0, Options);
	}
	THEN(Data.PlayerInput->IsKeyIgnored(TestKey, FInputTestHelper::FindAction(Data, TestAction)));

	// 3 - Tick: the action must NOT trigger because the key is ignored until released.
	WHEN(InputIsTicked(Data));
	THEN(PressingKeyDoesNotTrigger(Data, TestAction));

	// 4 - Another held tick: still suppressed.
	WHEN(InputIsTicked(Data));
	THEN(HoldingKeyDoesNotTrigger(Data, TestAction));

	// 5 - Release the key (clears the ignored state) and tick.
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));

	// 6 - Re-press: now the action fires normally.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemAddContextHonorsIgnoreDisabledTest, "Input.System.ContextChange.IgnoreDisabledTriggersImmediately", BasicSystemTestFlags)

bool FInputSystemAddContextHonorsIgnoreDisabledTest::RunTest(const FString& Parameters)
{
	// UE-373710 (control): with bIgnoreAllPressedKeysUntilRelease explicitly false, a key pressed the
	// same frame the context is added must trigger immediately on the next tick. Guards against the fix
	// over-suppressing and proves the option direction is still honored.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	GIVEN(GivenAReleasedContextMappingTestKeyToABooleanAction(Data));

	// 1 - Press the key (no tick yet).
	WHEN(AKeyIsActuated(Data, TestKey));

	// 2 - Add the context back with the option DISABLED.
	{
		UInputMappingContext* Context = FInputTestHelper::FindContext(Data, TestContext);
		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Options.bIgnoreAllPressedKeysUntilRelease = false;
		Data.Subsystem->AddMappingContext(Context, 0, Options);
	}
	THEN(!Data.PlayerInput->IsKeyIgnored(TestKey));

	// 3 - Tick: the action must fire immediately because the option is disabled.
	WHEN(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemKeyDownOrPendingPressTest, "Input.System.KeyState.IsKeyDownOrPendingPress", BasicSystemTestFlags)

bool FInputSystemKeyDownOrPendingPressTest::RunTest(const FString& Parameters)
{
	// Unit coverage for the helper underpinning the UE-373710 fix: a key pressed but not yet ticked
	// (bDown still false, IE_Pressed only in the accumulator) must read as down-or-pending; after a
	// release with no matching press it must read false.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	// Before any input, the key is neither down nor pending.
	TestFalse(TEXT("Key is not pending before any input"), Data.PlayerInput->IsKeyDownOrPendingPress(TestKey));

	// Press without ticking: bDown is still false but the pending IE_Pressed must be detected. This is
	// the exact condition the UE-373710 fix relies on.
	WHEN(AKeyIsActuated(Data, TestKey));
	THEN(Data.PlayerInput->IsKeyDownOrPendingPress(TestKey));

	// A release queued in the same pre-tick window with no matching swapped press cancels the pending
	// state: net pressed events drop to zero and bDown has not been set, so it reads false.
	WHEN(AKeyIsReleased(Data, TestKey));
	THEN(!Data.PlayerInput->IsKeyDownOrPendingPress(TestKey));

	// After a clean press + tick the key is genuinely down (bDown set) and reads true.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(Data.PlayerInput->IsKeyDownOrPendingPress(TestKey));

	// Release and tick: the release is swapped into EventCounts and applied to bDown, so it reads false.
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(!Data.PlayerInput->IsKeyDownOrPendingPress(TestKey));

	// Double-tap regression: EventCounts still holds the already-applied release from the previous
	// tick. A fresh pre-tick press must still read as pending - a stale, already-applied release must
	// not cancel out a genuinely pending press (only the accumulator carries pending state).
	WHEN(AKeyIsActuated(Data, TestKey));
	THEN(Data.PlayerInput->IsKeyDownOrPendingPress(TestKey));

	return true;
}

// Maps TestKey to TestAction, and returns a context that is not applied yet. That context maps enough new
// actions to make ActionInstanceData reallocate when it is applied.
static UInputMappingContext* GivenAPressedActionAndAnUnappliedContextWithManyNewActions(UControllablePlayer& Data)
{
	AnInputContextIsAppliedToAPlayer(Data, TestContext, 0);
	AnInputAction(Data, TestAction, EInputActionValueType::Boolean);
	AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey);

	UInputMappingContext* BulkContext = NewObject<UTestInputMappingContext>(Data.Player, TEXT("UE398245_BulkContext"));
	constexpr int32 NumNewActions = 64;
	for (int32 Index = 0; Index < NumNewActions; ++Index)
	{
		UInputAction* NewAction = NewObject<UInputAction>(Data.Player, *FString::Printf(TEXT("UE398245_Action%d"), Index));
		NewAction->ValueType = EInputActionValueType::Boolean;
		BulkContext->MapKey(NewAction, TestKey2);
	}
	return BulkContext;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemDelegateRebuildsMappingsImmediatelyTest, "Input.System.ContextChange.DelegateRebuildsMappingsImmediately", BasicSystemTestFlags)

bool FInputSystemDelegateRebuildsMappingsImmediatelyTest::RunTest(const FString& Parameters)
{
	// UE-398245: a delegate that adds a mapping context with bForceImmediately makes ActionInstanceData
	// reallocate while the delegate is executed.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	UInputMappingContext* BulkContext =
	GIVEN(GivenAPressedActionAndAnUnappliedContextWithManyNewActions(Data));

	const UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
	ETriggerEvent ObservedEventInDelegate = ETriggerEvent::None;
	int32 DelegateCallCount = 0;
	Data.InputComponent->BindActionInstanceLambda(Action, ETriggerEvent::Started, [&Data, BulkContext, &DelegateCallCount, &ObservedEventInDelegate](const FInputActionInstance& Instance)
	{
		++DelegateCallCount;
		ObservedEventInDelegate = Instance.GetTriggerEvent();

		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->AddMappingContext(BulkContext, 1, Options);
	});

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));

	THEN(DelegateCallCount == 1);
	ANDALSO(ObservedEventInDelegate == ETriggerEvent::Started);

	ANDALSO(PressingKeyTriggersAction(Data, TestAction));
	ANDALSO(HoldingKeyTriggersStarted(Data, TestAction));

	ANDALSO(Data.Subsystem->HasMappingContext(BulkContext));
	bool bAllNewActionsHaveInstances = true;
	for (const FEnhancedActionKeyMapping& Mapping : BulkContext->GetMappings())
	{
		bAllNewActionsHaveInstances &= Data.PlayerInput->FindActionInstanceData(Mapping.Action) != nullptr;
	}
	ANDALSO(bAllNewActionsHaveInstances);

	// The temporary Started override was undone on the instance at its new address.
	ANDALSO(FInputTestHelper::HasActionData(Data, TestAction));
	ANDALSO(FInputTestHelper::GetActionData(Data, TestAction).GetTriggerEvent() == ETriggerEvent::Triggered);
	ANDALSO(FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<bool>() == true);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemDelegateFlushesMappingsImmediatelyTest, "Input.System.ContextChange.DelegateFlushesMappingsImmediately", BasicSystemTestFlags)

bool FInputSystemDelegateFlushesMappingsImmediatelyTest::RunTest(const FString& Parameters)
{
	// UE-398245: a delegate that requests RebuildWithFlush with bForceImmediately destroys every action
	// instance while the delegate is executed.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	GIVEN(GivenAPressedActionAndAnUnappliedContextWithManyNewActions(Data));

	const UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
	int32 DelegateCallCount = 0;
	bool bFlushFromDelegate = true;
	Data.InputComponent->BindActionInstanceLambda(Action, ETriggerEvent::Started, [&Data, &DelegateCallCount, &bFlushFromDelegate](const FInputActionInstance&)
	{
		++DelegateCallCount;
		if (!bFlushFromDelegate)
		{
			return;
		}

		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->RequestRebuildControlMappings(Options, EInputMappingRebuildType::RebuildWithFlush);
	});

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));

	THEN(DelegateCallCount == 1);
	ANDALSO(HoldingKeyTriggersStarted(Data, TestAction));

	// The flush recreated the instance. The override must not be undone on it.
	ANDALSO(FInputTestHelper::HasActionData(Data, TestAction));
	ANDALSO(FInputTestHelper::GetActionData(Data, TestAction).GetTriggerEvent() == ETriggerEvent::None);
	ANDALSO(FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<bool>() == false);

	// Input still works after the flush.
	bFlushFromDelegate = false;
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data));
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));
	ANDALSO(DelegateCallCount == 2);
	ANDALSO(FInputTestHelper::GetActionData(Data, TestAction).GetTriggerEvent() == ETriggerEvent::Triggered);
	ANDALSO(FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<bool>() == true);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSystemDelegateUnmapsActionImmediatelyTest, "Input.System.ContextChange.DelegateUnmapsActionImmediately", BasicSystemTestFlags)

bool FInputSystemDelegateUnmapsActionImmediatelyTest::RunTest(const FString& Parameters)
{
	// UE-398245: a delegate that removes the mapping context of its action with bForceImmediately makes the
	// rebuild reset the value of the instance. The pressed value must not be written back over that reset.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	GIVEN(GivenAPressedActionAndAnUnappliedContextWithManyNewActions(Data));

	const UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
	int32 StartedCallCount = 0;
	Data.InputComponent->BindActionInstanceLambda(Action, ETriggerEvent::Started, [&Data, &StartedCallCount](const FInputActionInstance&)
	{
		++StartedCallCount;

		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->RemoveMappingContext(FInputTestHelper::FindContext(Data, TestContext), Options);
	});

	// The Triggered delegate of the same press runs after the Started delegate, so it reads the instance after the unmap.
	int32 TriggeredCallCount = 0;
	bool bTriggeredValue = true;
	Data.InputComponent->BindActionInstanceLambda(Action, ETriggerEvent::Triggered, [&TriggeredCallCount, &bTriggeredValue](const FInputActionInstance& Instance)
	{
		++TriggeredCallCount;
		bTriggeredValue = Instance.GetValue().Get<bool>();
	});

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));

	THEN(StartedCallCount == 1);
	ANDALSO(TriggeredCallCount == 1);
	ANDALSO(bTriggeredValue == false);

	return true;
}
