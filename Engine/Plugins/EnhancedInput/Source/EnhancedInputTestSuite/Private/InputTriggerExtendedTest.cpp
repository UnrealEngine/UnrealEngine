// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "InputTestFramework.h"
#include "Misc/AutomationTest.h"
#include "InputModifiers.h"
#include "InputTriggers.h"

// Extended trigger integration tests: Pulse, Hold (OneShot), HoldAndRelease, Tap, and ChordBlocker.
// These are integration-style tests using a full UControllablePlayer+world, which lets time-based
// triggers receive proper DeltaTime through the input stack.

constexpr auto BasicTriggerExtTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

// Local helper: creates world+player+context+action+key mapping and applies trigger T at the action level.
// Returns the applied trigger instance cast to T*.
template<typename T>
static T* ABasicTriggerExtTest(FAutomationTestBase* Test, UControllablePlayer*& OutData)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	Test->TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));

	T* TriggerInstance = Cast<T>(ATriggerIsAppliedToAnAction(Data, NewObject<T>(), TestAction));
	Test->TestNotNull(TEXT("Trigger instance created"), TriggerInstance);

	OutData = &Data;
	return TriggerInstance;
}

// ============================================================
// Pulse trigger
// ============================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationTriggerPulseTest, "Input.Integration.Triggers.Pulse", BasicTriggerExtTestFlags)

bool FInputIntegrationTriggerPulseTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;
	// Use a 30-frame interval. Setting Interval to 29.5 frames ensures the fire tick (frame 30)
	// is strictly past the threshold with no floating-point ambiguity (avoids HeldDuration == Interval).
	const int32 IntervalFrames = 30;
	const float Interval = FrameTime * (IntervalFrames - 0.5f);

	// -------------------------------------------------------
	// Test 1 - bTriggerOnStart = true:
	//   First tick while held -> immediately fires Triggered (HeldDuration > Interval*0 = 0).
	//   Subsequent ticks before the next interval -> Ongoing (not triggered).
	//   At the next interval threshold -> fires again.
	// -------------------------------------------------------
	{
		UControllablePlayer* DataPtr = nullptr;
		UInputTriggerPulse* Pulse = ABasicTriggerExtTest<UInputTriggerPulse>(this, DataPtr);
		check(Pulse && DataPtr);
		UControllablePlayer& Data = *DataPtr;

		Pulse->bTriggerOnStart = true;
		Pulse->Interval = Interval;
		Pulse->TriggerLimit = 0; // unlimited

		// First tick: HeldDuration = FrameTime > 0 -> triggers immediately
		WHEN(AKeyIsActuated(Data, TestKey));
		AND(InputIsTicked(Data, FrameTime));
		THEN(PressingKeyTriggersAction(Data, TestAction));

		// Mid-interval ticks: HeldDuration < Interval*1 -> Ongoing only
		for (int32 Frame = 1; Frame < IntervalFrames - 1; ++Frame)
		{
			WHEN(InputIsTicked(Data, FrameTime));
			THEN(HoldingKeyTriggersOngoing(Data, TestAction));
		}

		// At/past the interval threshold (frame IntervalFrames): triggers again
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersAction(Data, TestAction));

		// Releasing transitions to Completed
		WHEN(AKeyIsReleased(Data, TestKey));
		AND(InputIsTicked(Data, FrameTime));
		THEN(ReleasingKeyTriggersCompleted(Data, TestAction));
	}

	// -------------------------------------------------------
	// Test 2 - bTriggerOnStart = false:
	//   First tick -> Ongoing (not triggered yet).
	//   At the first interval threshold -> fires Triggered.
	//   Second interval -> fires again.
	// -------------------------------------------------------
	{
		UControllablePlayer* DataPtr = nullptr;
		UInputTriggerPulse* Pulse = ABasicTriggerExtTest<UInputTriggerPulse>(this, DataPtr);
		check(Pulse && DataPtr);
		UControllablePlayer& Data = *DataPtr;

		Pulse->bTriggerOnStart = false;
		Pulse->Interval = Interval;
		Pulse->TriggerLimit = 0;

		// First tick: HeldDuration = FrameTime < Interval -> Ongoing.
		// State transition: None->Ongoing fires Started (not Ongoing).
		WHEN(AKeyIsActuated(Data, TestKey));
		AND(InputIsTicked(Data, FrameTime));
		THEN(PressingKeyTriggersStarted(Data, TestAction));

		// Ticks up to but not including the interval frame
		for (int32 Frame = 1; Frame < IntervalFrames - 1; ++Frame)
		{
			WHEN(InputIsTicked(Data, FrameTime));
			THEN(HoldingKeyTriggersOngoing(Data, TestAction));
		}

		// At the interval threshold: fires first Triggered
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersAction(Data, TestAction));

		// Mid-second-interval: Ongoing again
		for (int32 Frame = 0; Frame < IntervalFrames - 1; ++Frame)
		{
			WHEN(InputIsTicked(Data, FrameTime));
			THEN(HoldingKeyTriggersOngoing(Data, TestAction));
		}

		// At the second interval: fires again
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersAction(Data, TestAction));
	}

	// -------------------------------------------------------
	// Test 3 - TriggerLimit = 2: fires at most twice, then goes silent (None)
	// -------------------------------------------------------
	{
		UControllablePlayer* DataPtr = nullptr;
		UInputTriggerPulse* Pulse = ABasicTriggerExtTest<UInputTriggerPulse>(this, DataPtr);
		check(Pulse && DataPtr);
		UControllablePlayer& Data = *DataPtr;

		Pulse->bTriggerOnStart = true;
		Pulse->Interval = Interval;
		Pulse->TriggerLimit = 2;

		// First fire: frame 1 (bTriggerOnStart)
		WHEN(AKeyIsActuated(Data, TestKey));
		AND(InputIsTicked(Data, FrameTime));
		THEN(PressingKeyTriggersAction(Data, TestAction));

		// Ticks through to second fire
		for (int32 Frame = 1; Frame < IntervalFrames - 1; ++Frame)
		{
			WHEN(InputIsTicked(Data, FrameTime));
			THEN(HoldingKeyTriggersOngoing(Data, TestAction));
		}

		// Second fire at interval threshold (TriggerCount will reach limit here)
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersAction(Data, TestAction));

		// After TriggerLimit reached, Pulse returns None. LastState was Triggered -> Triggered->None=Completed.
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersCompleted(Data, TestAction));

		// Further ticks: None->None -> no event.
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyDoesNotTrigger(Data, TestAction));
	}

	return true;
}

