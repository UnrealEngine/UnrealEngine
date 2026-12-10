// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnhancedPlayerInput.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputTestFramework.h"
#include "InputTriggers.h"
#include "Misc/AutomationTest.h"

// Edge cases of trigger evaluation: thresholds, trigger combinations, pausing, time dilation, reported times and chords.

constexpr auto TriggerEdgeTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;
constexpr auto TriggerEdgeKnownBugTestFlags = TriggerEdgeTestFlags | InputKnownBugTestFlags;

// Exactly representable, so accumulated hold times land on the thresholds without float drift.
static constexpr float TriggerEdgeTest_Delta = 0.125f;

static UControllablePlayer& TriggerEdgeTest_APlayer(FAutomationTestBase* Test)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	Test->TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	return Data;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerEdgeThresholdInclusiveTest, "Input.Triggers.Edge.ActuationThresholdIsInclusive", TriggerEdgeTestFlags)

bool FInputTriggerEdgeThresholdInclusiveTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(TriggerEdgeTest_APlayer(this));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Axis1D));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, EKeys::Gamepad_LeftX));

	UInputTriggerDown* Down = NewObject<UInputTriggerDown>();
	Down->ActuationThreshold = 0.5f;
	AND(ATriggerIsAppliedToAnActionMapping(Data, Down, TestContext, TestAction, EKeys::Gamepad_LeftX));

	WHEN(AKeyIsActuated(Data, EKeys::Gamepad_LeftX, 0.5f));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	WHEN(AKeyIsActuated(Data, EKeys::Gamepad_LeftX, 0.49f));
	AND(InputIsTicked(Data));
	THEN(!FInputTestHelper::TestTriggered(Data, TestAction));
	ANDALSO(HoldingKeyTriggersCompleted(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerEdgeEitherExplicitTest, "Input.Triggers.Edge.EitherExplicitTriggerFires", TriggerEdgeTestFlags)

bool FInputTriggerEdgeEitherExplicitTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(TriggerEdgeTest_APlayer(this));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));

	UInputTriggerTap* Tap = NewObject<UInputTriggerTap>();
	Tap->TapReleaseTimeThreshold = 0.2f;
	UInputTriggerHold* Hold = NewObject<UInputTriggerHold>();
	Hold->HoldTimeThreshold = 0.5f;
	AND(ATriggerIsAppliedToAnActionMapping(Data, Tap, TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnActionMapping(Data, Hold, TestContext, TestAction, TestKey));

	// A quick tap satisfies the Tap trigger.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, TriggerEdgeTest_Delta));
	THEN(!FInputTestHelper::TestTriggered(Data, TestAction));
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, TriggerEdgeTest_Delta));
	THEN(ReleasingKeyTriggersAction(Data, TestAction));
	WHEN(InputIsTicked(Data, TriggerEdgeTest_Delta));

	// A long hold satisfies the Hold trigger.
	WHEN(AKeyIsActuated(Data, TestKey));
	for (int32 TickIndex = 0; TickIndex < 3; ++TickIndex)
	{
		InputIsTicked(Data, TriggerEdgeTest_Delta);
		TestFalse(*FString::Printf(TEXT("Not triggered while holding, tick %d"), TickIndex + 1), FInputTestHelper::TestTriggered(Data, TestAction));
	}
	WHEN(InputIsTicked(Data, TriggerEdgeTest_Delta));
	THEN(HoldingKeyTriggersAction(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerEdgeActionClampedByMappingTest, "Input.Triggers.Edge.ActionTriggerClampedByMappingTrigger", TriggerEdgeTestFlags)

bool FInputTriggerEdgeActionClampedByMappingTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(TriggerEdgeTest_APlayer(this));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerDown>(), TestAction));

	UInputTriggerHold* Hold = NewObject<UInputTriggerHold>();
	Hold->HoldTimeThreshold = 0.5f;
	AND(ATriggerIsAppliedToAnActionMapping(Data, Hold, TestContext, TestAction, TestKey));

	// The action level Down trigger fires every tick, but cannot raise the action above the mapping's Hold state.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, TriggerEdgeTest_Delta));
	THEN(PressingKeyTriggersStarted(Data, TestAction));
	ANDALSO(!FInputTestHelper::TestTriggered(Data, TestAction));

	WHEN(InputIsTickedRepeatedly(Data, 2, TriggerEdgeTest_Delta));
	THEN(HoldingKeyTriggersOngoing(Data, TestAction));
	ANDALSO(!FInputTestHelper::TestTriggered(Data, TestAction));

	WHEN(InputIsTicked(Data, TriggerEdgeTest_Delta));
	THEN(HoldingKeyTriggersAction(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerEdgePausedTickTest, "Input.Triggers.Edge.PausedTickRespectsTriggerWhenPaused", TriggerEdgeTestFlags)

bool FInputTriggerEdgePausedTickTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(TriggerEdgeTest_APlayer(this));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	UInputAction* PausableAction =
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	PausableAction->bTriggerWhenPaused = true;
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction2, TestKey2));

	// APlayerController::PlayerTick treats a zero delta as a paused game.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsActuated(Data, TestKey2));
	AND(InputIsTicked(Data, 0.f));
	THEN(!FInputTestHelper::TestTriggered(Data, TestAction));
	ANDALSO(PressingKeyTriggersAction(Data, TestAction2));

	WHEN(InputIsTicked(Data, TriggerEdgeTest_Delta));
	THEN(HoldingKeyTriggersAction(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerEdgeHoldTimeDilationTest, "Input.Triggers.Edge.HoldTimeDilation", TriggerEdgeTestFlags)

bool FInputTriggerEdgeHoldTimeDilationTest::RunTest(const FString& Parameters)
{
	// Triggers receive the non-dilated delta (Delta / dilation). bAffectedByTimeDilation scales it back by the dilation.
	UControllablePlayer& Data =
	GIVEN(TriggerEdgeTest_APlayer(this));
	Data.Player->CustomTimeDilation = 0.5f;

	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction2, TestKey2));

	UInputTriggerHold* RealTimeHold = NewObject<UInputTriggerHold>();
	RealTimeHold->HoldTimeThreshold = 1.f;
	RealTimeHold->bAffectedByTimeDilation = false;
	UInputTriggerHold* DilatedHold = NewObject<UInputTriggerHold>();
	DilatedHold->HoldTimeThreshold = 1.f;
	DilatedHold->bAffectedByTimeDilation = true;
	AND(ATriggerIsAppliedToAnActionMapping(Data, RealTimeHold, TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnActionMapping(Data, DilatedHold, TestContext, TestAction2, TestKey2));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsActuated(Data, TestKey2));
	AND(InputIsTickedRepeatedly(Data, 3, TriggerEdgeTest_Delta));
	THEN(!FInputTestHelper::TestTriggered(Data, TestAction));

	WHEN(InputIsTicked(Data, TriggerEdgeTest_Delta));
	THEN(HoldingKeyTriggersAction(Data, TestAction));
	ANDALSO(!FInputTestHelper::TestTriggered(Data, TestAction2));

	WHEN(InputIsTickedRepeatedly(Data, 3, TriggerEdgeTest_Delta));
	THEN(!FInputTestHelper::TestTriggered(Data, TestAction2));

	WHEN(InputIsTicked(Data, TriggerEdgeTest_Delta));
	THEN(HoldingKeyTriggersAction(Data, TestAction2));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerEdgeElapsedTimeTest, "Input.Triggers.Edge.ElapsedAndTriggeredTime", TriggerEdgeTestFlags)

bool FInputTriggerEdgeElapsedTimeTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(TriggerEdgeTest_APlayer(this));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));

	UInputTriggerHold* Hold = NewObject<UInputTriggerHold>();
	Hold->HoldTimeThreshold = 0.25f;
	AND(ATriggerIsAppliedToAnAction(Data, Hold, TestAction));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, TriggerEdgeTest_Delta));
	THEN(PressingKeyTriggersStarted(Data, TestAction));
	TestEqual(TEXT("Started elapsed time"), FInputTestHelper::GetEventElapsedTime(Data, TestAction, ETriggerEvent::Started), 0.125f);

	WHEN(InputIsTickedRepeatedly(Data, 2, TriggerEdgeTest_Delta));
	THEN(HoldingKeyTriggersAction(Data, TestAction));
	TestEqual(TEXT("Elapsed time counts every evaluated tick"), FInputTestHelper::GetEventElapsedTime(Data, TestAction, ETriggerEvent::Triggered), 0.375f);
	TestEqual(TEXT("Triggered time counts only triggered ticks"), FInputTestHelper::GetEventTriggeredTime(Data, TestAction, ETriggerEvent::Triggered), 0.25f);

	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, TriggerEdgeTest_Delta));
	THEN(ReleasingKeyTriggersCompleted(Data, TestAction));
	TestEqual(TEXT("Completed reports the elapsed time of the activation"), FInputTestHelper::GetEventElapsedTime(Data, TestAction, ETriggerEvent::Completed), 0.375f);
	TestEqual(TEXT("Completed reports the triggered time of the activation"), FInputTestHelper::GetEventTriggeredTime(Data, TestAction, ETriggerEvent::Completed), 0.25f);

	// The timers restart for the next activation.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, TriggerEdgeTest_Delta));
	THEN(PressingKeyTriggersStarted(Data, TestAction));
	TestEqual(TEXT("Elapsed time restarts"), FInputTestHelper::GetEventElapsedTime(Data, TestAction, ETriggerEvent::Started), 0.125f);

	return true;
}

