// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputTestFramework.h"
#include "Misc/AutomationTest.h"

// Tests focused on individual triggers



constexpr auto BasicTriggerTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;	// TODO: Run as Smoke/Client? No world on RunSmokeTests startup...
constexpr auto DisabledBasicTriggerTestFlags = BasicTriggerTestFlags | EAutomationTestFlags::Disabled;

// Dumping ground for local trigger tests
static UInputTrigger* TestTrigger = nullptr;
static ETriggerState LastTestTriggerState = ETriggerState::None;

// This will be cleared out by GC as soon as it ticks
template<typename T>
T* ATrigger()
{
	return Cast<T>(TestTrigger = NewObject<T>());
}

void TriggerGetsValue(FInputActionValue Value, float DeltaTime = 0.f)
{
	LastTestTriggerState = ETriggerState::None;

	if (TestTrigger)
	{
		// TODO: Provide an EnhancedPlayerInput
		LastTestTriggerState = TestTrigger->UpdateState(nullptr, Value, DeltaTime);
		TestTrigger->LastValue = Value;
	}
}

// Must declare one of these around a subtest to use TriggerStateIs
#define TRIGGER_SUBTEST(DESC) \
	for(FString ScopedSubTestDescription = TEXT(DESC);ScopedSubTestDescription.Len();ScopedSubTestDescription = "")	// Bodge to create a scoped test description. Usage: TRIGGER_SUBTEST("My Test Description") { TestCode... TriggerStateIs(ETriggerState::Triggered); }

// Forced to true to stop multiple errors from the THEN() TestTrueExpr wrapper
#define TriggerStateIs(STATE) \
	(TestEqual(ScopedSubTestDescription, *UEnum::GetValueAsString(TEXT("/Script/EnhancedInput.ETriggerState"), LastTestTriggerState), *UEnum::GetValueAsString(TEXT("/Script/EnhancedInput.ETriggerState"), STATE)) || true)


// ******************************
// Delegate firing (notification) tests for device (FKey) based triggers
// ******************************

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerPressedTest, "Input.Triggers.Pressed", BasicTriggerTestFlags)

bool FInputTriggerPressedTest::RunTest(const FString& Parameters)
{
	TRIGGER_SUBTEST("1 - Instant trigger on press")
	{
		GIVEN(ATrigger<UInputTriggerPressed>());
		WHEN(TriggerGetsValue(true));
		THEN(TriggerStateIs(ETriggerState::Triggered));
	}

	TRIGGER_SUBTEST("2 - Trigger stops on release")
	{
		GIVEN(ATrigger<UInputTriggerPressed>());
		WHEN(TriggerGetsValue(true));
		AND(TriggerGetsValue(false));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	TRIGGER_SUBTEST("3 - Trigger stops on hold")
	{
		GIVEN(ATrigger<UInputTriggerPressed>());
		WHEN(TriggerGetsValue(true));
		AND(TriggerGetsValue(true));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerDownTest, "Input.Triggers.Down", BasicTriggerTestFlags)

bool FInputTriggerDownTest::RunTest(const FString& Parameters)
{
	TRIGGER_SUBTEST("Instant trigger on press")
	{
		GIVEN(ATrigger<UInputTriggerDown>());
		WHEN(TriggerGetsValue(true));
		THEN(TriggerStateIs(ETriggerState::Triggered));
	}

	TRIGGER_SUBTEST("Trigger stops on release")
	{
		GIVEN(ATrigger<UInputTriggerDown>());
		WHEN(TriggerGetsValue(true));
		AND(TriggerGetsValue(false));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	TRIGGER_SUBTEST("Trigger retained on hold")
	{
		GIVEN(ATrigger<UInputTriggerDown>());
		WHEN(TriggerGetsValue(true));
		AND(TriggerGetsValue(true));
		THEN(TriggerStateIs(ETriggerState::Triggered));

		// Then lost on release 
		WHEN(TriggerGetsValue(false));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerReleasedTest, "Input.Triggers.Released", BasicTriggerTestFlags)

bool FInputTriggerReleasedTest::RunTest(const FString& Parameters)
{
	TRIGGER_SUBTEST("No trigger on press")
	{
		GIVEN(ATrigger<UInputTriggerReleased>());
		WHEN(TriggerGetsValue(true));
		THEN(TriggerStateIs(ETriggerState::Ongoing));
	}

	TRIGGER_SUBTEST("No trigger on hold")
	{
		WHEN(TriggerGetsValue(true));
		THEN(TriggerStateIs(ETriggerState::Ongoing));
	}

	TRIGGER_SUBTEST("Trigger on release")
	{
		WHEN(TriggerGetsValue(false));
		THEN(TriggerStateIs(ETriggerState::Triggered));
		// But only once
		WHEN(TriggerGetsValue(false));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	TRIGGER_SUBTEST("No trigger for no input")
	{
		GIVEN(ATrigger<UInputTriggerReleased>());
		WHEN(TriggerGetsValue(false));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	return true;
}

// TODO: Provide a player input pointer to run the Timed Tests
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerHoldTest, "Input.Triggers.Hold", DisabledBasicTriggerTestFlags)

bool FInputTriggerHoldTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;
	const int HoldFrames = 30;	// Half second hold

	TRIGGER_SUBTEST("Release before threshold frame cancels")
	{
		GIVEN(ATrigger<UInputTriggerHold>())->HoldTimeThreshold = FrameTime * HoldFrames;
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Ongoing));
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));
	}


	TRIGGER_SUBTEST("Holding to threshold fires trigger")
	{
		GIVEN(ATrigger<UInputTriggerHold>())->HoldTimeThreshold = FrameTime * HoldFrames;
		WHEN(TriggerGetsValue(true, FrameTime));
		for (int HoldFrame = 1; HoldFrame < HoldFrames - 1; ++HoldFrame)
		{
			AND(TriggerGetsValue(true, FrameTime));
			THEN(TriggerStateIs(ETriggerState::Ongoing));
		}
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Triggered));

		// Continues to fire
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Triggered));

		// Release stops fire
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	TRIGGER_SUBTEST("One shot trigger")
	{
		UInputTriggerHold* Trigger =
		GIVEN(ATrigger<UInputTriggerHold>());
		Trigger->HoldTimeThreshold = FrameTime * HoldFrames;
		Trigger->bIsOneShot = true;
		for (int HoldFrame = 0; HoldFrame < HoldFrames - 1; ++HoldFrame)
		{
			AND(TriggerGetsValue(true, FrameTime));
		}
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Triggered));

		// Stops firing
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	return true;
}

// TODO: Provide a player input pointer to run the Timed Tests
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerHoldAndReleaseTest, "Input.Triggers.HoldAndRelease", DisabledBasicTriggerTestFlags)

bool FInputTriggerHoldAndReleaseTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;
	const int HoldFrames = 30;	// Half second hold

	TRIGGER_SUBTEST("Release before threshold frame does not trigger")
	{
		GIVEN(ATrigger<UInputTriggerHoldAndRelease>())->HoldTimeThreshold = FrameTime * HoldFrames;
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Ongoing));
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	TRIGGER_SUBTEST("Holding to threshold frame triggers")
	{
		// Hold to frame 29, release frame 30

		GIVEN(ATrigger<UInputTriggerHoldAndRelease>())->HoldTimeThreshold = FrameTime * HoldFrames;
		for (int HoldFrame = 0; HoldFrame < HoldFrames - 1; ++HoldFrame)
		{
			WHEN(TriggerGetsValue(true, FrameTime));
			THEN(TriggerStateIs(ETriggerState::Ongoing));
		}
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Triggered));

		// Ticking a further frame resets the trigger
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));
	}


	TRIGGER_SUBTEST("Holding beyond threshold frame triggers")
	{
		// Hold to frame 30, release frame 31.

		GIVEN(ATrigger<UInputTriggerHoldAndRelease>())->HoldTimeThreshold = FrameTime * HoldFrames;
		for (int HoldFrame = 0; HoldFrame < HoldFrames; ++HoldFrame)
		{
			WHEN(TriggerGetsValue(true, FrameTime));
			THEN(TriggerStateIs(ETriggerState::Ongoing));
		}
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Triggered));

		// Ticking a further frame resets the trigger
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	return true;
}

