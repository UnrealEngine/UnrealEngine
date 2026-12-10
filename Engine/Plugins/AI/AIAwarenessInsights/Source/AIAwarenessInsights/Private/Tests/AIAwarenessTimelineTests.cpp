// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/AIAwarenessTestFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAwarenessInsights::Tests::TimelineTests
{
	constexpr uint64 PlayerId = 100;
	constexpr uint64 NpcId = 7;

	FAIAwarenessAlertLevelRecord MakeAlert(double Time, uint64 ObserverId, uint8 OldLevel, uint8 NewLevel, const FVector& Location = FVector::ZeroVector)
	{
		FAIAwarenessAlertLevelRecord Record;
		Record.Time = Time;
		Record.ObserverId = ObserverId;
		Record.OldLevel = OldLevel;
		Record.NewLevel = NewLevel;
		Record.Location = Location;
		return Record;
	}

	FAIAwarenessMeterRecord MakeMeter(double Time, uint64 ObserverId, float OldValue, float NewValue)
	{
		FAIAwarenessMeterRecord Record;
		Record.Time = Time;
		Record.ObserverId = ObserverId;
		Record.OldValue = OldValue;
		Record.NewValue = NewValue;
		return Record;
	}

	FAIAwarenessPerceptionStateRecord MakePerceptionState(double Time, uint64 ObserverId, uint64 TargetId, uint8 OldState, uint8 NewState, uint8 Cause = SenseHeard)
	{
		FAIAwarenessPerceptionStateRecord Record;
		Record.Time = Time;
		Record.ObserverId = ObserverId;
		Record.TargetId = TargetId;
		Record.Cause = Cause;
		Record.OldState = OldState;
		Record.NewState = NewState;
		return Record;
	}

	/** Index into GetNoises() each Perceived record was correlated with, in time order. */
	TArray<int32> GetNoiseIndices(const FAIAwarenessTimeline& Timeline)
	{
		TArray<int32> NoiseIndices;
		Timeline.EnumeratePerceivedInRange(0.0, 100.0, [&NoiseIndices](const FAIAwarenessPerceivedRecord& Record) { NoiseIndices.Add(Record.NoiseIndex); });
		return NoiseIndices;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineNameTableLookupTest, "AIAwareness.Timeline.NameTableLookup", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineNameTableLookupTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	Timeline.AddNameTableEntry(TEXT("AlertLevel"), 3, TEXT("Threatened"), 3);
	Timeline.AddNameTableEntry(TEXT("AlertLevel"), 1, TEXT("Suspicious"), 1);
	Timeline.AddNameTableEntry(TEXT("AlertLevel"), 2, TEXT("LostTarget"), 2);

	TestEqual(TEXT("Known name"), Timeline.GetName(TEXT("AlertLevel"), 3), FString(TEXT("Threatened")));
	TestEqual(TEXT("Known order"), Timeline.GetOrder(TEXT("AlertLevel"), 3), uint8(3));
	TestEqual(TEXT("Unknown value falls back to number"), Timeline.GetName(TEXT("AlertLevel"), 9), FString(TEXT("9")));

	TArray<FString> Names;
	Timeline.EnumerateNames(TEXT("AlertLevel"), [&Names](uint8, const FString& Name, uint8) { Names.Add(Name); });
	TestEqual(TEXT("Names enumerated by Order"), Names, TArray<FString>({ TEXT("Suspicious"), TEXT("LostTarget"), TEXT("Threatened") }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineUnknownAgentTest, "AIAwareness.Timeline.UnknownAgentFallsBackToHexId", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineUnknownAgentTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	TestEqual(TEXT("Unknown agent"), Timeline.GetAgentDisplayName(0xABC), FString(TEXT("0xABC")));

	AddAgent(Timeline, 0xABC, TEXT("Guard_3"), UE::AIAwarenessInsights::SourceKinds::NPC);
	TestEqual(TEXT("Known agent"), Timeline.GetAgentDisplayName(0xABC), FString(TEXT("Guard_3")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineValueAtTimeTest, "AIAwareness.Timeline.ValueAtTime", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineValueAtTimeTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::TimelineTests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	Timeline.AddAlertLevel(MakeAlert(1.0, NpcId, 0, 1, FVector(10.0, 0.0, 0.0)));
	Timeline.AddAlertLevel(MakeAlert(2.0, NpcId, 1, 3, FVector(20.0, 0.0, 0.0)));
	Timeline.AddMeter(MakeMeter(1.0, NpcId, 0.0f, 0.4f));
	Timeline.AddMeter(MakeMeter(2.0, NpcId, 0.4f, 0.8f));

	TestNull(TEXT("No alert level before the first change"), Timeline.FindAlertLevelAt(NpcId, 0.5));
	TestFalse(TEXT("No meter before the first change"), Timeline.GetMeterAt(NpcId, 0.5).IsSet());

	const FAIAwarenessAlertLevelRecord* Between = Timeline.FindAlertLevelAt(NpcId, 1.5);
	if (TestNotNull(TEXT("Alert level between changes"), Between))
	{
		TestEqual(TEXT("Level between changes"), Between->NewLevel, uint8(1));
		TestEqual(TEXT("Location between changes"), Between->Location, FVector(10.0, 0.0, 0.0));
	}
	TestEqual(TEXT("Meter between changes"), Timeline.GetMeterAt(NpcId, 1.5).Get(-1.f), 0.4f);

	const FAIAwarenessAlertLevelRecord* AtSecond = Timeline.FindAlertLevelAt(NpcId, 2.0);
	if (TestNotNull(TEXT("Alert level at a change"), AtSecond))
	{
		TestEqual(TEXT("A change applies from its own time"), AtSecond->NewLevel, uint8(3));
	}
	TestEqual(TEXT("Meter at a change"), Timeline.GetMeterAt(NpcId, 2.0).Get(-1.f), 0.8f);

	TestNull(TEXT("Other agent"), Timeline.FindAlertLevelAt(8, 2.0));
	TestFalse(TEXT("Other agent's meter"), Timeline.GetMeterAt(8, 2.0).IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineUnknownNoiseListenerTest, "AIAwareness.Timeline.ListenerForUnknownNoiseIsDropped", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineUnknownNoiseListenerTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	FAIAwarenessNoiseListenerRecord Listener;
	Listener.ListenerId = 7;

	TestFalse(TEXT("Unknown noise id rejected"), Timeline.AddNoiseListener(42, Listener));
	TestEqual(TEXT("No noise created"), Timeline.GetNoises().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineNoiseCorrelationTest, "AIAwareness.Timeline.NoiseCorrelation", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineNoiseCorrelationTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::TimelineTests;
	{
		FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
		Timeline.AddNoise(MakeNoise(1, 1.0, PlayerId, FVector::ZeroVector, NpcId));
		Timeline.AddPerceived(MakePerceived(1.3, NpcId, PlayerId, FVector::ZeroVector));
		Timeline.AddPerceived(MakePerceived(1.3, NpcId, PlayerId, FVector(500.0, 0.0, 0.0)));
		Timeline.AddPerceived(MakePerceived(1.3, 8, PlayerId, FVector::ZeroVector));
		Timeline.AddPerceived(MakePerceived(1.3, NpcId, PlayerId, FVector::ZeroVector, true, SenseSeeing));
		Timeline.AddPerceived(MakePerceived(6.5, NpcId, PlayerId, FVector::ZeroVector));

		const TArray<int32> NoiseIndices = GetNoiseIndices(Timeline);
		if (TestEqual(TEXT("Five perceived records"), NoiseIndices.Num(), 5))
		{
			TestEqual(TEXT("Matching listener and location"), NoiseIndices[0], 0);
			TestEqual(TEXT("Different location"), NoiseIndices[1], INDEX_NONE);
			TestEqual(TEXT("Observer was not a listener"), NoiseIndices[2], INDEX_NONE);
			TestEqual(TEXT("Seeing the noise maker is not hearing its noise"), NoiseIndices[3], INDEX_NONE);
			TestEqual(TEXT("Outside the correlation window"), NoiseIndices[4], INDEX_NONE);
		}
	}
	{
		FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
		Timeline.AddNoise(MakeNoise(1, 1.0, PlayerId, FVector::ZeroVector, NpcId));
		Timeline.AddNoise(MakeNoise(2, 2.0, PlayerId, FVector::ZeroVector, NpcId));
		Timeline.AddNoise(MakeNoise(3, 3.0, PlayerId, FVector::ZeroVector, NpcId));
		Timeline.AddPerceived(MakePerceived(2.5, NpcId, PlayerId, FVector::ZeroVector));
		TestEqual(TEXT("Most recent noise before the stimulus"), GetNoiseIndices(Timeline), TArray<int32>({ 1 }));
	}
	{
		// The observer was a candidate for the noise but did not hear it (e.g. out of range).
		FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
		Timeline.AddNoise(MakeNoise(1, 1.0, PlayerId, FVector::ZeroVector, NpcId, TEXT("Footstep"), 0));
		Timeline.AddPerceived(MakePerceived(1.3, NpcId, PlayerId, FVector::ZeroVector));
		TestEqual(TEXT("Not correlated to a noise the observer did not hear"), GetNoiseIndices(Timeline), TArray<int32>({ INDEX_NONE }));
	}
	{
		// Two noises from the same place: the stimulus belongs to the one with its tag, even if another came later.
		FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
		Timeline.AddNoise(MakeNoise(1, 1.0, PlayerId, FVector::ZeroVector, NpcId, TEXT("Footstep")));
		Timeline.AddNoise(MakeNoise(2, 1.1, PlayerId, FVector::ZeroVector, NpcId, TEXT("Gunshot")));
		Timeline.AddPerceived(MakePerceived(1.3, NpcId, PlayerId, FVector::ZeroVector));
		TestEqual(TEXT("Correlated to the noise with the stimulus' tag"), GetNoiseIndices(Timeline), TArray<int32>({ 0 }));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineSummaryCountsTest, "AIAwareness.Timeline.SummaryCounts", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineSummaryCountsTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::TimelineTests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	const TCHAR* LevelNames[] = { TEXT("Unaware"), TEXT("Suspicious"), TEXT("LostTarget"), TEXT("Threatened") };
	for (uint8 Level = 0; Level < 4; ++Level)
	{
		Timeline.AddNameTableEntry(TEXT("AlertLevel"), Level, LevelNames[Level], Level);
	}

	Timeline.AddNoise(MakeNoise(1, 1.0, PlayerId, FVector::ZeroVector, NpcId, TEXT("Footstep"), 1));
	Timeline.AddNoise(MakeNoise(2, 1.05, PlayerId, FVector(9000.0, 0.0, 0.0), 0, TEXT("Gunshot"), 0));
	Timeline.AddPerceived(MakePerceived(1.1, NpcId, PlayerId, FVector::ZeroVector, true));
	Timeline.AddPerceived(MakePerceived(1.15, 9, PlayerId, FVector::ZeroVector, false));
	Timeline.AddPerceived(MakePerceived(1.18, NpcId, PlayerId, FVector::ZeroVector, true, SenseSeeing));
	Timeline.AddPerceived(MakePerceived(1.19, NpcId, PlayerId, FVector::ZeroVector, true, SenseSeen));
	Timeline.AddAlertLevel(MakeAlert(1.2, NpcId, 0, 1));
	Timeline.AddAlertLevel(MakeAlert(4.0, NpcId, 1, 3));
	// Already threatened when the trace started; it only calms down.
	Timeline.AddAlertLevel(MakeAlert(4.5, 10, 3, 1));

	const FAIAwarenessSummary Summary = Timeline.ComputeSummary();
	TestEqual(TEXT("NoiseCount"), Summary.NoiseCount, 2);
	TestEqual(TEXT("HeardNoiseCount"), Summary.HeardNoiseCount, 1);
	TestEqual(TEXT("Hearing stimuli"), Summary.StimulusCountByCategory.FindRef(TEXT("Hearing")), 2);
	TestEqual(TEXT("Sight stimuli"), Summary.StimulusCountByCategory.FindRef(TEXT("Sight")), 2);
	TestEqual(TEXT("IgnoredNonGoalCount"), Summary.IgnoredNonGoalCount, 1);
	TestEqual(TEXT("Agents peaking at Threatened, including one already there"), Summary.AgentsPeakingAtLevel.FindRef(3), 2);
	TestEqual(TEXT("Agents peaking at Suspicious"), Summary.AgentsPeakingAtLevel.FindRef(1), 0);
	TestEqual(TEXT("Peak of the NPC already threatened (as shown in the NPC list)"), Timeline.GetPeakAlertLevel(10).Get(0), uint8(3));
	TestFalse(TEXT("No peak without changes"), Timeline.GetPeakAlertLevel(PlayerId).IsSet());
	if (TestTrue(TEXT("Time to max level is set"), Summary.FirstStimulusToFirstMaxLevelSeconds.IsSet()))
	{
		TestEqual(TEXT("First stimulus to Threatened"), Summary.FirstStimulusToFirstMaxLevelSeconds.GetValue(), 2.9, 1e-6);
	}
	if (TestEqual(TEXT("One escalating tag"), Summary.TopEscalatingTags.Num(), 1))
	{
		TestEqual(TEXT("Escalating tag"), Summary.TopEscalatingTags[0].Key, FString(TEXT("Footstep")));
		TestEqual(TEXT("Escalating tag count"), Summary.TopEscalatingTags[0].Value, 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelinePerceptionEscalationTest, "AIAwareness.Timeline.PerceptionStateEscalation", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelinePerceptionEscalationTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::TimelineTests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	Timeline.AddNameTableEntry(UE::AIAwarenessInsights::NameDomains::PerceptionState, 0, TEXT("Unaware"), 0);
	Timeline.AddNameTableEntry(UE::AIAwarenessInsights::NameDomains::PerceptionState, 1, TEXT("Aware"), 1);

	// Increase inside the window: the noise escalated.
	Timeline.AddNoise(MakeNoise(1, 1.0, PlayerId, FVector::ZeroVector, NpcId, TEXT("Footstep")));
	Timeline.AddPerceptionState(MakePerceptionState(1.5, NpcId, PlayerId, 0, 1));
	// Decrease inside the window: not an escalation.
	Timeline.AddNoise(MakeNoise(2, 10.0, PlayerId, FVector::ZeroVector, NpcId, TEXT("Door")));
	Timeline.AddPerceptionState(MakePerceptionState(10.5, NpcId, PlayerId, 1, 0));
	// Increase after the window: not caused by the noise.
	Timeline.AddNoise(MakeNoise(3, 20.0, PlayerId, FVector::ZeroVector, NpcId, TEXT("Shout")));
	Timeline.AddPerceptionState(MakePerceptionState(22.0, NpcId, PlayerId, 0, 1));
	// Increase inside the window caused by sight: the NPC saw the noise maker; the noise did not escalate.
	Timeline.AddNoise(MakeNoise(4, 30.0, PlayerId, FVector::ZeroVector, NpcId, TEXT("Glass")));
	Timeline.AddPerceptionState(MakePerceptionState(30.5, NpcId, PlayerId, 0, 1, SenseSeeing));

	const FAIAwarenessSummary Summary = Timeline.ComputeSummary();
	if (TestEqual(TEXT("Only the hearing-caused increase inside the window escalates"), Summary.TopEscalatingTags.Num(), 1))
	{
		TestEqual(TEXT("Escalating tag"), Summary.TopEscalatingTags[0].Key, FString(TEXT("Footstep")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineAlertEscalationTargetTest, "AIAwareness.Timeline.AlertEscalationMatchesTarget", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineAlertEscalationTargetTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::TimelineTests;
	constexpr uint64 OtherActorId = 20;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();

	// Escalated while targeting someone else: not caused by the player's footstep.
	Timeline.AddNoise(MakeNoise(1, 1.0, PlayerId, FVector::ZeroVector, NpcId, TEXT("Footstep")));
	FAIAwarenessAlertLevelRecord Other = MakeAlert(1.5, NpcId, 0, 1);
	Other.CurrentTargetId = OtherActorId;
	Timeline.AddAlertLevel(Other);
	// Escalated while targeting the noise maker, or with no target: caused by the noise.
	Timeline.AddNoise(MakeNoise(2, 10.0, PlayerId, FVector::ZeroVector, NpcId, TEXT("Door")));
	FAIAwarenessAlertLevelRecord Matching = MakeAlert(10.5, NpcId, 1, 2);
	Matching.CurrentTargetId = PlayerId;
	Timeline.AddAlertLevel(Matching);
	Timeline.AddNoise(MakeNoise(3, 20.0, PlayerId, FVector::ZeroVector, NpcId, TEXT("Shout")));
	Timeline.AddAlertLevel(MakeAlert(20.5, NpcId, 2, 3));

	const FAIAwarenessSummary Summary = Timeline.ComputeSummary();
	TArray<FString> Tags;
	for (const TPair<FString, int32>& Pair : Summary.TopEscalatingTags)
	{
		Tags.Add(Pair.Key);
	}
	TestEqual(TEXT("Only the escalations matching the noise maker"), Tags, TArray<FString>({ TEXT("Door"), TEXT("Shout") }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineUnnamedAlertLevelsTest, "AIAwareness.Timeline.SummaryWithoutAlertLevelNames", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineUnnamedAlertLevelsTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::TimelineTests;

	// No AlertLevel name table; the NPC was already at level 3 and only calms down.
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	Timeline.AddPerceived(MakePerceived(1.0, NpcId, PlayerId, FVector::ZeroVector));
	Timeline.AddAlertLevel(MakeAlert(2.0, NpcId, 3, 1));

	const FAIAwarenessSummary Summary = Timeline.ComputeSummary();
	TestFalse(TEXT("No transition into the highest level, so no time to it"), Summary.FirstStimulusToFirstMaxLevelSeconds.IsSet());
	TestEqual(TEXT("Peaks at the old level"), Summary.AgentsPeakingAtLevel.FindRef(3), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineExpiredStimuliTest, "AIAwareness.Timeline.ExpiredStimuliNotCounted", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineExpiredStimuliTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::TimelineTests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	Timeline.AddNoise(MakeNoise(1, 1.0, PlayerId, FVector::ZeroVector, NpcId));
	Timeline.AddPerceived(MakePerceived(1.2, NpcId, PlayerId, FVector::ZeroVector, true));

	// Perception re-broadcasts a stimulus with bSensed == false when it expires; it is not a new hearing.
	FAIAwarenessPerceivedRecord Expired = MakePerceived(3.0, NpcId, PlayerId, FVector::ZeroVector, false);
	Expired.bSensed = false;
	Timeline.AddPerceived(Expired);

	const FAIAwarenessSummary Summary = Timeline.ComputeSummary();
	TestEqual(TEXT("Only the sensed stimulus counts"), Summary.StimulusCountByCategory.FindRef(TEXT("Hearing")), 1);
	TestEqual(TEXT("Expired stimulus is not an ignored one"), Summary.IgnoredNonGoalCount, 0);

	const TArray<int32> NoiseIndices = GetNoiseIndices(Timeline);
	if (TestEqual(TEXT("Both records kept"), NoiseIndices.Num(), 2))
	{
		TestEqual(TEXT("Expired stimulus not correlated to a noise"), NoiseIndices[1], INDEX_NONE);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineFirstAwarenessEventTest, "AIAwareness.Timeline.FirstAwarenessEventTime", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineFirstAwarenessEventTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::TimelineTests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	TestFalse(TEXT("Empty timeline has no first event"), Timeline.GetFirstAwarenessEventTime().IsSet());

	// Noises alone are not awareness events, and neither is an expired stimulus.
	Timeline.AddNoise(MakeNoise(1, 0.5, PlayerId, FVector::ZeroVector, NpcId));
	FAIAwarenessPerceivedRecord Expired = MakePerceived(1.0, NpcId, PlayerId, FVector(500.0, 0.0, 0.0));
	Expired.bSensed = false;
	Timeline.AddPerceived(Expired);
	TestFalse(TEXT("Noise and expired stimulus only"), Timeline.GetFirstAwarenessEventTime().IsSet());

	Timeline.AddPerceived(MakePerceived(1.5, NpcId, PlayerId, FVector::ZeroVector));
	FAIAwarenessGoalRecord Goal;
	Goal.Time = 2.0;
	Goal.ObserverId = 8;
	Timeline.AddGoal(Goal);
	Timeline.AddAlertLevel(MakeAlert(3.0, NpcId, 0, 1));

	TestEqual(TEXT("Earliest sensed stimulus"), Timeline.GetFirstAwarenessEventTime().Get(-1.0), 1.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineStimulusCategoryTest, "AIAwareness.Timeline.StimulusCategoryLookup", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineStimulusCategoryTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	TestEqual(TEXT("Heard is hearing"), Timeline.GetStimulusCategory(SenseHeard), FString(TEXT("Hearing")));
	TestEqual(TEXT("Seeing is sight"), Timeline.GetStimulusCategory(SenseSeeing), FString(TEXT("Sight")));
	TestEqual(TEXT("Lost sight is sight"), Timeline.GetStimulusCategory(SenseSeen), FString(TEXT("Sight")));

	// Without a category entry the sense's own name, or its number, is the category.
	TestEqual(TEXT("Uncategorized sense uses its number"), Timeline.GetStimulusCategory(9), FString(TEXT("9")));
	Timeline.AddNameTableEntry(UE::AIAwarenessInsights::NameDomains::StimType, 9, TEXT("Smell"), 9);
	TestEqual(TEXT("Uncategorized sense uses its name"), Timeline.GetStimulusCategory(9), FString(TEXT("Smell")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineCategoriesInDataTest, "AIAwareness.Timeline.CategoriesPresentInData", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineCategoriesInDataTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::TimelineTests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	Timeline.AddNoise(MakeNoise(1, 1.0, PlayerId, FVector::ZeroVector, NpcId));
	Timeline.AddPerceived(MakePerceived(2.0, NpcId, PlayerId, FVector::ZeroVector, true, SenseSeeing));

	TArray<FString> Categories;
	Timeline.EnumerateStimulusCategories([&Categories](const FString& Category) { Categories.Add(Category); });

	// Noises make Hearing present; Damage is in the table but has no data.
	TestEqual(TEXT("Only categories with data, sorted"), Categories, TArray<FString>({ TEXT("Hearing"), TEXT("Sight") }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineSourceKindTest, "AIAwareness.Timeline.SourceKind", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineSourceKindTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::TimelineTests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	AddAgent(Timeline, PlayerId, TEXT("PlayerOne"), UE::AIAwarenessInsights::SourceKinds::Player);
	AddAgent(Timeline, NpcId, TEXT("Guard_7"), UE::AIAwarenessInsights::SourceKinds::NPC, TEXT("PatrolModel"));
	// Any awareness model can drive an NPC; Kind alone decides.
	AddAgent(Timeline, 11, TEXT("Guard_11"), UE::AIAwarenessInsights::SourceKinds::NPC, TEXT("Other"));
	AddAgent(Timeline, 12, TEXT("NoKind"), TEXT(""), TEXT("PatrolModel"));

	TestEqual(TEXT("Player"), Timeline.GetSourceKind(PlayerId), FString(TEXT("Player")));
	TestEqual(TEXT("NPC"), Timeline.GetSourceKind(NpcId), FString(TEXT("NPC")));
	TestEqual(TEXT("Unknown actor (e.g. projectile)"), Timeline.GetSourceKind(999), FString(TEXT("Other")));
	TestEqual(TEXT("Empty kind"), Timeline.GetSourceKind(12), FString(TEXT("Other")));

	TestTrue(TEXT("NPC is an awareness agent"), Timeline.IsAwarenessAgent(NpcId));
	TestTrue(TEXT("NPC with another model is an awareness agent"), Timeline.IsAwarenessAgent(11));
	TestFalse(TEXT("Player is not an awareness agent"), Timeline.IsAwarenessAgent(PlayerId));
	TestFalse(TEXT("Unknown actor is not an awareness agent"), Timeline.IsAwarenessAgent(999));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTimelineSourceKindsInDataTest, "AIAwareness.Timeline.SourceKindsPresentInData", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessTimelineSourceKindsInDataTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::TimelineTests;
	FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
	AddAgent(Timeline, PlayerId, TEXT("PlayerOne"), UE::AIAwarenessInsights::SourceKinds::Player);
	AddAgent(Timeline, 20, TEXT("Hound_20"), TEXT("Animal"));
	AddAgent(Timeline, 50, TEXT("Alpha"), UE::AIAwarenessInsights::SourceKinds::Group);
	Timeline.AddNoise(MakeNoise(1, 1.0, 999, FVector::ZeroVector, 0, TEXT("ProjectileImpact")));
	Timeline.AddPerceived(MakePerceived(2.0, NpcId, 20, FVector::ZeroVector, true, SenseSeeing));
	Timeline.AddPerceived(MakePerceived(2.0, NpcId, 50, FVector::ZeroVector, true, SenseSeeing));
	Timeline.AddPerceived(MakePerceived(3.0, NpcId, PlayerId, FVector::ZeroVector, true, SenseSeeing));
	// A target known only from sharing.
	AddAgent(Timeline, 30, TEXT("Drone_30"), TEXT("Drone"));
	FAIAwarenessShareRecord Share;
	Share.Time = 4.0;
	Share.ReceiverId = NpcId;
	Share.TargetId = 30;
	Timeline.AddShare(Share);

	TArray<FString> Kinds;
	Timeline.EnumerateSourceKinds([&Kinds](const FString& Kind) { Kinds.Add(Kind); });
	TestEqual(TEXT("Known kinds first, then the others sorted; groups are never sources"), Kinds, TArray<FString>({ TEXT("Player"), TEXT("Other"), TEXT("Animal"), TEXT("Drone") }));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