static UInputTriggerChordAction* TriggerEdgeTest_MakeChordTrigger(const UInputAction* ChordAction)
{
	UInputTriggerChordAction* Chord = NewObject<UInputTriggerChordAction>();
	Chord->ChordAction = ChordAction;
	return Chord;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerEdgeChordedKeyReleaseTest, "Input.Triggers.Edge.ChordedKeyReleaseUnderHeldChordCompletes", TriggerEdgeKnownBugTestFlags)

bool FInputTriggerEdgeChordedKeyReleaseTest::RunTest(const FString& Parameters)
{
	// Known bug: a mapping whose only trigger is a chord (an implicit trigger) evaluates to Triggered whenever the
	// chord is held, including the tick on which its own key is released. Releasing B while Shift is held fires one
	// extra Triggered (with a false value) before Completed.
	const FName ChordingAction(TEXT("ChordingAction"));
	const FName ChordedAction(TEXT("ChordedAction"));

	UControllablePlayer& Data =
	GIVEN(TriggerEdgeTest_APlayer(this));
	UInputAction* ChordingActionPtr =
	AND(AnInputAction(Data, ChordingAction, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, ChordedAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, ChordingAction, EKeys::LeftShift));
	AND(AnActionIsMappedToAKey(Data, TestContext, ChordedAction, EKeys::B));
	AND(ATriggerIsAppliedToAnActionMapping(Data, TriggerEdgeTest_MakeChordTrigger(ChordingActionPtr), TestContext, ChordedAction, EKeys::B));

	WHEN(AKeyIsActuated(Data, EKeys::LeftShift));
	AND(InputIsTicked(Data));
	AND(AKeyIsActuated(Data, EKeys::B));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, ChordedAction));

	WHEN(AKeyIsReleased(Data, EKeys::B));
	AND(InputIsTicked(Data));
	THEN(ReleasingKeyTriggersCompleted(Data, ChordedAction));
	ANDALSO(!FInputTestHelper::TestTriggered(Data, ChordedAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerEdgeChordCycleTest, "Input.Triggers.Edge.ChordCycleWarnsAndNeitherFires", TriggerEdgeTestFlags)

bool FInputTriggerEdgeChordCycleTest::RunTest(const FString& Parameters)
{
	AddExpectedMessagePlain(TEXT("Chord cycle detected"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

	UControllablePlayer& Data =
	GIVEN(TriggerEdgeTest_APlayer(this));
	UInputAction* FirstAction =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	UInputAction* SecondAction =
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction2, TestKey2));
	AND(ATriggerIsAppliedToAnActionMapping(Data, TriggerEdgeTest_MakeChordTrigger(SecondAction), TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnActionMapping(Data, TriggerEdgeTest_MakeChordTrigger(FirstAction), TestContext, TestAction2, TestKey2));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsActuated(Data, TestKey2));
	AND(InputIsTicked(Data));
	AND(InputIsTicked(Data));
	THEN(!FInputTestHelper::TestTriggered(Data, TestAction));
	ANDALSO(!FInputTestHelper::TestTriggered(Data, TestAction2));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerEdgeHoldAndReleaseLongFrameTest, "Input.Triggers.Edge.HoldAndReleaseIgnoresReleaseFrameTime", TriggerEdgeKnownBugTestFlags)

bool FInputTriggerEdgeHoldAndReleaseLongFrameTest::RunTest(const FString& Parameters)
{
	// Known bug: HoldAndRelease adds the release tick's delta to the held time, so a short press that is released on
	// a long frame (a hitch) satisfies the hold threshold.
	UControllablePlayer& Data =
	GIVEN(TriggerEdgeTest_APlayer(this));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));

	UInputTriggerHoldAndRelease* HoldAndRelease = NewObject<UInputTriggerHoldAndRelease>();
	HoldAndRelease->HoldTimeThreshold = 0.5f;
	AND(ATriggerIsAppliedToAnActionMapping(Data, HoldAndRelease, TestContext, TestAction, TestKey));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, TriggerEdgeTest_Delta));
	AND(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, 0.5f));
	THEN(!FInputTestHelper::TestTriggered(Data, TestAction));

	return true;
}