// TODO: Provide a player input pointer to run the Timed Tests
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerTapTest, "Input.Triggers.Tap", DisabledBasicTriggerTestFlags)

bool FInputTriggerTapTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;
	const int MaxTapFrames = 10;

	TRIGGER_SUBTEST("Releasing on first frame fires trigger")
	{
		GIVEN(ATrigger<UInputTriggerTap>()->TapReleaseTimeThreshold = FrameTime * MaxTapFrames);

		// Pressing
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Ongoing));

		// Releasing immediately
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Triggered));

		// Ticking a further frame resets the trigger
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	TRIGGER_SUBTEST("Releasing on final frame fires trigger")
	{
		// Hold to frame 9, release on frame 10 = trigger.

		GIVEN(ATrigger<UInputTriggerTap>()->TapReleaseTimeThreshold = FrameTime * MaxTapFrames);
		// Holding until last trigger frame
		for (int HoldFrame = 0; HoldFrame < MaxTapFrames - 1; ++HoldFrame)
		{
			WHEN(TriggerGetsValue(true, FrameTime));
			THEN(TriggerStateIs(ETriggerState::Ongoing));
		}
		// Releasing
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Triggered));

		// Ticking a further frame resets the trigger
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	TRIGGER_SUBTEST("Holding beyond final frame cancels trigger")
	{
		//Hold to frame 9, canceled on frame 10 as still actuated.

		GIVEN(ATrigger<UInputTriggerTap>()->TapReleaseTimeThreshold = FrameTime * MaxTapFrames);
		// Holding until last trigger frame
		for (int HoldFrame = 0; HoldFrame < MaxTapFrames - 1; ++HoldFrame)
		{
			WHEN(TriggerGetsValue(true, FrameTime));
			THEN(TriggerStateIs(ETriggerState::Ongoing));
		}
		// Holding past threshold
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));

		// Doesn't transition back to Ongoing
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));

		// Releasing doesn't trigger
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	TRIGGER_SUBTEST("Releasing immediately after final frame doesn't tick")
	{
		//Hold to frame 10, release frame 11.

		GIVEN(ATrigger<UInputTriggerTap>()->TapReleaseTimeThreshold = FrameTime * MaxTapFrames);
		// Holding until last trigger frame
		for (int HoldFrame = 0; HoldFrame < MaxTapFrames - 1 ; ++HoldFrame)
		{
			WHEN(TriggerGetsValue(true, FrameTime));
			THEN(TriggerStateIs(ETriggerState::Ongoing));
		}

		// Holding past threshold
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));

		// Releasing doesn't trigger
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));
	}

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerChordsMultiContextTest, "Input.Triggers.Chords.MultiContext", BasicTriggerTestFlags)

bool FInputTriggerChordsMultiContextTest::RunTest(const FString& Parameters)
{
	// Test chords work when the chord action is in a higher priority context
	FKey ChordKey = TestKey2;
	FName BaseAction = TEXT("BaseAction");				// Base action
	FName ChordedAction = TEXT("ChordedAction");			// Chord triggered action
	FName ChordingAction = TEXT("ChordingAction");		// Chording action driving special case e.g. ShiftDown/AcrobaticModifier

	UWorld* World =
	GIVEN(AnEmptyWorld());

	// Initialise
	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	FName BaseContext = TEXT("BaseContext"), ChordContext = TEXT("ChordContext");
	AND(AnInputContextIsAppliedToAPlayer(Data, BaseContext, 1));
	AND(AnInputContextIsAppliedToAPlayer(Data, ChordContext, 100));

	// Set up action
	AND(AnInputAction(Data, BaseAction, EInputActionValueType::Axis1D));
	AND(AnInputAction(Data, ChordedAction, EInputActionValueType::Axis1D));

	// Set up the chording action (modifier key action)
	AND(UInputAction * ChordingActionPtr = AnInputAction(Data, ChordingAction, EInputActionValueType::Boolean));

	// Bind the chording modifier in the high priority context
	AND(AnActionIsMappedToAKey(Data, ChordContext, ChordingAction, ChordKey));

	// Bind the action to the same key in both contexts
	AND(AnActionIsMappedToAKey(Data, BaseContext, BaseAction, TestAxis));
	AND(AnActionIsMappedToAKey(Data, ChordContext, ChordedAction, TestAxis));

	// But the chorded version inverts the result
	AND(AModifierIsAppliedToAnActionMapping(Data, NewObject<UInputModifierNegate>(), ChordContext, ChordedAction, TestAxis));

	// Apply a chord action trigger to the chorded mapping
	UInputTriggerChordAction* Trigger = NewObject<UInputTriggerChordAction>();
	Trigger->ChordAction = ChordingActionPtr;
	AND(ATriggerIsAppliedToAnActionMapping(Data, Trigger, ChordContext, ChordedAction, TestAxis));


	TRIGGER_SUBTEST("With chord key pressed neither main action triggers, but chording action does")
	{
		WHEN(AKeyIsActuated(Data, ChordKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyDoesNotTrigger(Data, BaseAction));
		ANDALSO(PressingKeyDoesNotTrigger(Data, ChordedAction));
		ANDALSO(PressingKeyTriggersAction(Data, ChordingAction));
	}

	const float AxisValue = 0.5f;

	TRIGGER_SUBTEST("Switching to test key the action supplies the unmodified value")
	{
		WHEN(AKeyIsReleased(Data, ChordKey));
		AND(AKeyIsActuated(Data, TestAxis, AxisValue));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, BaseAction));
		ANDALSO(ReleasingKeyTriggersCompleted(Data, ChordingAction));
		AND(TestEqual(TEXT("BaseAction"), FInputTestHelper::GetTriggered<float>(Data, BaseAction), AxisValue));
	}

	TRIGGER_SUBTEST("Depressing chord key triggers chorded action modified value")
	{
		WHEN(AKeyIsActuated(Data, ChordKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ChordedAction));
		ANDALSO(ReleasingKeyTriggersCompleted(Data, BaseAction));
		AND(TestEqual(TEXT("BaseAction"), FInputTestHelper::GetTriggered<float>(Data, ChordedAction), -AxisValue));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerChordsSingleContextTest, "Input.Triggers.Chords.SingleContext", BasicTriggerTestFlags)