// ============================================================
// Hold trigger - bIsOneShot = true
// ============================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationTriggerHoldOneShotTest, "Input.Integration.Triggers.HoldOneShot", BasicTriggerExtTestFlags)

bool FInputIntegrationTriggerHoldOneShotTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;
	const int32 HoldFrames = 30;

	UControllablePlayer* DataPtr = nullptr;
	UInputTriggerHold* HoldTrigger = ABasicTriggerExtTest<UInputTriggerHold>(this, DataPtr);
	check(HoldTrigger && DataPtr);
	UControllablePlayer& Data = *DataPtr;

	HoldTrigger->HoldTimeThreshold = FrameTime * HoldFrames;
	HoldTrigger->bIsOneShot = true;

	// -------------------------------------------------------
	// Test 1 - OneShot: fires exactly once at threshold, then stays silent while held.
	// -------------------------------------------------------

	// Pressing
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	// Holding until threshold
	for (int32 Frame = 1; Frame < HoldFrames - 1; ++Frame)
	{
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersOngoing(Data, TestAction));
	}

	// Reaching threshold: fires once
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(HoldingKeyTriggersAction(Data, TestAction));

	// Tick after OneShot: Hold (bIsOneShot=true, already triggered) returns None.
	// LastState=Triggered -> Triggered->None=Completed fires.
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(HoldingKeyTriggersCompleted(Data, TestAction));

	// Further ticks while held: None->None -> no event.
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(HoldingKeyDoesNotTrigger(Data, TestAction));

	// Releasing: state was already None after Completed, key release produces None->None -> no event.
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyDoesNotTrigger(Data, TestAction));

	// -------------------------------------------------------
	// Test 2 - OneShot reset: pressing again after release should fire once more.
	// -------------------------------------------------------
	InputIsTicked(Data, FrameTime); // clear state

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	for (int32 Frame = 1; Frame < HoldFrames - 1; ++Frame)
	{
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersOngoing(Data, TestAction));
	}

	WHEN(InputIsTicked(Data, FrameTime));
	THEN(HoldingKeyTriggersAction(Data, TestAction)); // fires again on re-press

	// bIsOneShot: returns None immediately after firing -> Triggered->None=Completed.
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(HoldingKeyTriggersCompleted(Data, TestAction));

	return true;
}

// ============================================================
// HoldAndRelease trigger (integration - replaces the disabled unit test)
// ============================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationTriggerHoldAndReleaseTest, "Input.Integration.Triggers.HoldAndRelease", BasicTriggerExtTestFlags)

bool FInputIntegrationTriggerHoldAndReleaseTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;
	const int32 HoldFrames = 30;

	UControllablePlayer* DataPtr = nullptr;
	UInputTriggerHoldAndRelease* HARTrigger = ABasicTriggerExtTest<UInputTriggerHoldAndRelease>(this, DataPtr);
	check(HARTrigger && DataPtr);
	UControllablePlayer& Data = *DataPtr;

	HARTrigger->HoldTimeThreshold = FrameTime * HoldFrames;

	// -------------------------------------------------------
	// Test 1 - Release before threshold -> Canceled (never triggers)
	// -------------------------------------------------------

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	// Release before threshold
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyTriggersCanceled(Data, TestAction));

	// No further events
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyDoesNotTrigger(Data, TestAction));

	// -------------------------------------------------------
	// Test 2 - Hold to threshold then release -> Triggered
	// -------------------------------------------------------
	InputIsTicked(Data, FrameTime); // clear state

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	for (int32 Frame = 1; Frame < HoldFrames - 1; ++Frame)
	{
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersOngoing(Data, TestAction));
	}

	// Hold one more frame (reaches threshold)
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(HoldingKeyTriggersOngoing(Data, TestAction)); // still ongoing (not released yet)

	// Release on the threshold frame triggers
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyTriggersAction(Data, TestAction));

	// Completed on next tick
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyTriggersCompleted(Data, TestAction));

	WHEN(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyDoesNotTrigger(Data, TestAction));

	// -------------------------------------------------------
	// Test 3 - Hold past threshold then release -> also Triggered
	// -------------------------------------------------------
	InputIsTicked(Data, FrameTime); // clear state

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	// Hold well past threshold
	for (int32 Frame = 1; Frame < HoldFrames + 10; ++Frame)
	{
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersOngoing(Data, TestAction));
	}

	// Release past threshold -> still triggers
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyTriggersAction(Data, TestAction));

	return true;
}

// ============================================================
// Tap trigger (integration - replaces the disabled unit test)
// ============================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationTriggerTapTest, "Input.Integration.Triggers.Tap", BasicTriggerExtTestFlags)

bool FInputIntegrationTriggerTapTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;
	// Use a 10-frame tap window (consistent with the disabled unit test)
	const int32 TapWindowFrames = 10;
	const float TapThreshold = FrameTime * TapWindowFrames;

	UControllablePlayer* DataPtr = nullptr;
	UInputTriggerTap* TapTrigger = ABasicTriggerExtTest<UInputTriggerTap>(this, DataPtr);
	check(TapTrigger && DataPtr);
	UControllablePlayer& Data = *DataPtr;

	TapTrigger->TapReleaseTimeThreshold = TapThreshold;

	// -------------------------------------------------------
	// Test 1 - Quick release (frame 1, well within window) -> Triggered
	// -------------------------------------------------------
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyTriggersAction(Data, TestAction));

	WHEN(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyTriggersCompleted(Data, TestAction));

	InputIsTicked(Data, FrameTime); // clear state

	// -------------------------------------------------------
	// Test 2 - Release on the last valid frame (frame TapWindowFrames-1, just before threshold)
	//          HeldDuration < TapThreshold on release -> Triggered
	// -------------------------------------------------------
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	for (int32 Frame = 1; Frame < TapWindowFrames - 1; ++Frame)
	{
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersOngoing(Data, TestAction));
	}

	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(ReleasingKeyTriggersAction(Data, TestAction));

	InputIsTicked(Data, FrameTime); // clear state

	// -------------------------------------------------------
	// Test 3 - Hold past the tap window -> tap Triggered event never fires.
	//          While held: HeldDuration < TapThreshold -> Ongoing
	//          Once HeldDuration >= TapThreshold: trigger returns None, action fires Canceled (window missed)
	//          Releasing after the window: no Triggered event (tap was not registered)
	// -------------------------------------------------------
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(PressingKeyTriggersStarted(Data, TestAction));

	// Hold through the tap window: Ongoing on each frame up to (not including) the threshold tick.
	// At tick TapWindowFrames, HeldDuration >= TapThreshold fires None (window expired).
	// Stop one tick early so the final loop tick is still Ongoing.
	for (int32 Frame = 1; Frame < TapWindowFrames - 1; ++Frame)
	{
		WHEN(InputIsTicked(Data, FrameTime));
		THEN(HoldingKeyTriggersOngoing(Data, TestAction));
		AND(TestFalse(TEXT("Tap: Triggered should not fire while holding within window"), FInputTestHelper::TestTriggered(Data, TestAction)));
	}

	// One more tick: HeldDuration now >= TapThreshold, trigger returns None -> Canceled fires (window expired)
	WHEN(InputIsTicked(Data, FrameTime));
	TestFalse(TEXT("Tap: Triggered must not fire after window expires"), FInputTestHelper::TestTriggered(Data, TestAction));

	// Releasing after the tap window: Triggered still does not fire
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	TestFalse(TEXT("Tap: Triggered must not fire on release after window"), FInputTestHelper::TestTriggered(Data, TestAction));

	return true;
}

// ============================================================
// Tap trigger - same-tick press+release pulse (UE-238907)
// ============================================================
//
// If a key is pressed AND released within the same tick (e.g. a fast tap at a low frame rate), the pulse
// must resolve entirely within that one tick: Started, Triggered, and Completed all fire together, in
// that order. Previously the release was only visible to the trigger evaluation as a synthesized "still
// pressed" value (see EnhancedInput.DetectSubTickTapsForNonAxisInputs) on the pulse tick itself, and the
// true release was only picked up by the ordinary (one-tick-delayed) release-detection path on a LATER
// tick -- so the events that should all belong to one tick were spread across three (Started, then
// Triggered, then Completed), instead of collapsing together the way a genuinely instantaneous action
// should. See Input.Integration.Triggers.TapSameTickPulseDisabledByCVar for that old, spread-out behavior.
//
// The fix is gated behind EnhancedInput.FireFullTapEventsWithinSameTick. Force the CVar on so this test
// pins the fixed behavior rather than depending on the ambient default, and restore it afterwards.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationTriggerTapSameTickPulseTest, "Input.Integration.Triggers.TapSameTickPulse", BasicTriggerExtTestFlags)

bool FInputIntegrationTriggerTapSameTickPulseTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* SameTickPulseCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EnhancedInput.FireFullTapEventsWithinSameTick"));
	if (!TestNotNull(TEXT("EnhancedInput.FireFullTapEventsWithinSameTick CVar exists"), SameTickPulseCVar))
	{
		return false;
	}
	const bool bRestoreCVarValue = SameTickPulseCVar->GetBool();
	SameTickPulseCVar->Set(true, ECVF_SetByCode);

	const float FrameTime = 1.f / 60.f;
	const int32 TapWindowFrames = 10;
	const float TapThreshold = FrameTime * TapWindowFrames;

	UControllablePlayer* DataPtr = nullptr;
	UInputTriggerTap* TapTrigger = ABasicTriggerExtTest<UInputTriggerTap>(this, DataPtr);
	check(TapTrigger && DataPtr);
	UControllablePlayer& Data = *DataPtr;

	TapTrigger->TapReleaseTimeThreshold = TapThreshold;

	// Press and release the key with no tick in between, simulating both events landing in the same frame.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));

	THEN(TestTrue(TEXT("Tap: Started fires on the same tick as a full press+release pulse"), FInputTestHelper::TestStarted(Data, TestAction)));
	AND(TestTrue(TEXT("Tap: Triggered fires on the same tick as a full press+release pulse"), FInputTestHelper::TestTriggered(Data, TestAction)));
	AND(TestTrue(TEXT("Tap: Completed fires on the same tick as a full press+release pulse"), FInputTestHelper::TestCompleted(Data, TestAction)));
	AND(TestFalse(TEXT("Tap: Ongoing should not fire for an instantaneous same-tick pulse"), FInputTestHelper::TestOngoing(Data, TestAction)));
	AND(TestFalse(TEXT("Tap: Canceled should not fire for a successful same-tick pulse"), FInputTestHelper::TestCanceled(Data, TestAction)));

	// Order matters: Started must be observed before Triggered, which must be observed before Completed.
	AND(TestTrue(TEXT("Tap: Started fires before Triggered"), FInputTestHelper::GetStartedOrder(Data, TestAction) < FInputTestHelper::GetTriggeredOrder(Data, TestAction)));
	AND(TestTrue(TEXT("Tap: Triggered fires before Completed"), FInputTestHelper::GetTriggeredOrder(Data, TestAction) < FInputTestHelper::GetCompletedOrder(Data, TestAction)));

	// Triggered must carry the pressed value even though the key has already come back up this tick;
	// only the synthesized Completed reports the released value.
	AND(TestTrue(TEXT("Tap: Triggered reports the pressed (true) value"), FInputTestHelper::GetTriggered<bool>(Data, TestAction)));
	AND(TestFalse(TEXT("Tap: Completed reports the released (false) value"), FInputTestHelper::GetCompleted<bool>(Data, TestAction)));

	// The pulse must not leave any dangling state: a further tick with no input should not fire anything else.
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));

	SameTickPulseCVar->Set(bRestoreCVarValue, ECVF_SetByCode);

	return true;
}

