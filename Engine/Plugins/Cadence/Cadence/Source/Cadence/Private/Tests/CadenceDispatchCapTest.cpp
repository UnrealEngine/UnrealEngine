// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadencePhysicsPacing.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceDispatchCapForTest, "Cadence.Unit.Pacing.DispatchCapFor", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceDispatchCapForTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("nothing in flight dispatches the whole allowance"), UE::Cadence::Pacing::DispatchStepCapFor(3, 0), 3);
	TestEqual(TEXT("one task in flight takes one step of it"), UE::Cadence::Pacing::DispatchStepCapFor(3, 1), 2);
	TestEqual(TEXT("two tasks in flight take two"), UE::Cadence::Pacing::DispatchStepCapFor(3, 2), 1);
	TestEqual(TEXT("as many in flight as the allowance dispatches nothing"), UE::Cadence::Pacing::DispatchStepCapFor(3, 3), 0);
	TestEqual(TEXT("more in flight than the allowance still dispatches nothing"), UE::Cadence::Pacing::DispatchStepCapFor(3, 5), 0);
	TestEqual(TEXT("a negative count means nothing in flight"), UE::Cadence::Pacing::DispatchStepCapFor(3, -1), 3);
	TestEqual(TEXT("an allowance of 0 dispatches nothing"), UE::Cadence::Pacing::DispatchStepCapFor(0, 0), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceForwardDeltaUnderCapTest, "Cadence.Unit.Pacing.ForwardDeltaUnderCap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceForwardDeltaUnderCapTest::RunTest(const FString& Parameters)
{
	const double Step = 1.0 / 30.0;
	TestEqual(TEXT("no cap keeps the delta"), UE::Cadence::Pacing::ForwardDeltaUnderCap(0.05, 0.01, Step, INDEX_NONE), 0.05);
	/** 0.01 carried plus 0.05 asks for one step: a cap of 1 runs it, a cap of 0 drops it. */
	TestEqual(TEXT("a cap that fits the request keeps the delta"), UE::Cadence::Pacing::ForwardDeltaUnderCap(0.05, 0.01, Step, 1), 0.05);
	TestEqual(TEXT("a cap of 0 removes the dropped step"), UE::Cadence::Pacing::ForwardDeltaUnderCap(0.05, 0.01, Step, 0), 0.05 - Step);
	/** A 410 ms hitch asks for 12 steps at 30 Hz: a cap of 3 runs three, so the handlers integrate the delta less the nine that never run. */
	TestEqual(TEXT("a hitch under a cap of 3 integrates three steps' worth"), UE::Cadence::Pacing::ForwardDeltaUnderCap(0.41, 0.0, Step, 3), 0.41 - 9.0 * Step);
	/** A whole step with half a step carried asks for one: a cap of 0 drops it and the delta is 0, not negative and not "unavailable". */
	TestEqual(TEXT("a dropped whole step leaves zero"), UE::Cadence::Pacing::ForwardDeltaUnderCap(Step, 0.5 * Step, Step, 0), 0.0);
	TestEqual(TEXT("never below zero"), UE::Cadence::Pacing::ForwardDeltaUnderCap(0.4 * Step, 0.9 * Step, Step, 0), 0.0);
	/** A cap of 1 under a step and a half: the step runs, the carry stands, the delta is whole. */
	TestEqual(TEXT("a cap of 1 under a request of 1 keeps the delta"), UE::Cadence::Pacing::ForwardDeltaUnderCap(1.5 * Step, 0.0, Step, 1), 1.5 * Step);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceCappedEndPositionTest, "Cadence.Unit.Pacing.CappedEndPosition", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceCappedEndPositionTest::RunTest(const FString& Parameters)
{
	const double Step = 1.0 / 30.0;
	TestEqual(TEXT("no cap ends at the accumulator's position"), UE::Cadence::Pacing::CappedEndPosition(0.5 * Step, 1.3 * Step, Step, INDEX_NONE), 1.8);
	/** 0.9 carried plus 0.4 crosses a step boundary; with a cap of 0 the step is dropped and the frame ends where it started, not at the wrapped 0.3. */
	TestEqual(TEXT("a zero cap across a boundary ends at the start"), UE::Cadence::Pacing::CappedEndPosition(0.9 * Step, 0.4 * Step, Step, 0), 0.9);
	/** 0.5 carried plus 1.3 asks for one step; dropped, the remaining 0.3 still moves the frame to 0.8. */
	TestEqual(TEXT("a zero cap keeps the remainder past the dropped step"), UE::Cadence::Pacing::CappedEndPosition(0.5 * Step, 1.3 * Step, Step, 0), 0.8);
	/** 0.9 carried plus 1.6 asks for two steps; a cap of 1 runs one, so the frame ends 0.6 past the start at 1.5. */
	TestEqual(TEXT("a cap of 1 under a request of 2 ends one step short"), UE::Cadence::Pacing::CappedEndPosition(0.9 * Step, 1.6 * Step, Step, 1), 1.5);
	/** A 410 ms hitch asks for 12 steps at 30 Hz; a cap of 3 ends at 3.3. */
	TestEqual(TEXT("a hitch under a cap of 3 ends three steps in"), UE::Cadence::Pacing::CappedEndPosition(0.0, 0.41, Step, 3), 3.3);
	TestEqual(TEXT("no fixed step ends nowhere"), UE::Cadence::Pacing::CappedEndPosition(0.5, 0.5, 0.0, 3), 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceRequestedStepsTest, "Cadence.Unit.Pacing.RequestedSteps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceRequestedStepsTest::RunTest(const FString& Parameters)
{
	const double Step = 1.0 / 30.0;
	TestEqual(TEXT("no fixed step asks for none"), UE::Cadence::Pacing::RequestedSteps(0.5, 0.5, 0.0), 0);
	TestEqual(TEXT("less than a step asks for none"), UE::Cadence::Pacing::RequestedSteps(0.2 * Step, 0.5 * Step, Step), 0);
	TestEqual(TEXT("a step and a half asks for one"), UE::Cadence::Pacing::RequestedSteps(0.5 * Step, 1.0 * Step, Step), 1);
	TestEqual(TEXT("a 410 ms hitch asks for twelve"), UE::Cadence::Pacing::RequestedSteps(0.0, 0.41, Step), 12);
	/** The solver's arithmetic: a float accumulator plus a float delta, floored by the float step; the count matches it at a boundary whichever way the floats fall. */
	const float Accumulated = static_cast<float>(0.3 * Step) + static_cast<float>(0.7 * Step);
	TestEqual(TEXT("a boundary rounds as the solver rounds"), UE::Cadence::Pacing::RequestedSteps(0.3 * Step, 0.7 * Step, Step), FMath::FloorToInt32(Accumulated / static_cast<float>(Step)));
	return true;
}

#endif