bool FInputTriggerChordsSingleContextTest::RunTest(const FString& Parameters)
{
	// Test chords work when all base, chorded, and chording actions are in the same context (they are processed in the correct order)
	FKey ChordKey = TestKey2;
	FName BaseAction = TEXT("BaseAction");				// Base action
	FName ChordedAction = TEXT("ChordedAction");			// Chord triggered action
	FName ChordingAction = TEXT("ChordingAction");		// Chording action driving special case e.g. ShiftDown/AcrobaticModifier

	UWorld* World =
		GIVEN(AnEmptyWorld());

	// Initialise
	UControllablePlayer& Data =
		AND(AControllablePlayer(World));

	FName SingleContext = TEXT("Context");
	AND(AnInputContextIsAppliedToAPlayer(Data, SingleContext, 1));

	// Set up action
	AND(AnInputAction(Data, BaseAction, EInputActionValueType::Axis1D));
	AND(AnInputAction(Data, ChordedAction, EInputActionValueType::Axis1D));

	// Set up the chording action (modifier key action)
	AND(UInputAction * ChordingActionPtr = AnInputAction(Data, ChordingAction, EInputActionValueType::Boolean));

	// Bind the chording modifier
	AND(AnActionIsMappedToAKey(Data, SingleContext, ChordingAction, ChordKey));

	// Bind the actions to the same key
	AND(AnActionIsMappedToAKey(Data, SingleContext, BaseAction, TestAxis));
	AND(AnActionIsMappedToAKey(Data, SingleContext, ChordedAction, TestAxis));

	// But the chorded version inverts the result
	AND(AModifierIsAppliedToAnActionMapping(Data, NewObject<UInputModifierNegate>(), SingleContext, ChordedAction, TestAxis));

	// Apply a chord action trigger to the chorded mapping
	UInputTriggerChordAction* Trigger = NewObject<UInputTriggerChordAction>();
	Trigger->ChordAction = ChordingActionPtr;
	AND(ATriggerIsAppliedToAnActionMapping(Data, Trigger, SingleContext, ChordedAction, TestAxis));


	TRIGGER_SUBTEST("With chord key pressed neither main action triggers, but chording action does")
	{
		WHEN(AKeyIsActuated(Data, ChordKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyDoesNotTrigger(Data, BaseAction));
		ANDALSO(PressingKeyDoesNotTrigger(Data, ChordedAction));
		ANDALSO(PressingKeyTriggersAction(Data, ChordingAction));
	}

	const float AxisValue = 0.5f;

	TRIGGER_SUBTEST("Switching to test key the action supplies the unmodified value")
	{
		WHEN(AKeyIsReleased(Data, ChordKey));
		AND(AKeyIsActuated(Data, TestAxis, AxisValue));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, BaseAction));
		ANDALSO(ReleasingKeyTriggersCompleted(Data, ChordingAction));
		AND(TestEqual(TEXT("BaseAction"), FInputTestHelper::GetTriggered<float>(Data, BaseAction), AxisValue));
	}

	TRIGGER_SUBTEST("Depressing chord key triggers chorded action modified value")
	{
		WHEN(AKeyIsActuated(Data, ChordKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ChordedAction));
		ANDALSO(ReleasingKeyTriggersCompleted(Data, BaseAction));
		AND(TestEqual(TEXT("BaseAction"), FInputTestHelper::GetTriggered<float>(Data, ChordedAction), -AxisValue));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerChordsPressedTriggersTest, "Input.Triggers.Chords.WithPressedTriggers", BasicTriggerTestFlags)

bool FInputTriggerChordsPressedTriggersTest::RunTest(const FString& Parameters)
{
	// Test chord behavior with pressed triggers
	// Expected: Main key trigger state should be retained by both base and chorded action, across any chord key state transitions.
	// Pressing or releasing the chord key shouldn't cause any action to trigger by itself (Note: triggering would continue to occur for a down trigger).

	FKey ChordKey = TestKey2;
	FName BaseAction = TEXT("BaseAction");				// Base action
	FName ChordedAction = TEXT("ChordedAction");			// Chord triggered action
	FName ChordingAction = TEXT("ChordingAction");		// Chording action driving special case e.g. ShiftDown/AcrobaticModifier

	UWorld* World =
		GIVEN(AnEmptyWorld());

	// Initialise
	UControllablePlayer& Data =
		AND(AControllablePlayer(World));

	FName BaseContext = TEXT("BaseContext"), ChordContext = TEXT("ChordContext");
	AND(AnInputContextIsAppliedToAPlayer(Data, BaseContext, 1));
	AND(AnInputContextIsAppliedToAPlayer(Data, ChordContext, 100));

	// Set up action
	AND(AnInputAction(Data, BaseAction, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, ChordedAction, EInputActionValueType::Boolean));

	// Set up the chording action (modifier key action)
	AND(UInputAction * ChordingActionPtr = AnInputAction(Data, ChordingAction, EInputActionValueType::Boolean));

	// Bind the chording modifier in the high priority context
	AND(AnActionIsMappedToAKey(Data, ChordContext, ChordingAction, ChordKey));

	// Bind the actions to the same key in both contexts
	AND(AnActionIsMappedToAKey(Data, BaseContext, BaseAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, ChordContext, ChordedAction, TestKey));

	// Apply pressed triggers to both actions
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerPressed>(), BaseAction));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerPressed>(), ChordedAction));

	// Apply a chord action trigger to the chorded mapping
	UInputTriggerChordAction* Trigger = NewObject<UInputTriggerChordAction>();
	Trigger->ChordAction = ChordingActionPtr;
	AND(ATriggerIsAppliedToAnAction(Data, Trigger, ChordedAction));

	TRIGGER_SUBTEST("Pressing key triggers base action")
	{
		WHEN(AKeyIsActuated(Data, TestKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, BaseAction));
		ANDALSO(PressingKeyDoesNotTrigger(Data, ChordedAction));
	}

	TRIGGER_SUBTEST("Pressing chord key does not trigger chorded action, but stops base")
	{
		WHEN(AKeyIsActuated(Data, ChordKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersStarted(Data, ChordedAction));	// Begins tracking trigger...	// TODO: Started -> Permanent Ongoing. The implicit chord action is true, but explict Pressed blocks. Make chord action a 4th type? ImplicitBlocker?
		THEN(!PressingKeyTriggersAction(Data, ChordedAction));	// but does not fire
		ANDALSO(PressingKeyTriggersCompleted(Data, BaseAction));
	}

	// Release main key
	AKeyIsReleased(Data, TestKey);
	InputIsTicked(Data);

	TRIGGER_SUBTEST("Pressing key again triggers chorded action only")
	{
		WHEN(AKeyIsActuated(Data, TestKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ChordedAction));
		ANDALSO(PressingKeyDoesNotTrigger(Data, BaseAction));
	}

	TRIGGER_SUBTEST("Releasing chord key stops chorded action but does not trigger base action")
	{
		WHEN(AKeyIsReleased(Data, ChordKey));
		AND(InputIsTicked(Data));
		THEN(ReleasingKeyTriggersCompleted(Data, ChordedAction));
		ANDALSO(ReleasingKeyDoesNotTrigger(Data, BaseAction));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerChordsMultiMappingTest, "Input.Triggers.Chords.MultiMapping", BasicTriggerTestFlags)

bool FInputTriggerChordsMultiMappingTest::RunTest(const FString& Parameters)
{
	// Regression test for UE-305754: when an Input Action has multiple mappings in the
	// same IMC, a sibling mapping without triggers must not bleed its state into a
	// mapping that carries an IMC-level chord trigger. Before the fix, the sibling's
	// empty TriggerStateTracker could win the per-action FMath::Max merge (state tied
	// at None, but bEvaluatedTriggers not compared), and its bMappingTriggerApplied=false
	// was unconditionally written to the action-level tracker after the merge. That
	// dropped the chord block and let the action-level Pressed trigger fire on the
	// chorded key alone.

	FName BaseAction = TEXT("BaseAction");
	FName ChordingAction = TEXT("ChordingAction");

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	FName Context = TEXT("Context");
	AND(AnInputContextIsAppliedToAPlayer(Data, Context, 1));

	AND(AnInputAction(Data, BaseAction, EInputActionValueType::Boolean));
	AND(UInputAction* ChordingActionPtr = AnInputAction(Data, ChordingAction, EInputActionValueType::Boolean));

	// Chord key
	AND(AnActionIsMappedToAKey(Data, Context, ChordingAction, TestKey2));

	// Two mappings for BaseAction: TestKey is chord-gated, TestKey3 is the "bleed" sibling with no IMC triggers.
	// Order matters for the repro — the unchorded sibling must be processed after the chorded mapping.
	AND(AnActionIsMappedToAKey(Data, Context, BaseAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, Context, BaseAction, TestKey3));

	// Action-level Pressed trigger on BaseAction (the thing that incorrectly fires with the bug)
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerPressed>(), BaseAction));

	// IMC-level chord trigger, applied only to the TestKey mapping
	UInputTriggerChordAction* ChordTrigger = NewObject<UInputTriggerChordAction>();
	ChordTrigger->ChordAction = ChordingActionPtr;
	AND(ATriggerIsAppliedToAnActionMapping(Data, ChordTrigger, Context, BaseAction, TestKey));

	TRIGGER_SUBTEST("Pressing chorded key alone does not fire the action (sibling mapping must not drop the chord block)")
	{
		WHEN(AKeyIsActuated(Data, TestKey));
		AND(InputIsTicked(Data));
		THEN(!PressingKeyTriggersAction(Data, BaseAction));
	}

	AKeyIsReleased(Data, TestKey);
	InputIsTicked(Data);

	TRIGGER_SUBTEST("Chord key + chorded key fires the action")
	{
		WHEN(AKeyIsActuated(Data, TestKey2));
		AND(AKeyIsActuated(Data, TestKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, BaseAction));
	}

	AKeyIsReleased(Data, TestKey);
	AKeyIsReleased(Data, TestKey2);
	InputIsTicked(Data);

	TRIGGER_SUBTEST("Pressing the unchorded sibling key still triggers the action")
	{
		WHEN(AKeyIsActuated(Data, TestKey3));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, BaseAction));
	}

	return true;
}