// ============================================================
// Tap trigger - same-tick press+release pulse, CVar disabled (UE-238907)
// ============================================================
//
// Pins the OLD (pre-fix) behavior with EnhancedInput.FireFullTapEventsWithinSameTick forced off, proving
// the CVar actually gates the fix rather than being dead code.
//
// On the pulse tick itself, only Started fires: the pre-existing DetectSubTickTapsForNonAxisInputs
// synthesis (unrelated to this CVar, and still active) makes the trigger see a synthesized "still
// pressed" value, so Tap resolves to Ongoing, not Triggered -- the real release is never shown to it.
// The key's bDownPrevious bookkeeping still remembers a press happened this tick, though, so the
// *following* tick is treated as an ordinary (delayed) release edge and Tap fires Triggered there. With
// no further key event after that, the tick after THAT defaults back to None while the action was still
// Triggered, firing Completed. So with the fix disabled, a single tap that should be one atomic event
// ends up spread across three separate ticks (Started, then Triggered, then Completed) instead of
// collapsing into the one tick the press and release actually happened on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationTriggerTapSameTickPulseDisabledByCVarTest, "Input.Integration.Triggers.TapSameTickPulseDisabledByCVar", BasicTriggerExtTestFlags)

bool FInputIntegrationTriggerTapSameTickPulseDisabledByCVarTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* SameTickPulseCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EnhancedInput.FireFullTapEventsWithinSameTick"));
	if (!TestNotNull(TEXT("EnhancedInput.FireFullTapEventsWithinSameTick CVar exists"), SameTickPulseCVar))
	{
		return false;
	}
	const bool bRestoreCVarValue = SameTickPulseCVar->GetBool();
	SameTickPulseCVar->Set(false, ECVF_SetByCode);

	const float FrameTime = 1.f / 60.f;
	const int32 TapWindowFrames = 10;
	const float TapThreshold = FrameTime * TapWindowFrames;

	UControllablePlayer* DataPtr = nullptr;
	UInputTriggerTap* TapTrigger = ABasicTriggerExtTest<UInputTriggerTap>(this, DataPtr);
	check(TapTrigger && DataPtr);
	UControllablePlayer& Data = *DataPtr;

	TapTrigger->TapReleaseTimeThreshold = TapThreshold;

	// Press and release the key with no tick in between, simulating both events landing in the same frame.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));

	// Tick 1 (the pulse tick itself): only Started fires. The trigger only ever saw the synthesized
	// "still pressed" value, so it resolved to Ongoing, not Triggered.
	THEN(TestTrue(TEXT("Tap (CVar off): Started fires on the pulse tick"), FInputTestHelper::TestStarted(Data, TestAction)));
	AND(TestFalse(TEXT("Tap (CVar off): Triggered does not fire on the pulse tick -- the fix is disabled"), FInputTestHelper::TestTriggered(Data, TestAction)));
	AND(TestFalse(TEXT("Tap (CVar off): Completed does not fire on the pulse tick -- the fix is disabled"), FInputTestHelper::TestCompleted(Data, TestAction)));

	// Tick 2: the ordinary (one-tick-delayed) release-detection path now sees the key as released and
	// re-evaluates the trigger, which correctly fires Triggered here -- one whole tick after the press
	// and release actually happened.
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(TestTrue(TEXT("Tap (CVar off): Triggered only fires a tick late, via the ordinary delayed release path"), FInputTestHelper::TestTriggered(Data, TestAction)));
	AND(TestFalse(TEXT("Tap (CVar off): Started does not re-fire on this tick"), FInputTestHelper::TestStarted(Data, TestAction)));
	AND(TestFalse(TEXT("Tap (CVar off): Completed does not fire on this tick"), FInputTestHelper::TestCompleted(Data, TestAction)));

	// Tick 3: no further key event arrives, so the action defaults back to None while it was still
	// Triggered, firing Completed -- yet another tick later than it should have.
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(TestTrue(TEXT("Tap (CVar off): Completed fires two whole ticks after the press+release pulse"), FInputTestHelper::TestCompleted(Data, TestAction)));
	AND(TestFalse(TEXT("Tap (CVar off): Triggered does not re-fire on this tick"), FInputTestHelper::TestTriggered(Data, TestAction)));

	SameTickPulseCVar->Set(bRestoreCVarValue, ECVF_SetByCode);

	return true;
}

