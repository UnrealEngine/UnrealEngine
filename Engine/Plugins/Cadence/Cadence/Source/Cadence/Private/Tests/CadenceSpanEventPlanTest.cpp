// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Cadence.Unit.SpanEventPlan: the order a folded span raises one action's events in, and which release it raises after the step.

#include "CadencePlayerInput.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Cadence::Tests::Private::SpanEventPlan
{
	/** The plan's order as the events' names, for the messages. */
	static FString Describe(const FCadenceSpanEventPlan& Plan)
	{
		FString Text;
		for (const int32 Index : Plan.Order)
		{
			const TCHAR* Name = TEXT("?");
			switch (FCadenceSpanEventTimes::EventAt(Index))
			{
			case ETriggerEvent::Started: Name = TEXT("Started"); break;
			case ETriggerEvent::Ongoing: Name = TEXT("Ongoing"); break;
			case ETriggerEvent::Triggered: Name = TEXT("Triggered"); break;
			case ETriggerEvent::Canceled: Name = TEXT("Canceled"); break;
			case ETriggerEvent::Completed: Name = TEXT("Completed"); break;
			default: break;
			}
			Text += FString::Printf(TEXT("%s%s%s"), Text.IsEmpty() ? TEXT("") : TEXT(" "), Name, Plan.bAfterStep[Index] ? TEXT("(after)") : TEXT(""));
		}
		return Text;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceSpanEventPlanTest, "Cadence.Unit.SpanEventPlan", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceSpanEventPlanTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Tests::Private::SpanEventPlan;

	TestEqual(TEXT("Started is first in the firing order"), FCadenceSpanEventTimes::IndexOf(ETriggerEvent::Started), 0);
	TestEqual(TEXT("Completed is last"), FCadenceSpanEventTimes::IndexOf(ETriggerEvent::Completed), FCadenceSpanEventTimes::NumEvents - 1);
	TestEqual(TEXT("None is no event of a span"), FCadenceSpanEventTimes::IndexOf(ETriggerEvent::None), static_cast<int32>(INDEX_NONE));
	for (int32 Index = 0; Index < FCadenceSpanEventTimes::NumEvents; ++Index)
	{
		TestEqual(FString::Printf(TEXT("event %d maps back to its place"), Index), FCadenceSpanEventTimes::IndexOf(FCadenceSpanEventTimes::EventAt(Index)), Index);
	}

	/** A span of five frames, 10 to 14, each a fifth of its recorded time. */
	auto WeightBefore = [](uint64 Frame) { return static_cast<double>(Frame - 10) * 0.2; };
	auto Note = [&WeightBefore](FCadenceSpanEventTimes& Times, ETriggerEvent Event, uint64 Frame) { Times.Note(Event, Frame, WeightBefore(Frame), Frame); };

	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Triggered, 12);
		Note(Times, ETriggerEvent::Completed, 13);
		TestEqual(TEXT("held, then released: the level before the step, the release after it"), Describe(CadencePlanSpanEvents(Times, 1.0)), FString(TEXT("Triggered Completed(after)")));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Started, 11);
		Note(Times, ETriggerEvent::Triggered, 14);
		TestEqual(TEXT("pressed and held: everything before the step"), Describe(CadencePlanSpanEvents(Times, 1.0)), FString(TEXT("Started Triggered")));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Started, 14);
		Note(Times, ETriggerEvent::Triggered, 14);
		TestEqual(TEXT("pressed in the last frame: one frame's events keep the firing order"), Describe(CadencePlanSpanEvents(Times, 1.0)), FString(TEXT("Started Triggered")));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Started, 11);
		Note(Times, ETriggerEvent::Triggered, 12);
		Note(Times, ETriggerEvent::Completed, 13);
		TestEqual(TEXT("a tap: the press and its level before the step, the release after it"), Describe(CadencePlanSpanEvents(Times, 1.0)), FString(TEXT("Started Triggered Completed(after)")));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Triggered, 11);
		Note(Times, ETriggerEvent::Completed, 12);
		Note(Times, ETriggerEvent::Started, 13);
		Note(Times, ETriggerEvent::Triggered, 14);
		TestEqual(TEXT("released, then pressed again: the release first, nothing after the step, so the step runs held"), Describe(CadencePlanSpanEvents(Times, 1.0)), FString(TEXT("Completed Started Triggered")));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Started, 13);
		Note(Times, ETriggerEvent::Canceled, 12);
		Note(Times, ETriggerEvent::Triggered, 13);
		Note(Times, ETriggerEvent::Completed, 14);
		TestEqual(TEXT("canceled, pressed again and completed: the cancel before the press, only the completion after the step"), Describe(CadencePlanSpanEvents(Times, 1.0)), FString(TEXT("Canceled Started Triggered Completed(after)")));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Completed, 10);
		TestEqual(TEXT("held on entry and released in the first frame: before the step, which runs released"), Describe(CadencePlanSpanEvents(Times, 1.0)), FString(TEXT("Completed")));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Completed, 12);
		TestEqual(TEXT("held on entry and released before the span's half: before the step"), Describe(CadencePlanSpanEvents(Times, 1.0)), FString(TEXT("Completed")));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Completed, 13);
		TestEqual(TEXT("held on entry and released past the span's half: after the step, which runs held"), Describe(CadencePlanSpanEvents(Times, 1.0)), FString(TEXT("Completed(after)")));
	}
	{
		FCadenceSpanEventTimes Times;
		Times.Note(ETriggerEvent::Canceled, 12, 0.5, 12);
		TestEqual(TEXT("held on entry and canceled at the span's half exactly: after the step"), Describe(CadencePlanSpanEvents(Times, 1.0)), FString(TEXT("Canceled(after)")));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Completed, 14);
		TestEqual(TEXT("a span without recorded time has no half: before the step"), Describe(CadencePlanSpanEvents(Times, 0.0)), FString(TEXT("Completed")));
	}
	{
		/** The span's time counts its frames without a record: a release that is the span's only record can still lie late in it. */
		FCadenceSpanEventTimes Times;
		Times.Note(ETriggerEvent::Completed, 0, 0.6, 13);
		TestEqual(TEXT("a release that is the span's only record, three fifths into the span: after the step"), Describe(CadencePlanSpanEvents(Times, 1.0)), FString(TEXT("Completed(after)")));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Triggered, 12);
		Note(Times, ETriggerEvent::Completed, 13);
		TestEqual(TEXT("a button held and released past the span's half: the release after the step"), Describe(CadencePlanSpanEvents(Times, 1.0, /*bLevelCarriesTiming*/ false)), FString(TEXT("Triggered Completed(after)")));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Started, 10);
		Note(Times, ETriggerEvent::Triggered, 10);
		Note(Times, ETriggerEvent::Completed, 11);
		TestEqual(TEXT("a button tapped at the span's start: the release before the step, which runs released"), Describe(CadencePlanSpanEvents(Times, 1.0, /*bLevelCarriesTiming*/ false)), FString(TEXT("Started Triggered Completed")));
		TestEqual(TEXT("the same records of a stick: the release after the step, the mean level carrying how long it was held"), Describe(CadencePlanSpanEvents(Times, 1.0, /*bLevelCarriesTiming*/ true)), FString(TEXT("Started Triggered Completed(after)")));
	}
	{
		const FCadenceSpanEventPlan Plan = CadencePlanSpanEvents(FCadenceSpanEventTimes(), 1.0);
		TestEqual(TEXT("an action without records raises nothing"), Plan.Order.Num(), 0);
	}

	/** A later part of a step run in parts: whether the level its first part raised still stands, with everything raised before the step and with the ending release still to come. */
	const int32 Triggered = FCadenceSpanEventTimes::IndexOf(ETriggerEvent::Triggered);
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Started, 11);
		Note(Times, ETriggerEvent::Triggered, 14);
		const FCadenceSpanEventPlan Plan = CadencePlanSpanEvents(Times, 1.0);
		TestTrue(TEXT("pressed and held: the level stands"), CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ false) && CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ true));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Triggered, 12);
		Note(Times, ETriggerEvent::Completed, 13);
		const FCadenceSpanEventPlan Plan = CadencePlanSpanEvents(Times, 1.0);
		TestFalse(TEXT("held, then released, everything raised before the step: no level stands"), CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ false));
		TestTrue(TEXT("held, then released, the release still to come after the step: the level stands"), CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ true));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Completed, 12);
		Note(Times, ETriggerEvent::Started, 13);
		Note(Times, ETriggerEvent::Triggered, 14);
		const FCadenceSpanEventPlan Plan = CadencePlanSpanEvents(Times, 1.0);
		TestTrue(TEXT("released and pressed again: the level after the release stands"), CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ false) && CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ true));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Triggered, 11);
		Note(Times, ETriggerEvent::Completed, 12);
		Note(Times, ETriggerEvent::Started, 13);
		const FCadenceSpanEventPlan Plan = CadencePlanSpanEvents(Times, 1.0);
		TestFalse(TEXT("released and pressed again with no level since: the level from before the release does not stand"), CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ false) || CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ true));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Completed, 13);
		const FCadenceSpanEventPlan Plan = CadencePlanSpanEvents(Times, 1.0);
		TestFalse(TEXT("a level the span did not record does not stand"), CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ false) || CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ true));
	}
	{
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Ongoing, 11);
		Note(Times, ETriggerEvent::Triggered, 13);
		const FCadenceSpanEventPlan Plan = CadencePlanSpanEvents(Times, 1.0);
		const int32 Ongoing = FCadenceSpanEventTimes::IndexOf(ETriggerEvent::Ongoing);
		TestFalse(TEXT("ongoing, then triggered: the Ongoing the action left does not stand"), CadenceSpanLevelStands(Times, Plan, Ongoing, /*bEndReleasePending*/ false) || CadenceSpanLevelStands(Times, Plan, Ongoing, /*bEndReleasePending*/ true));
		TestTrue(TEXT("ongoing, then triggered: the Triggered stands"), CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ false) && CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ true));
	}
	{
		/** No binding recorded the release between the two activations. */
		FCadenceSpanEventTimes Times;
		Note(Times, ETriggerEvent::Triggered, 11);
		Note(Times, ETriggerEvent::Started, 13);
		const FCadenceSpanEventPlan Plan = CadencePlanSpanEvents(Times, 1.0);
		TestFalse(TEXT("held, then pressed again with no level since: the level of the activation before does not stand"), CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ false) || CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ true));
	}
	{
		/** Records in one frame, in the order two components' bindings ran: the level's, then the press'. */
		FCadenceSpanEventTimes Times;
		Times.Note(ETriggerEvent::Triggered, 5, 0.4, 12);
		Times.Note(ETriggerEvent::Started, 6, 0.4, 12);
		const FCadenceSpanEventPlan Plan = CadencePlanSpanEvents(Times, 1.0);
		TestTrue(TEXT("a press recorded after its own level in the same frame: the level stands"), CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ false) && CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ true));
	}
	{
		/** The level's frame was left no time, so the press a frame later has the same span time before it: another activation all the same. */
		FCadenceSpanEventTimes Times;
		Times.Note(ETriggerEvent::Triggered, 5, 0.2, 11);
		Times.Note(ETriggerEvent::Started, 6, 0.2, 12);
		const FCadenceSpanEventPlan Plan = CadencePlanSpanEvents(Times, 1.0);
		TestFalse(TEXT("held in a frame left no time, then pressed again a frame later: the level of the activation before does not stand"), CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ false) || CadenceSpanLevelStands(Times, Plan, Triggered, /*bEndReleasePending*/ true));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