// A chord trigger must work when the action it references lives in a *different* IMC than
// the chorded action's own IMC, regardless of which IMC has the higher priority.
//
// ReorderMappings() promotes chording mappings ahead of chorded mappings within a single IMC,
// but across IMCs the merged order in EnhancedActionMappings is purely by IMC priority. When
// the chording action lives in a lower-priority IMC than the chorded action, the chorded
// action's mapping is processed first each tick; its chord trigger reads the chording action's
// TriggerStateTracker before that action has been evaluated this tick, sees ETriggerState::None
// (the tracker was reset at the end of the previous tick), and the chord never fires even while
// both keys are held. UEnhancedPlayerInput::FinalizeMappingOrder() runs after all IMCs are
// merged to stably partition chording-action mappings to the front, fixing this case.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerChordsCrossContextLowerPriorityTest, "Input.Triggers.Chords.CrossContextLowerPriority", BasicTriggerTestFlags)

bool FInputTriggerChordsCrossContextLowerPriorityTest::RunTest(const FString& Parameters)
{
	FName ChordingContext = TEXT("ChordingContext");
	FName ChordedContext = TEXT("ChordedContext");
	FName ChordingAction = TEXT("ChordingAction");
	FName ChordedAction = TEXT("ChordedAction");

	FKey ChordingKey = TestKey2;	// Lives in ChordingContext (the lower-priority IMC).
	FKey ChordedKey = TestKey;		// Lives in ChordedContext (the higher-priority IMC).

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	// ChordingContext holds the chording action and is the LOWER-priority IMC.
	// ChordedContext holds the chorded action (with the chord trigger) and is HIGHER priority.
	AND(AnInputContextIsAppliedToAPlayer(Data, ChordingContext, 1));
	AND(AnInputContextIsAppliedToAPlayer(Data, ChordedContext, 100));

	AND(UInputAction* ChordingActionPtr = AnInputAction(Data, ChordingAction, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, ChordedAction, EInputActionValueType::Boolean));

	// Chording action is mapped only in the lower-priority IMC.
	AND(AnActionIsMappedToAKey(Data, ChordingContext, ChordingAction, ChordingKey));

	// Chorded action is mapped only in the higher-priority IMC with a chord trigger
	// referencing the chording action (which lives in the other IMC).
	AND(AnActionIsMappedToAKey(Data, ChordedContext, ChordedAction, ChordedKey));

	UInputTriggerChordAction* ChordTrigger = NewObject<UInputTriggerChordAction>();
	ChordTrigger->ChordAction = ChordingActionPtr;
	AND(ATriggerIsAppliedToAnActionMapping(Data, ChordTrigger, ChordedContext, ChordedAction, ChordedKey));

	TRIGGER_SUBTEST("Pressing the chording key alone triggers the chording action but not the chorded one")
	{
		WHEN(AKeyIsActuated(Data, ChordingKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ChordingAction));
		ANDALSO(!PressingKeyTriggersAction(Data, ChordedAction));
	}

	AKeyIsReleased(Data, ChordingKey);
	InputIsTicked(Data);

	TRIGGER_SUBTEST("Pressing the chorded key alone does not trigger the chorded action (chord blocks)")
	{
		WHEN(AKeyIsActuated(Data, ChordedKey));
		AND(InputIsTicked(Data));
		THEN(!PressingKeyTriggersAction(Data, ChordedAction));
		ANDALSO(!PressingKeyTriggersAction(Data, ChordingAction));
	}

	AKeyIsReleased(Data, ChordedKey);
	InputIsTicked(Data);

	TRIGGER_SUBTEST("Holding chording key first, then pressing chorded key, triggers the chorded action")
	{
		// Establish the chording action as triggered on a prior tick so the chord trigger has
		// a definitively known "currently triggered" chording state to read this tick.
		WHEN(AKeyIsActuated(Data, ChordingKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ChordingAction));

		// Now actuate the chorded key while the chording key is still held.
		WHEN(AKeyIsActuated(Data, ChordedKey));
		AND(InputIsTicked(Data));
		// Without FinalizeMappingOrder, ChordedContext is higher priority so its mappings come
		// first in EnhancedActionMappings; the chord trigger would read the chording action's
		// TriggerStateTracker before that action has been processed this tick (the tracker was
		// reset at the end of the previous tick) and the chord would fail to fire. The fix
		// reorders chording-action mappings to the front so the chord sees an up-to-date state.
		THEN(PressingKeyTriggersAction(Data, ChordedAction));
	}

	AKeyIsReleased(Data, ChordedKey);
	AKeyIsReleased(Data, ChordingKey);
	InputIsTicked(Data);

	TRIGGER_SUBTEST("Holding chorded key first, then pressing chording key, triggers the chorded action")
	{
		// Reverse press order: chorded key down first, then chording key.
		WHEN(AKeyIsActuated(Data, ChordedKey));
		AND(InputIsTicked(Data));
		THEN(!PressingKeyTriggersAction(Data, ChordedAction));

		WHEN(AKeyIsActuated(Data, ChordingKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ChordedAction));
	}

	return true;
}

// Sanity-check companion: the same cross-IMC chord setup but with the chording action's
// IMC at *higher* priority than the chorded action's IMC. In this ordering the chording
// action's mapping is naturally processed first each tick (even without FinalizeMappingOrder),
// so the chord trigger reads an up-to-date TriggerStateTracker and fires correctly.
//
// Note: when the chord fires, the chording action's delegate is intentionally suppressed by
// UE::Input::ShouldOnlyTriggerLastActionInChord (EnhancedPlayerInput.cpp:828-843). So we do
// NOT assert that the chording action's Triggered event fires on the chord-firing tick.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerChordsCrossContextHigherPriorityTest, "Input.Triggers.Chords.CrossContextHigherPriority", BasicTriggerTestFlags)