// ============================================================
// Tap trigger - same-tick pulse on one of several mappings, while another mapping is still held
// ============================================================
//
// ActionsWithSameTickPulseThisTick is populated per-MAPPING (a specific key pulsed this tick), but
// consumed per-ACTION. For an action bound to two keys, if one key (TestKey) is held throughout the tick
// while the OTHER key (TestKey2) is pressed AND released within that same tick, the per-mapping merge
// folds TestKey's held contribution into ActionData.Value -- the action's real, fully-merged state this
// tick is still actuated, so it is NOT genuinely released. The pulse-correction must not treat it as one
// anyway: doing so would spuriously fire a release-edge trigger like Tap against a release that never
// happened, and flicker the reported action value to zero for a tick even though it is still held.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationTriggerTapSameTickPulseWithOtherMappingHeldTest, "Input.Integration.Triggers.TapSameTickPulseWithOtherMappingHeld", BasicTriggerExtTestFlags)

bool FInputIntegrationTriggerTapSameTickPulseWithOtherMappingHeldTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;
	const int32 TapWindowFrames = 10;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey2));

	UInputTriggerTap* TapTrigger = Cast<UInputTriggerTap>(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerTap>(), TestAction));
	check(TapTrigger);
	TapTrigger->TapReleaseTimeThreshold = FrameTime * TapWindowFrames;

	// 1 - Press and hold TestKey. Started fires; HeldDuration starts accumulating via this mapping.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(TestTrue(TEXT("Started fires when the held key is first pressed"), FInputTestHelper::TestStarted(Data, TestAction)));

	// 2 - While STILL holding TestKey, pulse TestKey2 (press+release, no tick in between) on the same
	//     action. TestKey's held contribution keeps the merged action value actuated throughout.
	WHEN(AKeyIsActuated(Data, TestKey2));
	AND(AKeyIsReleased(Data, TestKey2));
	AND(InputIsTicked(Data, FrameTime));

	AND(TestFalse(TEXT("Triggered must not spuriously fire while the other mapping is still held"), FInputTestHelper::TestTriggered(Data, TestAction)));
	AND(TestFalse(TEXT("Completed must not spuriously fire while the other mapping is still held"), FInputTestHelper::TestCompleted(Data, TestAction)));
	AND(TestFalse(TEXT("Canceled must not spuriously fire while the other mapping is still held"), FInputTestHelper::TestCanceled(Data, TestAction)));
	AND(TestTrue(TEXT("The action must still read actuated (held via TestKey), not flicker to released"),
		FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<bool>()));

	// 3 - Release TestKey (the genuinely held key). Total held duration is still well within the tap
	//     window, so this is a legitimate tap and must complete normally.
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(TestTrue(TEXT("A real release after the pulse still completes the tap normally"), FInputTestHelper::TestTriggered(Data, TestAction)));

	return true;
}

// ============================================================
// Down trigger - same-tick press+release pulse (incidental fix alongside UE-238907)
// ============================================================
//
// UInputTriggerDown already fired Triggered for a same-tick pulse (via the synthesized "pressed" value),
// but nothing ever fired Completed afterward: the real release had no later tick to be observed in, since
// no further key event arrives to prompt another evaluation, leaving the action dangling at Triggered
// indefinitely. The same-tick evaluation added for Tap incidentally fixes this for any trigger type.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationTriggerDownSameTickPulseTest, "Input.Integration.Triggers.DownSameTickPulse", BasicTriggerExtTestFlags)

bool FInputIntegrationTriggerDownSameTickPulseTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;

	UControllablePlayer* DataPtr = nullptr;
	UInputTriggerDown* DownTrigger = ABasicTriggerExtTest<UInputTriggerDown>(this, DataPtr);
	check(DownTrigger && DataPtr);
	UControllablePlayer& Data = *DataPtr;

	// Press and release the key with no tick in between, simulating both events landing in the same frame.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));

	THEN(TestTrue(TEXT("Down: Started still fires on a same-tick pulse"), FInputTestHelper::TestStarted(Data, TestAction)));
	AND(TestTrue(TEXT("Down: Triggered still fires on a same-tick pulse"), FInputTestHelper::TestTriggered(Data, TestAction)));
	AND(TestTrue(TEXT("Down: Completed now also fires on the same tick instead of never firing"), FInputTestHelper::TestCompleted(Data, TestAction)));

	AND(TestTrue(TEXT("Down: Started fires before Triggered"), FInputTestHelper::GetStartedOrder(Data, TestAction) < FInputTestHelper::GetTriggeredOrder(Data, TestAction)));
	AND(TestTrue(TEXT("Down: Triggered fires before Completed"), FInputTestHelper::GetTriggeredOrder(Data, TestAction) < FInputTestHelper::GetCompletedOrder(Data, TestAction)));

	WHEN(InputIsTicked(Data, FrameTime));
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));

	return true;
}

// ============================================================
// No explicit trigger (implicit Down-like) - same-tick press+release pulse
// ============================================================
//
// An action with no explicit UInputTrigger objects at all behaves like Down (fires while actuated) via
// FTriggerStateTracker::NoTriggerState rather than through any trigger instance's UpdateState. This path
// must get the same Started+Triggered+Completed same-tick collapse as an action with an explicit trigger
// (see FInputIntegrationTriggerDownSameTickPulseTest above) -- confirms the fix is not gated on the action
// having an explicit Triggers array, and that the reported value at Completed time is the true released
// value rather than the synthesized "still pressed" value used to detect the pulse.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationNoTriggerSameTickPulseTest, "Input.Integration.Triggers.NoTriggerSameTickPulse", BasicTriggerExtTestFlags)

