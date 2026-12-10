// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model/AIAwarenessViewFilter.h"
#include "Tests/AIAwarenessTestFixtures.h"
#include "Timing/AIAwarenessTrackEvents.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAwarenessInsights::Tests::TrackEvents
{
	/** A goal, a perception change, a heard stimulus and an alert change for agent 7, in time order. */
	FAIAwarenessTimeline MakeTrackTimeline()
	{
		FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();

		FAIAwarenessGoalRecord Goal;
		Goal.Time = 1.0;
		Goal.ObserverId = 7;
		Goal.NewGoalId = 100;
		Timeline.AddGoal(Goal);

		FAIAwarenessPerceptionStateRecord State;
		State.Time = 1.5;
		State.ObserverId = 7;
		State.TargetId = 100;
		Timeline.AddPerceptionState(State);

		Timeline.AddPerceived(MakePerceived(2.0, 7, 100, FVector::ZeroVector, true, SenseHeard));

		FAIAwarenessAlertLevelRecord Alert;
		Alert.Time = 3.0;
		Alert.ObserverId = 7;
		Alert.NewLevel = 3;
		Timeline.AddAlertLevel(Alert);
		return Timeline;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTrackEventsSortedTest, "AIAwareness.Track.EventsSortedByDepthThenTime", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTrackEventsSortedTest::RunTest(const FString& Parameters)
{
	const FAIAwarenessTimeline Timeline = UE::AIAwarenessInsights::Tests::TrackEvents::MakeTrackTimeline();
	const TArray<FAIAwarenessTrackEvent> Events = UE::AIAwarenessInsights::BuildAgentTrackEvents(Timeline, 7, 10.0);

	TestEqual(TEXT("Alert span + goal + perception + heard"), Events.Num(), 4);
	for (int32 Index = 1; Index < Events.Num(); ++Index)
	{
		const FAIAwarenessTrackEvent& Previous = Events[Index - 1];
		const FAIAwarenessTrackEvent& Current = Events[Index];
		const bool bOrdered = Previous.Depth < Current.Depth || (Previous.Depth == Current.Depth && Previous.StartTime <= Current.StartTime);
		TestTrue(FString::Printf(TEXT("Event %d ordered by depth then start time"), Index), bOrdered);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTrackExpiredStimulusTest, "AIAwareness.Track.ExpiredStimulusExcluded", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTrackExpiredStimulusTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	FAIAwarenessPerceivedRecord Expired = MakePerceived(2.0, 7, 100, FVector::ZeroVector);
	Expired.bSensed = false;
	Timeline.AddPerceived(Expired);

	const TArray<FAIAwarenessTrackEvent> Events = UE::AIAwarenessInsights::BuildAgentTrackEvents(Timeline, 7, 10.0);
	TestEqual(TEXT("Expired stimulus produces no event"), Events.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTrackFindEventTest, "AIAwareness.Track.FindEventByTime", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTrackFindEventTest::RunTest(const FString& Parameters)
{
	const FAIAwarenessTimeline Timeline = UE::AIAwarenessInsights::Tests::TrackEvents::MakeTrackTimeline();
	const TArray<FAIAwarenessTrackEvent> Events = UE::AIAwarenessInsights::BuildAgentTrackEvents(Timeline, 7, 10.0);

	const FAIAwarenessTrackEvent* AlertSpan = UE::AIAwarenessInsights::FindTrackEvent(Events, 0, 3.5, 3.5);
	if (TestNotNull(TEXT("Alert span found inside its range"), AlertSpan))
	{
		TestEqual(TEXT("Alert span start"), AlertSpan->StartTime, 3.0);
		TestEqual(TEXT("Alert span ends at session end"), AlertSpan->EndTime, 10.0);
	}

	const FAIAwarenessTrackEvent* Heard = UE::AIAwarenessInsights::FindTrackEvent(Events, 1, 1.9, 2.1);
	if (TestNotNull(TEXT("Instant event found by a window around it"), Heard))
	{
		TestEqual(TEXT("Heard event time"), Heard->StartTime, 2.0);
		TestEqual(TEXT("Heard event name"), Heard->Name, FString(TEXT("Heard")));
	}

	TestNull(TEXT("Nothing at depth 0 before the first alert change"), UE::AIAwarenessInsights::FindTrackEvent(Events, 0, 0.5, 0.5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTrackFindEventAtBoundaryTest, "AIAwareness.Track.FindEventAtSpanBoundary", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTrackFindEventAtBoundaryTest::RunTest(const FString& Parameters)
{
	FAIAwarenessTimeline Timeline = UE::AIAwarenessInsights::Tests::TrackEvents::MakeTrackTimeline();
	FAIAwarenessAlertLevelRecord Calm;
	Calm.Time = 5.0;
	Calm.ObserverId = 7;
	Calm.OldLevel = 3;
	Calm.NewLevel = 0;
	Timeline.AddAlertLevel(Calm);

	const TArray<FAIAwarenessTrackEvent> Events = UE::AIAwarenessInsights::BuildAgentTrackEvents(Timeline, 7, 10.0);

	// The spans [3, 5) and [5, 10) share t=5; a tooltip probes at the hovered span's start, so it must get the later one.
	const FAIAwarenessTrackEvent* AtBoundary = UE::AIAwarenessInsights::FindTrackEvent(Events, 0, 5.0, 5.0);
	if (TestNotNull(TEXT("Span found at the boundary"), AtBoundary))
	{
		TestEqual(TEXT("The span starting at the boundary"), AtBoundary->StartTime, 5.0);
		TestTrue(TEXT("Last span is open-ended"), AtBoundary->bOpenEnded);
	}

	const FAIAwarenessTrackEvent* First = UE::AIAwarenessInsights::FindTrackEvent(Events, 0, 3.0, 3.0);
	if (TestNotNull(TEXT("First span found at its start"), First))
	{
		TestEqual(TEXT("First span ends where the next starts"), First->EndTime, 5.0);
		TestFalse(TEXT("Closed span"), First->bOpenEnded);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTrackHiddenCategoryTest, "AIAwareness.Track.HiddenCategoryExcluded", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTrackHiddenCategoryTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	Timeline.AddPerceived(MakePerceived(1.0, 7, 0, FVector::ZeroVector, true, SenseHeard));
	Timeline.AddPerceived(MakePerceived(2.0, 7, 0, FVector::ZeroVector, true, SenseSeeing));

	FAIAwarenessPerceptionStateRecord SightState;
	SightState.Time = 2.1;
	SightState.ObserverId = 7;
	SightState.Cause = SenseSeeing;
	Timeline.AddPerceptionState(SightState);

	FAIAwarenessViewFilter Filter;
	Filter.SetCategoryVisible(TEXT("Sight"), false);

	const TArray<FAIAwarenessTrackEvent> Events = UE::AIAwarenessInsights::BuildAgentTrackEvents(Timeline, 7, 10.0, &Filter);
	if (TestEqual(TEXT("Only the hearing stimulus remains"), Events.Num(), 1))
	{
		TestEqual(TEXT("Remaining event is the heard stimulus"), Events[0].StartTime, 1.0);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