bool FInputTriggerChordsCrossContextHigherPriorityTest::RunTest(const FString& Parameters)
{
	FName ChordingContext = TEXT("ChordingContext");
	FName ChordedContext = TEXT("ChordedContext");
	FName ChordingAction = TEXT("ChordingAction");
	FName ChordedAction = TEXT("ChordedAction");

	FKey ChordingKey = TestKey2;
	FKey ChordedKey = TestKey;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	// ChordingContext is now the *higher*-priority context — the inverse of the bug scenario.
	AND(AnInputContextIsAppliedToAPlayer(Data, ChordingContext, 100));
	AND(AnInputContextIsAppliedToAPlayer(Data, ChordedContext, 1));

	AND(UInputAction* ChordingActionPtr = AnInputAction(Data, ChordingAction, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, ChordedAction, EInputActionValueType::Boolean));

	AND(AnActionIsMappedToAKey(Data, ChordingContext, ChordingAction, ChordingKey));
	AND(AnActionIsMappedToAKey(Data, ChordedContext, ChordedAction, ChordedKey));

	UInputTriggerChordAction* ChordTrigger = NewObject<UInputTriggerChordAction>();
	ChordTrigger->ChordAction = ChordingActionPtr;
	AND(ATriggerIsAppliedToAnActionMapping(Data, ChordTrigger, ChordedContext, ChordedAction, ChordedKey));

	TRIGGER_SUBTEST("Holding chording key first, then pressing chorded key, triggers the chorded action")
	{
		WHEN(AKeyIsActuated(Data, ChordingKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ChordingAction));

		WHEN(AKeyIsActuated(Data, ChordedKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ChordedAction));
	}

	return true;
}

// Transitive chord chain within a single IMC: action B's chord references action A, and action C's chord
// references action B. For B's chord to fire correctly when both A's and B's keys are held, A must be
// evaluated before B in the per-tick loop. Likewise C must be evaluated after B.
//
// Per-IMC ReorderMappings only performs a flat partition (chord-targets first, others second). It does
// not order chord-targets among themselves, so adding C's chord trigger pulls B into the "chord-targets"
// bucket alongside A — and B can end up ahead of A in the per-IMC output. B's chord then reads A's
// TriggerStateTracker before A has been processed this tick, sees None, and B never fires (even though
// A's own key is held). FinalizeMappingOrder fixes this with a global topological sort over the chord
// dependency graph captured in DependentChordActions.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerChordsTransitiveChainTest, "Input.Triggers.Chords.TransitiveChain", BasicTriggerTestFlags)

bool FInputTriggerChordsTransitiveChainTest::RunTest(const FString& Parameters)
{
	FName Context = TEXT("Context");
	FName ActionA = TEXT("ActionA");	// Base chord target, no chord trigger of its own.
	FName ActionB = TEXT("ActionB");	// Chord trigger references ActionA. Also a chord target for ActionC.
	FName ActionC = TEXT("ActionC");	// Chord trigger references ActionB. Outermost action in the chain.

	FKey KeyA = TestKey;
	FKey KeyB = TestKey2;
	FKey KeyC = TestKey3;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	AND(AnInputContextIsAppliedToAPlayer(Data, Context, 1));

	AND(UInputAction* ActionAPtr = AnInputAction(Data, ActionA, EInputActionValueType::Boolean));
	AND(UInputAction* ActionBPtr = AnInputAction(Data, ActionB, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, ActionC, EInputActionValueType::Boolean));

	// Map all three actions to distinct keys in the same context. Declaration order is intentional —
	// ActionA mapped first, then ActionB (which chords on A), then ActionC (which chords on B). Per-IMC
	// ReorderMappings will pull ActionB and ActionA forward together because both are chord-targets after
	// ActionC is added; without the topological pass, ActionB can end up before ActionA in the merged list.
	AND(AnActionIsMappedToAKey(Data, Context, ActionA, KeyA));
	AND(AnActionIsMappedToAKey(Data, Context, ActionB, KeyB));
	AND(AnActionIsMappedToAKey(Data, Context, ActionC, KeyC));

	UInputTriggerChordAction* ChordOnA = NewObject<UInputTriggerChordAction>();
	ChordOnA->ChordAction = ActionAPtr;
	AND(ATriggerIsAppliedToAnActionMapping(Data, ChordOnA, Context, ActionB, KeyB));

	UInputTriggerChordAction* ChordOnB = NewObject<UInputTriggerChordAction>();
	ChordOnB->ChordAction = ActionBPtr;
	AND(ATriggerIsAppliedToAnActionMapping(Data, ChordOnB, Context, ActionC, KeyC));

	TRIGGER_SUBTEST("Pressing KeyA alone triggers only ActionA")
	{
		WHEN(AKeyIsActuated(Data, KeyA));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ActionA));
		ANDALSO(!PressingKeyTriggersAction(Data, ActionB));
		ANDALSO(!PressingKeyTriggersAction(Data, ActionC));
	}

	TRIGGER_SUBTEST("Holding KeyA + KeyB triggers ActionB — regression repro for the transitive-chain bug")
	{
		// KeyA still held from the previous subtest.
		WHEN(AKeyIsActuated(Data, KeyB));
		AND(InputIsTicked(Data));
		// Before the fix: ActionB's mapping was processed before ActionA's because both ended up in the
		// chord-target bucket and ActionB appeared first; ActionB's chord then read ActionA's tracker as
		// None and ActionB never fired. With FinalizeMappingOrder's topological sort, ActionA's mapping is
		// guaranteed to be processed first and ActionB's chord reads ActionA = Triggered.
		THEN(PressingKeyTriggersAction(Data, ActionB));
		ANDALSO(!PressingKeyTriggersAction(Data, ActionC));
	}

	TRIGGER_SUBTEST("Holding KeyA + KeyB + KeyC triggers ActionC — full chain satisfied")
	{
		// KeyA and KeyB still held.
		WHEN(AKeyIsActuated(Data, KeyC));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ActionC));
	}

	return true;
}

// When two unrelated chord chains share a key, InjectChordBlockers synthesizes a UInputTriggerChordBlocker
// on the lower-priority mapping pointing at the higher-priority mapping's action. The blocker reads that
// action's TriggerStateTracker the same way an authored UInputTriggerChordAction does, so the blocked
// mapping's action effectively depends on the chord action being processed first in the per-tick loop.
//
// FinalizeMappingOrder's topological sort only sees the dependencies recorded in DependentChordActions,
// which is populated by ReorderMappings from the authored chord triggers. The blocker is added afterwards,
// so its implicit dependency is invisible to the sort. When the two chord chains share no actions in
// common, the sort is free to place the blocked mapping before the chord action's mapping; the blocker
// then reads the chord action's post-reset (None) state, fails to block, and both mappings fire on the
// same tick. This test pins the bug repro and verifies the fix in InjectChordBlockers records the
// blocker's dependency in DependentChordActions before FinalizeMappingOrder runs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerChordBlockerHonoredAcrossUnrelatedChainsTest, "Input.Triggers.Chords.ChordBlockerHonoredAcrossUnrelatedChains", BasicTriggerTestFlags)

