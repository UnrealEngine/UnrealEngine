// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnhancedInputComponent.h"
#include "EnhancedPlayerInput.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "InputTestFramework.h"
#include "InputTriggers.h"
#include "Misc/AutomationTest.h"
#include "UserSettings/EnhancedInputUserSettings.h"

// Tests for control mapping rebuilds that happen while actions are in progress. These use
// ControlMappingsAreRebuiltPreservingState, because production rebuilds keep action instance data.

constexpr auto RebuildTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;
constexpr auto RebuildKnownBugTestFlags = RebuildTestFlags | InputKnownBugTestFlags;

static UControllablePlayer& RebuildTest_APlayerWithAction(FAutomationTestBase* Test, EInputActionValueType ValueType)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	Test->TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, ValueType));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	return Data;
}

static float RebuildTest_GetActionValue(UControllablePlayer& Data, FName ActionName)
{
	return Data.PlayerInput->GetActionValue(FInputTestHelper::FindAction(Data, ActionName)).Get<float>();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputRebuildRetainedValueNotModifiedTwiceTest, "Input.Rebuild.RetainedHeldValueIsNotModifiedTwice", RebuildKnownBugTestFlags)

bool FInputRebuildRetainedValueNotModifiedTwiceTest::RunTest(const FString& Parameters)
{
	// Known bug: every rebuild runs InitializeMappingActionModifiers, which applies the mapping modifiers to the
	// retained (already modified) action value a second time. The value is wrong until the next key event.
	UControllablePlayer& Data =
	GIVEN(RebuildTest_APlayerWithAction(this, EInputActionValueType::Axis1D));

	UInputModifierScalar* Scalar = NewObject<UInputModifierScalar>();
	Scalar->Scalar = FVector(2.0);
	AND(AModifierIsAppliedToAnActionMapping(Data, Scalar, TestContext, TestAction, TestKey));

	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Axis1D));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction2, TestKey2));
	AND(AModifierIsAppliedToAnActionMapping(Data, NewObject<UInputModifierNegate>(), TestContext, TestAction2, TestKey2));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsActuated(Data, TestKey2));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("Scaled value before the rebuild"), RebuildTest_GetActionValue(Data, TestAction), 2.f);
	TestEqual(TEXT("Negated value before the rebuild"), RebuildTest_GetActionValue(Data, TestAction2), -1.f);

	WHEN(ControlMappingsAreRebuiltPreservingState(Data));
	TestEqual(TEXT("Scaled value is unchanged by the rebuild"), RebuildTest_GetActionValue(Data, TestAction), 2.f);
	TestEqual(TEXT("Negated value keeps its sign through the rebuild"), RebuildTest_GetActionValue(Data, TestAction2), -1.f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputRebuildRemovedContextCancelsOngoingTest, "Input.Rebuild.RemovedContextCancelsOngoingAction", RebuildTestFlags)