bool FInputIntegrationNoTriggerSameTickPulseTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	// Deliberately no ATriggerIsAppliedToAnAction call: this action relies entirely on the implicit
	// "no trigger" behavior.

	// Press and release the key with no tick in between, simulating both events landing in the same frame.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));

	THEN(TestTrue(TEXT("No trigger: Started still fires on a same-tick pulse"), FInputTestHelper::TestStarted(Data, TestAction)));
	AND(TestTrue(TEXT("No trigger: Triggered still fires on a same-tick pulse"), FInputTestHelper::TestTriggered(Data, TestAction)));
	AND(TestTrue(TEXT("No trigger: Completed now also fires on the same tick instead of never firing"), FInputTestHelper::TestCompleted(Data, TestAction)));

	AND(TestTrue(TEXT("No trigger: Started fires before Triggered"), FInputTestHelper::GetStartedOrder(Data, TestAction) < FInputTestHelper::GetTriggeredOrder(Data, TestAction)));
	AND(TestTrue(TEXT("No trigger: Triggered fires before Completed"), FInputTestHelper::GetTriggeredOrder(Data, TestAction) < FInputTestHelper::GetCompletedOrder(Data, TestAction)));

	// Triggered must report the pressed value, while Completed must reflect the key's true released state
	// rather than the synthesized "still pressed" value used to detect the pulse.
	AND(TestTrue(TEXT("No trigger: Triggered reports the pressed (true) value"), FInputTestHelper::GetTriggered<bool>(Data, TestAction)));
	AND(TestFalse(TEXT("No trigger: Completed reports the released (false) value, not the synthesized press"), FInputTestHelper::GetCompleted<bool>(Data, TestAction)));

	WHEN(InputIsTicked(Data, FrameTime));
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));

	return true;
}

// ============================================================
// Mapping-level Pressed trigger with a modifier - same-tick press+release pulse value
// ============================================================
//
// Mirrors a mouse wheel notch bound to an Axis1D action: the OS delivers press and release in the same
// frame, the Pressed trigger and a Negate modifier live on the key mapping (not the action), and the
// bound code reads the sign of the Triggered value to pick a direction. The action-level trigger array is
// empty, so the same-tick re-evaluation cannot change the trigger state; the only thing it may not do is
// strip the value out from under the Triggered delegate, which would hand the listener a zero it cannot
// act on. Completed must still report the released (zero) value.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationMappingPressedSameTickPulseValueTest, "Input.Integration.Triggers.MappingPressedSameTickPulseValue", BasicTriggerExtTestFlags)

bool FInputIntegrationMappingPressedSameTickPulseValueTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Axis1D));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(ATriggerIsAppliedToAnActionMapping(Data, NewObject<UInputTriggerPressed>(), TestContext, TestAction, TestKey));
	AND(AModifierIsAppliedToAnActionMapping(Data, NewObject<UInputModifierNegate>(), TestContext, TestAction, TestKey));

	// Press and release the key with no tick in between, simulating both events landing in the same frame.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));

	THEN(TestTrue(TEXT("Mapping Pressed: Started fires on a same-tick pulse"), FInputTestHelper::TestStarted(Data, TestAction)));
	AND(TestTrue(TEXT("Mapping Pressed: Triggered fires on a same-tick pulse"), FInputTestHelper::TestTriggered(Data, TestAction)));
	AND(TestTrue(TEXT("Mapping Pressed: Completed fires on a same-tick pulse"), FInputTestHelper::TestCompleted(Data, TestAction)));

	AND(TestEqual(TEXT("Mapping Pressed: Triggered reports the modified pressed value, not zero"), FInputTestHelper::GetTriggered<float>(Data, TestAction), -1.f));
	AND(TestEqual(TEXT("Mapping Pressed: Completed reports the released (zero) value"), FInputTestHelper::GetCompleted<float>(Data, TestAction), 0.f));

	// Keeping the pressed value on the instance for the pulse tick must not leave it stale: the delayed
	// release edge on the following tick resets the action value, so polling code sees the key as released.
	WHEN(InputIsTicked(Data, FrameTime));
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));
	AND(TestEqual(TEXT("Mapping Pressed: the action value polled on the following tick is zero"), Data.PlayerInput->GetActionValue(FInputTestHelper::FindAction(Data, TestAction)).Get<float>(), 0.f));

	return true;
}

// ============================================================
// RepeatedTap trigger - same-tick press+release pulses
// ============================================================
//
// UInputTriggerRepeatedTap opts into bShouldAlwaysTick and tracks its own press-timestamp sequence
// (TapStartTimes) independently of ActionData's Started/Ongoing/Triggered bookkeeping. Confirms the
// same-tick re-evaluation added for UE-238907 doesn't miscount or double-count against it: a single
// same-tick pulse must count as exactly one tap (not immediately complete a 2-tap sequence), a second
// same-tick pulse within the repeat window must complete the sequence and fire Triggered, and the
// trigger must be able to start and complete a fresh sequence afterwards -- proving nothing was left
// corrupted or permanently stuck by the same-tick handling.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationTriggerRepeatedTapSameTickPulseTest, "Input.Integration.Triggers.RepeatedTapSameTickPulse", BasicTriggerExtTestFlags)