bool FInputTriggerChordBlockerHonoredAcrossUnrelatedChainsTest::RunTest(const FString& Parameters)
{
	FName TopContext = TEXT("TopContext");
	FName BottomContext = TEXT("BottomContext");
	FName ActionA = TEXT("ActionA");			// Higher-priority chorded mapping on shared key.
	FName ActionX = TEXT("ActionX");			// Lower-priority chorded mapping on the same shared key.
	FName ActionTargetA = TEXT("ActionTargetA");	// ActionA's chord trigger references this action.
	FName ActionTargetX = TEXT("ActionTargetX");	// ActionX's chord trigger references this action.

	FKey KeyShared = TestKey;
	FKey KeyTargetA = TestKey2;
	FKey KeyTargetX = TestKey3;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	// TopContext is higher priority; its mapping for KeyShared is the chord whose action the blocker
	// will reference. BottomContext owns the lower-priority KeyShared mapping that gets the blocker.
	AND(AnInputContextIsAppliedToAPlayer(Data, TopContext, 100));
	AND(AnInputContextIsAppliedToAPlayer(Data, BottomContext, 1));

	AND(UInputAction* ActionTargetAPtr = AnInputAction(Data, ActionTargetA, EInputActionValueType::Boolean));
	AND(UInputAction* ActionTargetXPtr = AnInputAction(Data, ActionTargetX, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, ActionA, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, ActionX, EInputActionValueType::Boolean));

	AND(AnActionIsMappedToAKey(Data, TopContext, ActionA, KeyShared));
	AND(AnActionIsMappedToAKey(Data, BottomContext, ActionX, KeyShared));
	AND(AnActionIsMappedToAKey(Data, BottomContext, ActionTargetA, KeyTargetA));
	AND(AnActionIsMappedToAKey(Data, BottomContext, ActionTargetX, KeyTargetX));

	UInputTriggerChordAction* ChordOnTargetA = NewObject<UInputTriggerChordAction>();
	ChordOnTargetA->ChordAction = ActionTargetAPtr;
	AND(ATriggerIsAppliedToAnActionMapping(Data, ChordOnTargetA, TopContext, ActionA, KeyShared));

	UInputTriggerChordAction* ChordOnTargetX = NewObject<UInputTriggerChordAction>();
	ChordOnTargetX->ChordAction = ActionTargetXPtr;
	AND(ATriggerIsAppliedToAnActionMapping(Data, ChordOnTargetX, BottomContext, ActionX, KeyShared));

	TRIGGER_SUBTEST("KeyShared alone fires neither chorded action")
	{
		WHEN(AKeyIsActuated(Data, KeyShared));
		AND(InputIsTicked(Data));
		THEN(!PressingKeyTriggersAction(Data, ActionA));
		ANDALSO(!PressingKeyTriggersAction(Data, ActionX));
	}

	AKeyIsReleased(Data, KeyShared);
	InputIsTicked(Data);

	TRIGGER_SUBTEST("KeyShared + KeyTargetA fires ActionA only")
	{
		WHEN(AKeyIsActuated(Data, KeyTargetA));
		AND(AKeyIsActuated(Data, KeyShared));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ActionA));
		ANDALSO(!PressingKeyTriggersAction(Data, ActionX));
	}

	AKeyIsReleased(Data, KeyShared);
	AKeyIsReleased(Data, KeyTargetA);
	InputIsTicked(Data);

	TRIGGER_SUBTEST("KeyShared + KeyTargetX fires ActionX only")
	{
		WHEN(AKeyIsActuated(Data, KeyTargetX));
		AND(AKeyIsActuated(Data, KeyShared));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ActionX));
		ANDALSO(!PressingKeyTriggersAction(Data, ActionA));
	}

	AKeyIsReleased(Data, KeyShared);
	AKeyIsReleased(Data, KeyTargetX);
	InputIsTicked(Data);

	TRIGGER_SUBTEST("KeyShared + both chord targets fires only the higher-priority chord; blocker suppresses ActionX")
	{
		// Both chord triggers are satisfied this tick. ActionA owns the higher-priority KeyShared mapping,
		// so the blocker on ActionX's mapping (ChordAction = ActionA) should fire and suppress ActionX.
		//
		// Pre-fix: FinalizeMappingOrder could place ActionX's mapping before ActionA's because the
		// blocker's dependency wasn't in DependentChordActions; the blocker would read ActionA's stale
		// post-reset tracker as None, return false from IsBlocking, and ActionX would fire alongside
		// ActionA. Post-fix: ActionA's mapping is guaranteed to sort before ActionX's because the edge
		// {ActionX -> ActionA} is recorded by InjectChordBlockers, and the blocker observes ActionA's
		// up-to-date Triggered state.
		WHEN(AKeyIsActuated(Data, KeyTargetA));
		AND(AKeyIsActuated(Data, KeyTargetX));
		AND(AKeyIsActuated(Data, KeyShared));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ActionA));
		ANDALSO(!PressingKeyTriggersAction(Data, ActionX));
	}

	return true;
}

// Companion to ChordBlockerHonoredAcrossUnrelatedChains. InjectChordBlockers records a
// {Source = blocked action, Dependant = chord action} entry in DependentChordActions so the topological
// sort in FinalizeMappingOrder evaluates the chord action's mapping before the blocked mapping. That entry
// is for ORDERING ONLY. Its direction is inverted relative to an authored chord, so it must be excluded from
// the post-tick "only trigger last action in chord" delegate suppression (gated by
// UE::Input::ShouldOnlyTriggerLastActionInChord, which is ON by default). If it leaks into that suppression,
// the chord action's delegate is cancelled on any tick where the blocked action also triggered — and the
// blocked action can trigger independently when it is additionally mapped to a key that carries no blocker.
//
// This test pins that regression: ActionA (a chord on the shared key) and ActionX (blocked on the shared key
// but ALSO mapped to an unblocked key) both trigger on the same tick. ActionA's delegate must still fire.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerChordBlockerDoesNotSuppressChordDelegateTest, "Input.Triggers.Chords.ChordBlockerDoesNotSuppressChordActionDelegate", BasicTriggerTestFlags)

bool FInputTriggerChordBlockerDoesNotSuppressChordDelegateTest::RunTest(const FString& Parameters)
{
	FName TopContext = TEXT("TopContext");
	FName BottomContext = TEXT("BottomContext");
	FName ActionA = TEXT("ActionA");			// Higher-priority chorded mapping on the shared key.
	FName ActionX = TEXT("ActionX");			// Blocked on the shared key, but also mapped to an unblocked key.
	FName ActionTargetA = TEXT("ActionTargetA");	// ActionA's chord trigger references this action.

	FKey KeyShared = TestKey;
	FKey KeyTargetA = TestKey2;
	FKey KeyUnblocked = TestKey3;	// ActionX is also mapped here, with no blocker, so it can trigger on its own.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	// TopContext is higher priority; its KeyShared mapping is the chord whose action the blocker references.
	AND(AnInputContextIsAppliedToAPlayer(Data, TopContext, 100));
	AND(AnInputContextIsAppliedToAPlayer(Data, BottomContext, 1));

	AND(UInputAction* ActionTargetAPtr = AnInputAction(Data, ActionTargetA, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, ActionA, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, ActionX, EInputActionValueType::Boolean));

	// ActionA: higher-priority chord on the shared key, referencing ActionTargetA (which lives in BottomContext).
	AND(AnActionIsMappedToAKey(Data, TopContext, ActionA, KeyShared));
	UInputTriggerChordAction* ChordOnTargetA = NewObject<UInputTriggerChordAction>();
	ChordOnTargetA->ChordAction = ActionTargetAPtr;
	AND(ATriggerIsAppliedToAnActionMapping(Data, ChordOnTargetA, TopContext, ActionA, KeyShared));

	AND(AnActionIsMappedToAKey(Data, BottomContext, ActionTargetA, KeyTargetA));

	// ActionX shares the key with ActionA's chord (so InjectChordBlockers injects a blocker referencing ActionA
	// onto this lower-priority mapping) and is ALSO mapped to a second key that carries no blocker. The
	// action-level Pressed trigger lets the unblocked mapping fire on press, independently of ActionA.
	AND(AnActionIsMappedToAKey(Data, BottomContext, ActionX, KeyShared));
	AND(AnActionIsMappedToAKey(Data, BottomContext, ActionX, KeyUnblocked));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerPressed>(), ActionX));

	TRIGGER_SUBTEST("Blocked action triggering via its unblocked key must not cancel the chord action's delegate")
	{
		// KeyTargetA + KeyShared satisfy ActionA's chord, so ActionA triggers. The blocker on ActionX's shared-key
		// mapping suppresses that mapping, but ActionX still triggers through KeyUnblocked, landing it in
		// TriggeredActionsThisTick. Pre-fix the blocker's ordering dependency leaked into the delegate-suppression
		// loop and cancelled ActionA's delegate because ActionX triggered; post-fix the blocker dependency is flagged
		// (bIsFromChordBlocker) and skipped there, so ActionA fires.
		WHEN(AKeyIsActuated(Data, KeyTargetA));
		AND(AKeyIsActuated(Data, KeyShared));
		AND(AKeyIsActuated(Data, KeyUnblocked));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ActionA));
		ANDALSO(PressingKeyTriggersAction(Data, ActionX));
	}

	return true;
}