bool FInputRebuildRemovedContextCancelsOngoingTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(RebuildTest_APlayerWithAction(this, EInputActionValueType::Boolean));

	UInputTriggerHold* Hold = NewObject<UInputTriggerHold>();
	Hold->HoldTimeThreshold = 1.f;
	AND(ATriggerIsAppliedToAnAction(Data, Hold, TestAction));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, 0.125f));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	WHEN(AnInputContextIsRemovedFromAPlayer(Data, TestContext));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	AND(InputIsTicked(Data, 0.125f));
	THEN(PressingKeyTriggersCanceled(Data, TestAction));
	ANDALSO(!FInputTestHelper::TestTriggered(Data, TestAction));
	ANDALSO(!FInputTestHelper::HasActionData(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputRebuildRemovedContextCompletesTriggeredTest, "Input.Rebuild.RemovedContextCompletesTriggeredAction", RebuildTestFlags)

bool FInputRebuildRemovedContextCompletesTriggeredTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(RebuildTest_APlayerWithAction(this, EInputActionValueType::Boolean));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	WHEN(AnInputContextIsRemovedFromAPlayer(Data, TestContext));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersCompleted(Data, TestAction));
	ANDALSO(!FInputTestHelper::TestTriggered(Data, TestAction));
	TestFalse(TEXT("Completed reports the released value"), FInputTestHelper::GetCompleted<bool>(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputRebuildReconcileDisabledDropsInstanceTest, "Input.Rebuild.ReconcileDisabledDropsInstanceSilently", RebuildTestFlags)

bool FInputRebuildReconcileDisabledDropsInstanceTest::RunTest(const FString& Parameters)
{
	// Documents the rollback path of EnhancedInput.ReconcileRemovedMappingDelegates: no Canceled or Completed event.
	FScopedInputConsoleVariable ReconcileCVar(TEXT("EnhancedInput.ReconcileRemovedMappingDelegates"), 0);
	TestTrue(TEXT("EnhancedInput.ReconcileRemovedMappingDelegates exists"), ReconcileCVar.IsValid());

	UControllablePlayer& Data =
	GIVEN(RebuildTest_APlayerWithAction(this, EInputActionValueType::Boolean));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	WHEN(AnInputContextIsRemovedFromAPlayer(Data, TestContext));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	THEN(!FInputTestHelper::HasActionData(Data, TestAction));

	WHEN(InputIsTicked(Data));
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputRebuildWithFlushEndsActivationTest, "Input.Rebuild.WithFlushEndsActivationBeforeRestart", RebuildKnownBugTestFlags)

bool FInputRebuildWithFlushEndsActivationTest::RunTest(const FString& Parameters)
{
	// Known bug: RebuildWithFlush empties the action instance data. The activation in progress never reports
	// Completed or Canceled, and the still held key reports Started again, so listeners see two Starts in a row.
	UControllablePlayer& Data =
	GIVEN(RebuildTest_APlayerWithAction(this, EInputActionValueType::Boolean));

	UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
	int32 NumStarted = 0;
	int32 NumEnded = 0;
	Data.InputComponent->BindActionInstanceLambda(Action, ETriggerEvent::Started, [&NumStarted](const FInputActionInstance&) { ++NumStarted; });
	Data.InputComponent->BindActionInstanceLambda(Action, ETriggerEvent::Completed, [&NumEnded](const FInputActionInstance&) { ++NumEnded; });
	Data.InputComponent->BindActionInstanceLambda(Action, ETriggerEvent::Canceled, [&NumEnded](const FInputActionInstance&) { ++NumEnded; });

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("One Started for the press"), NumStarted, 1);

	WHEN(ControlMappingsAreRebuiltPreservingState(Data, EInputMappingRebuildType::RebuildWithFlush));
	AND(InputIsTicked(Data));
	AND(InputIsTicked(Data));
	TestTrue(TEXT("Every Started after the first is preceded by a Completed or Canceled"), NumStarted <= NumEnded + 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputRebuildFlushRequestSurvivesPlainRequestTest, "Input.Rebuild.FlushRequestSurvivesLaterPlainRequest", RebuildTestFlags)

bool FInputRebuildFlushRequestSurvivesPlainRequestTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(RebuildTest_APlayerWithAction(this, EInputActionValueType::Boolean));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("Action is triggered before any rebuild"), FInputTestHelper::GetActionData(Data, TestAction).GetTriggerEvent(), ETriggerEvent::Triggered);

	// A plain forced rebuild keeps the action state.
	WHEN(ControlMappingsAreRebuiltPreservingState(Data));
	TestEqual(TEXT("A plain rebuild keeps the action state"), FInputTestHelper::GetActionData(Data, TestAction).GetTriggerEvent(), ETriggerEvent::Triggered);

	// A deferred flush request followed by a forced plain request in the same frame must still flush.
	WHEN(Data.Subsystem->RequestRebuildControlMappings(FModifyContextOptions(), EInputMappingRebuildType::RebuildWithFlush));
	AND(ControlMappingsAreRebuiltPreservingState(Data, EInputMappingRebuildType::Rebuild));
	TestEqual(TEXT("The pending flush was not downgraded"), FInputTestHelper::GetActionData(Data, TestAction).GetTriggerEvent(), ETriggerEvent::None);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputRebuildIgnoreHeldKeysOptionIsAndedTest, "Input.Rebuild.IgnoreHeldKeysOptionIsAndedAcrossRequests", RebuildTestFlags)

