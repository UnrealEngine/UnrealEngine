// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model/AIAwarenessViewFilter.h"
#include "Tests/AIAwarenessTestFixtures.h"
#include "Widgets/AIAwarenessPanelRows.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAwarenessInsights::Tests::PanelRows
{
	FAIAwarenessTimeline MakeTimeline()
	{
		FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
		Timeline.AddNameTableEntry(NameDomains::StimType, SenseSeeing, TEXT("Seeing"), 0);
		Timeline.AddNameTableEntry(NameDomains::AlertLevel, 0, TEXT("Unaware"), 0);
		Timeline.AddNameTableEntry(NameDomains::AlertLevel, 3, TEXT("Threatened"), 3);

		AddAgent(Timeline, 7, TEXT("Guard_7"), SourceKinds::NPC, TEXT("PatrolModel"));
		AddAgent(Timeline, 8, TEXT("Archer_8"), SourceKinds::NPC, TEXT("PatrolModel"));
		AddAgent(Timeline, 100, TEXT("PlayerOne"), SourceKinds::Player);

		FAIAwarenessPerceivedRecord Heard = MakePerceived(1.0, 7, 100, FVector::ZeroVector, true, SenseHeard);
		Heard.Tag = TEXT("Footstep");
		Timeline.AddPerceived(Heard);
		Timeline.AddPerceived(MakePerceived(2.0, 7, 100, FVector::ZeroVector, true, SenseSeeing));

		FAIAwarenessAlertLevelRecord Alert;
		Alert.Time = 3.0;
		Alert.ObserverId = 7;
		Alert.OldLevel = 0;
		Alert.NewLevel = 3;
		Timeline.AddAlertLevel(Alert);
		return Timeline;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessPanelAgentRowsTest, "AIAwareness.Panel.AgentRowsListNpcsOnly", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessPanelAgentRowsTest::RunTest(const FString& Parameters)
{
	const FAIAwarenessTimeline Timeline = UE::AIAwarenessInsights::Tests::PanelRows::MakeTimeline();
	const TArray<FAIAwarenessListRow> Rows = UE::AIAwarenessInsights::BuildAgentRows(Timeline);

	// NPCs only, sorted by name; the peak alert level is part of the row.
	if (TestEqual(TEXT("Two NPC rows"), Rows.Num(), 2))
	{
		TestEqual(TEXT("Sorted by name"), Rows[0].Id, uint64(8));
		TestEqual(TEXT("Second row"), Rows[1].Id, uint64(7));
		TestTrue(TEXT("Peak level shown"), Rows[1].Text.Contains(TEXT("Threatened")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessPanelEventRowsTest, "AIAwareness.Panel.EventRowsSortedAndLabelled", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessPanelEventRowsTest::RunTest(const FString& Parameters)
{
	const FAIAwarenessTimeline Timeline = UE::AIAwarenessInsights::Tests::PanelRows::MakeTimeline();
	const TArray<FAIAwarenessEventRow> Rows = UE::AIAwarenessInsights::BuildEventRows(Timeline, 7, FAIAwarenessViewFilter());

	if (TestEqual(TEXT("Heard, seen, alert"), Rows.Num(), 3))
	{
		TestEqual(TEXT("Time order"), Rows[0].Time, 1.0);
		TestTrue(TEXT("Hearing labelled Heard"), Rows[0].Text.Contains(TEXT("Heard PlayerOne")));
		TestTrue(TEXT("Sight labelled by sense name"), Rows[1].Text.Contains(TEXT("Seeing PlayerOne")));
		TestTrue(TEXT("Alert change"), Rows[2].Text.Contains(TEXT("Unaware -> Threatened")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessPanelEventRowsFilterTest, "AIAwareness.Panel.EventRowsRespectFilter", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessPanelEventRowsFilterTest::RunTest(const FString& Parameters)
{
	const FAIAwarenessTimeline Timeline = UE::AIAwarenessInsights::Tests::PanelRows::MakeTimeline();
	FAIAwarenessViewFilter Filter;
	Filter.SetSourceVisible(UE::AIAwarenessInsights::SourceKinds::Player, false);

	// Stimuli from hidden sources disappear; the NPC's own alert changes stay.
	const TArray<FAIAwarenessEventRow> Rows = UE::AIAwarenessInsights::BuildEventRows(Timeline, 7, Filter);
	if (TestEqual(TEXT("Only the alert change"), Rows.Num(), 1))
	{
		TestEqual(TEXT("Alert change time"), Rows[0].Time, 3.0);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