// A chord trigger can be set on the Input Action asset instead of on the key mapping. The mapping rebuild must then
// give a plain action that shares the key a chord blocker, exactly as it does for a chord trigger on the mapping, so
// the plain action stops while the chord is held. All mappings are in one context, the plain action is mapped first,
// and the chorded action has no other trigger.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerChordsActionAssetChordBlockerTest, "Input.Triggers.Chords.ActionAssetChordBlocker", BasicTriggerTestFlags)

bool FInputTriggerChordsActionAssetChordBlockerTest::RunTest(const FString& Parameters)
{
	FKey ChordKey = TestKey2;
	FName BaseAction = TEXT("BaseAction");				// Plain action that shares TestKey with the chorded action
	FName ChordedAction = TEXT("ChordedAction");			// Chord triggered action
	FName ChordingAction = TEXT("ChordingAction");		// Chording action, driven by ChordKey

	UWorld* World =
		GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
		AND(AControllablePlayer(World));

	FName SingleContext = TEXT("Context");
	AND(AnInputContextIsAppliedToAPlayer(Data, SingleContext, 1));

	AND(AnInputAction(Data, BaseAction, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, ChordedAction, EInputActionValueType::Boolean));
	AND(UInputAction* ChordingActionPtr = AnInputAction(Data, ChordingAction, EInputActionValueType::Boolean));

	AND(AnActionIsMappedToAKey(Data, SingleContext, ChordingAction, ChordKey));
	AND(AnActionIsMappedToAKey(Data, SingleContext, BaseAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, SingleContext, ChordedAction, TestKey));

	// The chord trigger goes on the action asset, not on the key mapping
	UInputTriggerChordAction* Trigger = NewObject<UInputTriggerChordAction>();
	Trigger->ChordAction = ChordingActionPtr;
	AND(ATriggerIsAppliedToAnAction(Data, Trigger, ChordedAction));

	TRIGGER_SUBTEST("The base action's mapping gets a chord blocker")
	{
		const FEnhancedActionKeyMapping* BaseMapping = FInputTestHelper::FindLiveActionMapping(Data, BaseAction, TestKey);
		if (TestNotNull(TEXT("BaseAction has a live mapping"), BaseMapping))
		{
			const bool bHasChordBlocker = BaseMapping->Triggers.ContainsByPredicate(
				[](const UInputTrigger* MappingTrigger) { return MappingTrigger && MappingTrigger->IsA<UInputTriggerChordBlocker>(); });
			TestTrue(TEXT("BaseAction's mapping has a chord blocker"), bHasChordBlocker);
		}
	}

	TRIGGER_SUBTEST("Pressing key without the chord key triggers base action only")
	{
		WHEN(AKeyIsActuated(Data, TestKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, BaseAction));
		ANDALSO(PressingKeyDoesNotTrigger(Data, ChordedAction));
	}

	// Release main key
	AKeyIsReleased(Data, TestKey);
	InputIsTicked(Data);

	TRIGGER_SUBTEST("Pressing key with the chord key held triggers chorded action only")
	{
		WHEN(AKeyIsActuated(Data, ChordKey));
		AND(InputIsTicked(Data));
		AND(AKeyIsActuated(Data, TestKey));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersAction(Data, ChordedAction));
		ANDALSO(PressingKeyDoesNotTrigger(Data, BaseAction));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerTouchBooleanReleasedTest, "Input.Triggers.Touch.BooleanReleased", BasicTriggerTestFlags)

bool FInputTriggerTouchBooleanReleasedTest::RunTest(const FString& Parameters)
{
	// Test that Boolean actions on touch keys correctly fire Released triggers, even when RawValue
	// contains screen coordinates (which have magnitude >> actuation threshold).
	// This verifies the fix in EnhancedPlayerInput::PrepareInputDelegatesForEvaluation that
	// substitutes bDown for screen coordinates on Boolean touch actions.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, EKeys::TouchKeys[0]));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerReleased>(), TestAction));

	TRIGGER_SUBTEST("1 - Press touch, should start Released trigger (Ongoing)")
	{
		WHEN(AKeyIsActuated(Data, EKeys::TouchKeys[0]));
		// Simulate touch screen coordinates (critical for reproducing the bug)
		FKeyState* TouchKeyState = Data.PlayerInput->GetKeyState(EKeys::TouchKeys[0]);
		if (TouchKeyState)
		{
			TouchKeyState->RawValueAccumulator = FVector(500.0f, 300.0f, 0.0f);
		}
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersStarted(Data, TestAction));
		ANDALSO(!PressingKeyTriggersAction(Data, TestAction));
	}

	TRIGGER_SUBTEST("2 - Hold touch, should remain Ongoing")
	{
		WHEN(AKeyIsActuated(Data, EKeys::TouchKeys[0]));
		// Simulate finger movement (different screen coordinates)
		FKeyState* TouchKeyState = Data.PlayerInput->GetKeyState(EKeys::TouchKeys[0]);
		if (TouchKeyState)
		{
			TouchKeyState->RawValueAccumulator = FVector(502.0f, 301.0f, 0.0f);
		}
		AND(InputIsTicked(Data));
		THEN(HoldingKeyTriggersOngoing(Data, TestAction));
	}

	TRIGGER_SUBTEST("3 - Release touch, Released trigger should fire (MAIN TEST)")
	{
		WHEN(AKeyIsReleased(Data, EKeys::TouchKeys[0]));
		// Simulate touch screen coordinates persisting on release (like InputTouch does)
		// This is the critical reproduction of the real-world bug scenario
		FKeyState* TouchKeyState = Data.PlayerInput->GetKeyState(EKeys::TouchKeys[0]);
		if (TouchKeyState)
		{
			TouchKeyState->RawValueAccumulator = FVector(502.0f, 301.0f, 0.0f);
		}
		AND(InputIsTicked(Data));
		// Without the fix, IsActuated(502, 301, 0) = true (magnitude 502 >> 0.5 threshold)
		// so Released trigger never fires. With the fix, bDown=0, IsActuated(0)=false, fires correctly.
		THEN(ReleasingKeyTriggersAction(Data, TestAction));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerKeyboardBooleanReleasedTest, "Input.Triggers.Keyboard.BooleanReleased", BasicTriggerTestFlags)