bool FInputRebuildIgnoreHeldKeysOptionIsAndedTest::RunTest(const FString& Parameters)
{
	const FName LateContext(TEXT("LateContext"));

	UWorld* World =
	GIVEN(AnEmptyWorld());
	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	// Build the late context's mapping, then take the context off again so it can be added while the key is held.
	AND(AnInputContextIsAppliedToAPlayer(Data, LateContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, LateContext, TestAction, TestKey));
	AND(AnInputContextIsRemovedFromAPlayer(Data, LateContext));
	AND(ControlMappingsAreRebuiltPreservingState(Data));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));

	// One request this frame opts out of ignoring held keys, so the forced add must not ignore the held key.
	{
		FModifyContextOptions DoNotIgnoreOptions;
		DoNotIgnoreOptions.bIgnoreAllPressedKeysUntilRelease = false;
		Data.Subsystem->RequestRebuildControlMappings(DoNotIgnoreOptions);

		FModifyContextOptions AddOptions;
		AddOptions.bForceImmediately = true;
		Data.Subsystem->AddMappingContext(FInputTestHelper::FindContext(Data, LateContext), 0, AddOptions);
	}
	WHEN(InputIsTicked(Data));
	THEN(HoldingKeyTriggersAction(Data, TestAction));

	// The opt-out lasts for one rebuild only: the next forced add with default options ignores the held key again.
	WHEN(AnInputContextIsRemovedFromAPlayer(Data, LateContext));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	AND(InputIsTicked(Data));
	{
		FModifyContextOptions AddOptions;
		AddOptions.bForceImmediately = true;
		Data.Subsystem->AddMappingContext(FInputTestHelper::FindContext(Data, LateContext), 0, AddOptions);
	}
	THEN(InputContextIsApplied(Data, LateContext));
	WHEN(InputIsTicked(Data));
	THEN(!FInputTestHelper::TestTriggered(Data, TestAction));
	ANDALSO(!FInputTestHelper::TestStarted(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputRebuildClearAllMappingsTest, "Input.Rebuild.ClearAllMappingsRemovesEveryContext", RebuildTestFlags)

bool FInputRebuildClearAllMappingsTest::RunTest(const FString& Parameters)
{
	const FName SecondContext(TEXT("SecondContext"));

	UControllablePlayer& Data =
	GIVEN(RebuildTest_APlayerWithAction(this, EInputActionValueType::Boolean));
	AND(AnInputContextIsAppliedToAPlayer(Data, SecondContext, 5));
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, SecondContext, TestAction2, TestKey2));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	WHEN(Data.Subsystem->ClearAllMappings());
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	THEN(!Data.Subsystem->HasMappingContext(FInputTestHelper::FindContext(Data, TestContext)));
	ANDALSO(!Data.Subsystem->HasMappingContext(FInputTestHelper::FindContext(Data, SecondContext)));
	TestEqual(TEXT("No live mappings remain"), Data.PlayerInput->GetEnhancedActionMappingsView().Num(), 0);

	WHEN(InputIsTicked(Data));
	THEN(PressingKeyTriggersCompleted(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputRebuildClearAllMappingsUnregistersTest, "Input.Rebuild.ClearAllMappingsUnregistersUserSettingsContexts", RebuildKnownBugTestFlags)

bool FInputRebuildClearAllMappingsUnregistersTest::RunTest(const FString& Parameters)
{
	// Known bug: RemoveMappingContext unregisters a context from the user settings when asked to notify them, but
	// ClearAllMappings never does, so the cleared contexts stay registered.
	UWorld* World =
	GIVEN(AnEmptyWorld());
	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	UInputMappingContext* Context = NewObject<UTestInputMappingContext>(Data.Player, TestContext);
	Data.InputContext.Emplace(TestContext, Context);
	{
		FModifyContextOptions Options;
		Options.bNotifyUserSettings = true;
		Data.Subsystem->AddMappingContext(Context, 0, Options);
	}
	TestTrue(TEXT("Adding with bNotifyUserSettings registers the context"), Data.UserSettings->IsMappingContextRegistered(Context));

	WHEN(Data.Subsystem->ClearAllMappings());
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	TestFalse(TEXT("Clearing every context unregisters it as well"), Data.UserSettings->IsMappingContextRegistered(Context));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputRebuildNullActionRowSkippedTest, "Input.Rebuild.NullActionRowIsSkipped", RebuildTestFlags)

bool FInputRebuildNullActionRowSkippedTest::RunTest(const FString& Parameters)
{
	AddExpectedMessagePlain(TEXT("A Key Mapping with a blank action has been added"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

	UWorld* World =
	GIVEN(AnEmptyWorld());
	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	UInputMappingContext* Context =
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));

	// An unset row in an asset has no action.
	AND(Context->MapKey(nullptr, TestKey2));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsActuated(Data, TestKey2));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));
	TestEqual(TEXT("Only the valid row produced a live mapping"), Data.PlayerInput->GetEnhancedActionMappingsView().Num(), 1);

	return true;
}