bool FInputIntegrationTriggerRepeatedTapSameTickPulseTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;
	const int32 TapWindowFrames = 10;

	UControllablePlayer* DataPtr = nullptr;
	UInputTriggerRepeatedTap* Trigger = ABasicTriggerExtTest<UInputTriggerRepeatedTap>(this, DataPtr);
	check(Trigger && DataPtr);
	UControllablePlayer& Data = *DataPtr;

	Trigger->TapReleaseTimeThreshold = FrameTime * TapWindowFrames;
	// Generous vs. real wall-clock test execution time: TapStartTimes is stamped with FPlatformTime::Seconds(),
	// not simulated DeltaTime, so this must comfortably outlast however long the test itself takes to run.
	Trigger->RepeatDelay = 5.0;
	Trigger->NumberOfTapsWhichTriggerRepeat = 2;

	// First same-tick pulse: must count as exactly one tap, not fire Triggered yet.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(TestTrue(TEXT("RepeatedTap: Started fires on the first same-tick pulse"), FInputTestHelper::TestStarted(Data, TestAction)));
	AND(TestFalse(TEXT("RepeatedTap: a single same-tick pulse must not by itself complete a 2-tap sequence"), FInputTestHelper::TestTriggered(Data, TestAction)));

	// Second same-tick pulse, still within the repeat window: must complete the sequence exactly once.
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(TestTrue(TEXT("RepeatedTap: Triggered fires once the second same-tick pulse completes the sequence"), FInputTestHelper::TestTriggered(Data, TestAction)));

	// Let the action settle back down with no further input (RepeatedTap always-ticks, so this must
	// resolve on its own rather than getting stuck).
	for (int32 Frame = 0; Frame < TapWindowFrames; ++Frame)
	{
		InputIsTicked(Data, FrameTime);
	}
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));

	// A fresh pair of same-tick pulses must be able to trigger again -- proves the first round's same-tick
	// handling didn't leave the sequence corrupted (e.g. stuck "already at 1 tap", or unable to re-arm).
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	AND(TestFalse(TEXT("RepeatedTap: the fresh sequence's first tap must not immediately fire Triggered"), FInputTestHelper::TestTriggered(Data, TestAction)));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data, FrameTime));
	THEN(TestTrue(TEXT("RepeatedTap: a second fresh round of same-tick pulses triggers again"), FInputTestHelper::TestTriggered(Data, TestAction)));

	return true;
}

// ============================================================
// Implicit chord trigger - same-tick press+release pulse
// ============================================================
//
// UInputTriggerChordAction is Implicit and contributes to FTriggerStateTracker::bAllImplicitsTriggered via
// `&=`, which only ever narrows to false and never resets back to true. The same-tick pass re-evaluates
// every trigger on the action a second time, so this confirms that accumulation still gates correctly: a
// chord that IS satisfied throughout the pulse must still let a same-tick Tap collapse to
// Started+Triggered+Completed, and a chord that is NOT satisfied must still block Triggered/Completed
// (Tap's own internal desire to fire Triggered on the release must not leak through the implicit gate).
// This is safe by construction: UInputTriggerChordAction::UpdateState_Implementation ignores ModifiedValue
// entirely and only looks up the chording action's already-resolved state for the tick, so its answer is
// identical across both same-tick sub-evaluations -- there is no way for the two calls to disagree.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputIntegrationChordedTapSameTickPulseTest, "Input.Integration.Triggers.ChordedTapSameTickPulse", BasicTriggerExtTestFlags)

bool FInputIntegrationChordedTapSameTickPulseTest::RunTest(const FString& Parameters)
{
	const float FrameTime = 1.f / 60.f;
	const int32 TapWindowFrames = 10;
	const FName ChordingAction = TEXT("ChordingAction");
	const FName ChordedAction = TEXT("ChordedAction");
	const FKey ChordKey = TestKey2;

	// -------------------------------------------------------
	// Chord satisfied: the chording key is held throughout the pulse.
	// -------------------------------------------------------
	{
		UWorld* World = GIVEN(AnEmptyWorld());
		UControllablePlayer& Data = AND(AControllablePlayer(World));
		TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

		AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
		AND(UInputAction* ChordingActionPtr = AnInputAction(Data, ChordingAction, EInputActionValueType::Boolean));
		AND(AnInputAction(Data, ChordedAction, EInputActionValueType::Boolean));

		AND(AnActionIsMappedToAKey(Data, TestContext, ChordingAction, ChordKey));
		AND(AnActionIsMappedToAKey(Data, TestContext, ChordedAction, TestKey));

		UInputTriggerTap* TapTrigger = Cast<UInputTriggerTap>(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerTap>(), ChordedAction));
		check(TapTrigger);
		TapTrigger->TapReleaseTimeThreshold = FrameTime * TapWindowFrames;

		UInputTriggerChordAction* ChordTrigger = NewObject<UInputTriggerChordAction>();
		ChordTrigger->ChordAction = ChordingActionPtr;
		AND(ATriggerIsAppliedToAnAction(Data, ChordTrigger, ChordedAction));

		// Hold the chording key down first, then pulse the chorded (Tap) key within a single later tick.
		WHEN(AKeyIsActuated(Data, ChordKey));
		AND(InputIsTicked(Data, FrameTime));
		THEN(TestTrue(TEXT("Chording action triggers while its key is held"), FInputTestHelper::TestTriggered(Data, ChordingAction)));

		WHEN(AKeyIsActuated(Data, TestKey));
		AND(AKeyIsReleased(Data, TestKey));
		AND(InputIsTicked(Data, FrameTime));

		THEN(TestTrue(TEXT("Chorded Tap: Started fires when the chord is satisfied"), FInputTestHelper::TestStarted(Data, ChordedAction)));
		AND(TestTrue(TEXT("Chorded Tap: Triggered fires when the chord is satisfied"), FInputTestHelper::TestTriggered(Data, ChordedAction)));
		AND(TestTrue(TEXT("Chorded Tap: Completed fires when the chord is satisfied"), FInputTestHelper::TestCompleted(Data, ChordedAction)));
		AND(TestTrue(TEXT("Chorded Tap: Started fires before Triggered"), FInputTestHelper::GetStartedOrder(Data, ChordedAction) < FInputTestHelper::GetTriggeredOrder(Data, ChordedAction)));
		AND(TestTrue(TEXT("Chorded Tap: Triggered fires before Completed"), FInputTestHelper::GetTriggeredOrder(Data, ChordedAction) < FInputTestHelper::GetCompletedOrder(Data, ChordedAction)));
	}

	// -------------------------------------------------------
	// Chord NOT satisfied: the chording key is never pressed.
	// -------------------------------------------------------
	{
		UWorld* World = GIVEN(AnEmptyWorld());
		UControllablePlayer& Data = AND(AControllablePlayer(World));
		TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

		AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
		AND(UInputAction* ChordingActionPtr = AnInputAction(Data, ChordingAction, EInputActionValueType::Boolean));
		AND(AnInputAction(Data, ChordedAction, EInputActionValueType::Boolean));

		AND(AnActionIsMappedToAKey(Data, TestContext, ChordingAction, ChordKey));
		AND(AnActionIsMappedToAKey(Data, TestContext, ChordedAction, TestKey));

		UInputTriggerTap* TapTrigger = Cast<UInputTriggerTap>(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerTap>(), ChordedAction));
		check(TapTrigger);
		TapTrigger->TapReleaseTimeThreshold = FrameTime * TapWindowFrames;

		UInputTriggerChordAction* ChordTrigger = NewObject<UInputTriggerChordAction>();
		ChordTrigger->ChordAction = ChordingActionPtr;
		AND(ATriggerIsAppliedToAnAction(Data, ChordTrigger, ChordedAction));

		// Pulse the chorded (Tap) key without ever touching the chording key.
		WHEN(AKeyIsActuated(Data, TestKey));
		AND(AKeyIsReleased(Data, TestKey));
		AND(InputIsTicked(Data, FrameTime));

		THEN(TestFalse(TEXT("Chorded Tap: Triggered must not fire when the chord is not satisfied"), FInputTestHelper::TestTriggered(Data, ChordedAction)));
		AND(TestFalse(TEXT("Chorded Tap: Completed must not fire when the chord is not satisfied"), FInputTestHelper::TestCompleted(Data, ChordedAction)));
	}

	return true;
}