bool FInputTriggerKeyboardBooleanReleasedTest::RunTest(const FString& Parameters)
{
	// Regression test: verify that keyboard keys with Boolean + Released trigger still work
	// correctly. The touch coordinate fix (IsTouch() guard) must not interfere with normal keys.

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, EKeys::SpaceBar));
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerReleased>(), TestAction));

	TRIGGER_SUBTEST("1 - Press space, should start Released trigger (Ongoing)")
	{
		WHEN(AKeyIsActuated(Data, EKeys::SpaceBar));
		AND(InputIsTicked(Data));
		THEN(PressingKeyTriggersStarted(Data, TestAction));
	}

	TRIGGER_SUBTEST("2 - Hold space, should remain Ongoing")
	{
		WHEN(InputIsTicked(Data));
		THEN(HoldingKeyTriggersOngoing(Data, TestAction));
	}

	TRIGGER_SUBTEST("3 - Release space, Released trigger should fire")
	{
		WHEN(AKeyIsReleased(Data, EKeys::SpaceBar));
		AND(InputIsTicked(Data));
		THEN(ReleasingKeyTriggersAction(Data, TestAction));
	}

	return true;
}

// Regression tests for UE-226494: UInputTriggerRepeatedTap must remain in the Ongoing
// state between taps instead of collapsing to None and firing a spurious Canceled.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerRepeatedTapTest, "Input.Triggers.RepeatedTap", BasicTriggerTestFlags)

bool FInputTriggerRepeatedTapTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;
	const int32 TapWindowFrames = 10;

	TRIGGER_SUBTEST("bShouldAlwaysTick must be set so the pipeline keeps evaluating between taps")
	{
		UInputTriggerRepeatedTap* T = GIVEN(ATrigger<UInputTriggerRepeatedTap>());
		THEN(TestTrue(TEXT("RepeatedTap must opt into always-tick"), T->bShouldAlwaysTick));
	}

	TRIGGER_SUBTEST("Double tap fires Triggered on the second press, before its release")
	{
		UInputTriggerRepeatedTap* T = GIVEN(ATrigger<UInputTriggerRepeatedTap>());
		T->TapReleaseTimeThreshold = FrameTime * TapWindowFrames;
		T->NumberOfTapsWhichTriggerRepeat = 2;
		// RepeatDelay default (0.5s) is larger than this test's wall-clock span, so the
		// press-to-press repeat window stays open throughout.

		// First press: Ongoing (held, HeldDuration < threshold).
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Ongoing));

		// Release within the tap window: the tap stays buffered and the pending sequence
		// keeps the state Ongoing.
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Ongoing));

		// Key still up: value=0. Without the always-tick fix, the pipeline skips
		// evaluation here and the action-level state collapses to None (firing Canceled).
		// At the trigger level the buffered tap keeps us Ongoing.
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Ongoing));

		// The second press completes the sequence immediately: no release needed.
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Triggered));

		// Firing consumed the sequence: holding and then releasing the tap that fired stays
		// quiet instead of reading as a new attempt (which would end in a spurious Canceled).
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));

		// A third quick tap starts a fresh sequence...
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Ongoing));

		// ...and a fourth completes it, firing again on its press.
		WHEN(TriggerGetsValue(false, FrameTime));
		AND(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Triggered));
	}

	TRIGGER_SUBTEST("Holding a tap past TapReleaseTimeThreshold cancels the pending sequence")
	{
		UInputTriggerRepeatedTap* T = GIVEN(ATrigger<UInputTriggerRepeatedTap>());
		T->TapReleaseTimeThreshold = FrameTime * 2.5f;
		T->NumberOfTapsWhichTriggerRepeat = 2;

		WHEN(TriggerGetsValue(true, FrameTime));
		AND(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Ongoing));

		// Third held frame crosses the threshold (HeldDuration = 3 frames >= 2.5 frames).
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));

		// The disqualified press didn't count as a tap, so the next press starts a fresh
		// sequence instead of completing one.
		WHEN(TriggerGetsValue(false, FrameTime));
		AND(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Ongoing));
	}

	TRIGGER_SUBTEST("A press outside the repeat window starts a new sequence instead of triggering")
	{
		UInputTriggerRepeatedTap* T = GIVEN(ATrigger<UInputTriggerRepeatedTap>());
		T->TapReleaseTimeThreshold = FrameTime * TapWindowFrames;
		T->NumberOfTapsWhichTriggerRepeat = 2;
		// Zero window: wall-clock time always advances between evaluations, so no two
		// presses can ever chain.
		T->RepeatDelay = 0.0;

		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Ongoing));

		// The pending tap lapses, cancelling the sequence...
		WHEN(TriggerGetsValue(false, FrameTime));
		THEN(TriggerStateIs(ETriggerState::None));

		// ...so the next press is tap one of a fresh sequence, not a completing tap.
		WHEN(TriggerGetsValue(true, FrameTime));
		THEN(TriggerStateIs(ETriggerState::Ongoing));
	}

	return true;
}

// Integration regression for UE-226494: exercises the full UEnhancedPlayerInput pipeline,
// which is where the bug actually manifests. Without bShouldAlwaysTick on RepeatedTap,
// ProcessActionMappingEvent skips evaluation on idle frames, ActionsWithEventsThisTick
// loses the action, the post-tick loop defaults TriggerState to None, and the action
// fires Canceled between taps.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationTriggerRepeatedTapTest, "Input.Integration.Triggers.RepeatedTap", BasicTriggerTestFlags)

bool FInputIntegrationTriggerRepeatedTapTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));

	UInputTriggerRepeatedTap* Trigger = Cast<UInputTriggerRepeatedTap>(
		ATriggerIsAppliedToAnActionMapping(Data, NewObject<UInputTriggerRepeatedTap>(), TestContext, TestAction, TestKey));
	TestNotNull(TEXT("RepeatedTap trigger applied"), Trigger);
	Trigger->TapReleaseTimeThreshold = FrameTime * 10;
	Trigger->NumberOfTapsWhichTriggerRepeat = 2;

	TRIGGER_SUBTEST("First press fires Started, not Canceled, not Triggered")
	{
		WHEN(AKeyIsActuated(Data, TestKey));
		AND(InputIsTicked(Data, FrameTime));
		THEN(PressingKeyTriggersStarted(Data, TestAction));
		ANDALSO(!PressingKeyTriggersCanceled(Data, TestAction));
		ANDALSO(!PressingKeyTriggersAction(Data, TestAction));
	}

	TRIGGER_SUBTEST("Release keeps the action Ongoing (not Canceled)")
	{
		WHEN(AKeyIsReleased(Data, TestKey));
		AND(InputIsTicked(Data, FrameTime));
		THEN(ReleasingKeyTriggersOngoing(Data, TestAction));
		ANDALSO(!ReleasingKeyTriggersCanceled(Data, TestAction));
	}

	TRIGGER_SUBTEST("Idle frames between taps keep Ongoing with no Canceled — UE-226494 regression")
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			WHEN(InputIsTicked(Data, FrameTime));
			THEN(HoldingKeyTriggersOngoing(Data, TestAction));
			ANDALSO(!HoldingKeyTriggersCanceled(Data, TestAction));
			ANDALSO(!HoldingKeyTriggersAction(Data, TestAction));
		}
	}

	TRIGGER_SUBTEST("Second press fires Triggered on the press tick, before its release")
	{
		WHEN(AKeyIsActuated(Data, TestKey));
		AND(InputIsTicked(Data, FrameTime));
		THEN(PressingKeyTriggersAction(Data, TestAction));
	}

	TRIGGER_SUBTEST("Releasing the tap that fired completes without firing again")
	{
		WHEN(AKeyIsReleased(Data, TestKey));
		AND(InputIsTicked(Data, FrameTime));
		THEN(ReleasingKeyTriggersCompleted(Data, TestAction));
		ANDALSO(!ReleasingKeyTriggersAction(Data, TestAction));
		ANDALSO(!ReleasingKeyTriggersCanceled(Data, TestAction));
	}

	return true;
}

// TODO: Action level triggers (simple repeat of device level tests)
// TODO: Variable frame delta tests
// TODO: ActionEventData tests (timing, summed values, etc)