// ============================================================
// ChordBlocker trigger
// ============================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputTriggerChordBlockerTest, "Input.Triggers.Chords.Blocker", BasicTriggerExtTestFlags)

bool FInputTriggerChordBlockerTest::RunTest(const FString& Parameters)
{
	// Setup:
	//   MainAction  mapped to TestKey  with a ChordBlocker referencing ChordingAction.
	//   ChordingAction mapped to TestKey2 (no trigger - fires while held).
	//
	// Expected behavior:
	//   TestKey alone           -> MainAction fires (ChordingAction inactive, blocker not blocking)
	//   TestKey2 alone          -> ChordingAction fires, MainAction unaffected (not pressed)
	//   TestKey + TestKey2      -> ChordingAction fires, MainAction is BLOCKED
	//   TestKey2 released       -> MainAction fires again (blocker no longer blocking)

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));   // MainAction
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));  // ChordingAction

	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction2, TestKey2));

	// Add a Down (Explicit) trigger so the action is gated on key actuation.
	// Without an Explicit trigger, a Blocker-only action fires Triggered unconditionally
	// (bFoundExplicit=false, bAllImplicitsTriggered=true -> bTriggered=true always when not blocked).
	AND(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerDown>(), TestAction));

	// Apply ChordBlocker(ChordingAction) to MainAction (added after Down so its pointer stays valid)
	UInputTriggerChordBlocker* Blocker =
	AND(Cast<UInputTriggerChordBlocker>(ATriggerIsAppliedToAnAction(Data, NewObject<UInputTriggerChordBlocker>(), TestAction)));
	TestNotNull(TEXT("ChordBlocker created"), Blocker);
	Blocker->ChordAction = FInputTestHelper::FindAction(Data, TestAction2);
	TestNotNull(TEXT("ChordAction assigned to blocker"), Blocker->ChordAction.Get());

	// Test 1 - TestKey alone: MainAction fires, ChordingAction not active so blocker does not block
	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));
	AND(FInputTestHelper::TestNoTrigger(Data, TestAction2)); // ChordingAction not pressed

	// Test 2 - Press TestKey2 while TestKey is still held:
	//          ChordingAction activates -> blocker becomes active -> MainAction blocked
	WHEN(AKeyIsActuated(Data, TestKey2));
	AND(InputIsTicked(Data));
	THEN(HoldingKeyTriggersAction(Data, TestAction2));       // ChordingAction fires
	AND(FInputTestHelper::TestNoTrigger(Data, TestAction));  // MainAction is blocked

	// Test 3 - Hold both keys: MainAction continues to be blocked
	WHEN(InputIsTicked(Data));
	THEN(HoldingKeyTriggersAction(Data, TestAction2));
	AND(FInputTestHelper::TestNoTrigger(Data, TestAction));

	// Test 4 - Release TestKey2: ChordingAction stops -> blocker deactivates -> MainAction fires again
	WHEN(AKeyIsReleased(Data, TestKey2));
	AND(InputIsTicked(Data));
	THEN(HoldingKeyTriggersAction(Data, TestAction));        // MainAction unblocked

	// Test 5 - Release TestKey: MainAction completes
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(ReleasingKeyTriggersCompleted(Data, TestAction));

	return true;
}
