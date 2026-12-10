// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model/AIAwarenessSharingText.h"
#include "Model/AIAwarenessViewFilter.h"
#include "Tests/AIAwarenessTestFixtures.h"
#include "Timing/AIAwarenessTrackEvents.h"
#include "Widgets/AIAwarenessPanelRows.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAwarenessInsights::Tests::Sharing
{
	constexpr uint64 Guard = 7;
	constexpr uint64 Archer = 8;
	constexpr uint64 Sniper = 9;
	constexpr uint64 Squad = 50;
	constexpr uint64 Player = 100;

	constexpr uint8 MechanismBroadcast = 1;
	constexpr uint8 MechanismRelay = 2;
	constexpr uint8 ResultAccepted = 0;
	constexpr uint8 ResultAlreadySeeing = 3;

	void AddReport(FAIAwarenessTimeline& Timeline, double Time, uint64 ReporterId, EAIAwarenessGroupThreatChangeKind Change)
	{
		FAIAwarenessGroupThreatRecord Record;
		Record.Time = Time;
		Record.GroupId = Squad;
		Record.ReporterId = ReporterId;
		Record.TargetId = Player;
		Record.Change = Change;
		Timeline.AddGroupThreat(Record);
	}

	FAIAwarenessShareRecord MakeShare(double Time, uint64 SenderId, uint64 ReceiverId, uint8 Mechanism, uint8 Result, bool bAccepted, uint32 FanOutId = 0)
	{
		FAIAwarenessShareRecord Share;
		Share.Time = Time;
		Share.SenderId = SenderId;
		Share.GroupId = Squad;
		Share.ReceiverId = ReceiverId;
		Share.TargetId = Player;
		Share.Mechanism = Mechanism;
		Share.Result = Result;
		Share.bAccepted = bAccepted;
		Share.FanOutId = FanOutId;
		return Share;
	}

	/**
	 * Guard sees the player and reports it (t=1), then broadcasts to Archer (accepted) and Sniper (rejected) at t=2.
	 * Guard leaves the squad at t=3. At t=4 the squad relays to Sniper, which accepts.
	 */
	FAIAwarenessTimeline MakeTimeline()
	{
		FAIAwarenessTimeline Timeline;
		Timeline.AddNameTableEntry(NameDomains::ShareMechanism, MechanismBroadcast, TEXT("GroupBroadcast"), MechanismBroadcast);
		Timeline.AddNameTableEntry(NameDomains::ShareMechanism, MechanismRelay, TEXT("GroupRelay"), MechanismRelay);
		Timeline.AddNameTableEntry(NameDomains::ShareResult, ResultAccepted, TEXT("Accepted"), ResultAccepted);
		Timeline.AddNameTableEntry(NameDomains::ShareResult, ResultAlreadySeeing, TEXT("AlreadySeeing"), ResultAlreadySeeing);

		AddAgent(Timeline, Guard, TEXT("Guard_7"), SourceKinds::NPC, TEXT("PatrolModel"));
		AddAgent(Timeline, Archer, TEXT("Archer_8"), SourceKinds::NPC, TEXT("PatrolModel"));
		AddAgent(Timeline, Sniper, TEXT("Sniper_9"), SourceKinds::NPC, TEXT("PatrolModel"));
		AddAgent(Timeline, Squad, TEXT("Alpha"), SourceKinds::Group, TEXT("Squad"));
		AddAgent(Timeline, Player, TEXT("PlayerOne"), SourceKinds::Player);

		AddReport(Timeline, 1.0, Guard, EAIAwarenessGroupThreatChangeKind::ReportedSeeing);
		Timeline.AddShare(MakeShare(2.0, Guard, Archer, MechanismBroadcast, ResultAccepted, true, 1));
		Timeline.AddShare(MakeShare(2.0, Guard, Sniper, MechanismBroadcast, ResultAlreadySeeing, false, 1));
		AddReport(Timeline, 3.0, Guard, EAIAwarenessGroupThreatChangeKind::ReporterLeft);
		Timeline.AddShare(MakeShare(4.0, Squad, Sniper, MechanismRelay, ResultAccepted, true, 2));
		return Timeline;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessGroupReportersTest, "AIAwareness.Sharing.GroupRemembersReportersAfterTheyLeave", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessGroupReportersTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests::Sharing;

	FAIAwarenessTimeline Timeline = MakeTimeline();
	TestTrue(TEXT("Squad is a group"), Timeline.IsGroup(Squad));
	TestFalse(TEXT("Squad is not drawn as an NPC"), Timeline.IsAwarenessAgent(Squad));

	TestEqual(TEXT("No reporter before the first report"), Timeline.GetGroupReporters(Squad, Player, 0.5).Num(), 0);
	TestEqual(TEXT("Guard is still credited after leaving"), Timeline.GetGroupReporters(Squad, Player, 4.0), TArray<uint64>({ Guard }));
	TestEqual(TEXT("Reports about other targets are not credited"), Timeline.GetGroupReporters(Squad, Archer, 4.0).Num(), 0);

	const TArray<FAIAwarenessGroupMemory> Memory = Timeline.GetGroupMemoryAt(Squad, 3.5);
	if (TestEqual(TEXT("One remembered target"), Memory.Num(), 1))
	{
		TestEqual(TEXT("Nobody sees it after Guard left"), Memory[0].SeeingReporters.Num(), 0);
	}

	AddReport(Timeline, 5.0, 0, EAIAwarenessGroupThreatChangeKind::Forgotten);
	TestEqual(TEXT("Forgetting clears the reporters"), Timeline.GetGroupReporters(Squad, Player, 5.0).Num(), 0);
	TestEqual(TEXT("Forgetting clears the memory"), Timeline.GetGroupMemoryAt(Squad, 5.0).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessGroupsFromEventsTest, "AIAwareness.Sharing.GroupsKnownFromTheirEvents", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessGroupsFromEventsTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests::Sharing;

	// A group whose Agent record was lost is still a group when shares go through it.
	constexpr uint64 UnregisteredGroup = 60;
	FAIAwarenessTimeline Timeline = MakeTimeline();
	FAIAwarenessShareRecord Share = MakeShare(5.0, Guard, Archer, MechanismBroadcast, ResultAccepted, true);
	Share.GroupId = UnregisteredGroup;
	Timeline.AddShare(Share);

	TArray<uint64> Groups;
	Timeline.EnumerateGroups([&Groups](uint64 GroupId) { Groups.Add(GroupId); });
	TestEqual(TEXT("Registered and unregistered groups"), Groups, TArray<uint64>({ Squad, UnregisteredGroup }));
	TestTrue(TEXT("IsGroup agrees with EnumerateGroups"), Timeline.IsGroup(UnregisteredGroup));
	TestFalse(TEXT("A sender is not a group"), Timeline.IsGroup(Guard));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessShareIndexTest, "AIAwareness.Sharing.SharesIndexedBySenderAndReceiver", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessShareIndexTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests::Sharing;

	const FAIAwarenessTimeline Timeline = MakeTimeline();

	int32 SentByGuard = 0;
	Timeline.EnumerateAgentSharesSent(Guard, [&SentByGuard](const FAIAwarenessShareRecord&) { ++SentByGuard; });
	TestEqual(TEXT("Guard sent two shares"), SentByGuard, 2);

	int32 ReceivedBySniper = 0;
	Timeline.EnumerateAgentSharesReceived(Sniper, [&ReceivedBySniper](const FAIAwarenessShareRecord&) { ++ReceivedBySniper; });
	TestEqual(TEXT("Sniper received two shares"), ReceivedBySniper, 2);

	int32 GuardReports = 0;
	Timeline.EnumerateAgentGroupReports(Guard, [&GuardReports](const FAIAwarenessGroupThreatRecord&) { ++GuardReports; });
	TestEqual(TEXT("Guard's report and leaving"), GuardReports, 2);

	TestTrue(TEXT("Trace has sharing data"), Timeline.HasSharingData());
	TestFalse(TEXT("Sharing is not a stimulus category"), [&Timeline]()
	{
		bool bFound = false;
		Timeline.EnumerateStimulusCategories([&bFound](const FString& Category) { bFound |= Category == UE::AIAwarenessInsights::NameDomains::SharingCategory; });
		return bFound;
	}());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessShareSummaryTest, "AIAwareness.Sharing.SummaryCounts", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessShareSummaryTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests::Sharing;

	const FAIAwarenessSummary Summary = MakeTimeline().ComputeSummary();
	TestEqual(TEXT("Accepted shares"), Summary.AcceptedShareCount, 2);
	TestEqual(TEXT("Rejected shares"), Summary.RejectedShareCount, 1);
	TestEqual(TEXT("Archer and Sniper learned through sharing first"), Summary.AgentsAwareThroughSharingFirst, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessShareFilterTest, "AIAwareness.Sharing.RejectedSharesHiddenByDefault", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessShareFilterTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests::Sharing;

	const FAIAwarenessTimeline Timeline = MakeTimeline();
	const FAIAwarenessShareRecord Accepted = MakeShare(2.0, Guard, Archer, MechanismBroadcast, ResultAccepted, true);
	const FAIAwarenessShareRecord Rejected = MakeShare(2.0, Guard, Sniper, MechanismBroadcast, ResultAlreadySeeing, false);

	FAIAwarenessViewFilter Filter;
	TestTrue(TEXT("Accepted share visible"), Filter.IsShareVisible(Timeline, Accepted));
	TestFalse(TEXT("Rejected share hidden by default"), Filter.IsShareVisible(Timeline, Rejected));

	Filter.SetShowRejectedShares(true);
	TestTrue(TEXT("Rejected share visible when asked"), Filter.IsShareVisible(Timeline, Rejected));

	FAIAwarenessGroupThreatRecord Report;
	Report.GroupId = Squad;
	Report.ReporterId = Guard;
	Report.TargetId = Player;
	TestTrue(TEXT("Reports visible by default"), Filter.IsGroupThreatVisible(Timeline, Report));
	Filter.SetShowGroupReports(false);
	TestFalse(TEXT("Reports hidden by their option"), Filter.IsGroupThreatVisible(Timeline, Report));

	Filter.SetCategoryVisible(UE::AIAwarenessInsights::NameDomains::SharingCategory, false);
	TestFalse(TEXT("Category hides accepted shares"), Filter.IsShareVisible(Timeline, Accepted));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessShareRowsTest, "AIAwareness.Sharing.EventRowsNameSourceGroupAndReporters", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessShareRowsTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests::Sharing;

	const FAIAwarenessTimeline Timeline = MakeTimeline();
	FAIAwarenessViewFilter Filter;

	// The relay to Sniper credits Guard, who reported the player to the squad and left before the relay.
	const TArray<FAIAwarenessEventRow> SniperRows = UE::AIAwarenessInsights::BuildEventRows(Timeline, Sniper, Filter);
	if (TestEqual(TEXT("Only the accepted relay shows by default"), SniperRows.Num(), 1))
	{
		TestTrue(TEXT("Relay source wording"), SniperRows[0].Text.Contains(TEXT("Squad Alpha (reported by Guard_7) [GroupRelay]")));
	}

	const TArray<FAIAwarenessEventRow> ArcherRows = UE::AIAwarenessInsights::BuildEventRows(Timeline, Archer, Filter);
	if (TestEqual(TEXT("Archer has the broadcast"), ArcherRows.Num(), 1))
	{
		TestTrue(TEXT("Names the sender"), ArcherRows[0].Text.Contains(TEXT("Guard_7")));
		TestTrue(TEXT("Names the group"), ArcherRows[0].Text.Contains(TEXT("Squad Alpha")));
	}

	// Guard's fan-out is one row listing who took it; the rejection only appears with rejected shares shown.
	Filter.SetShowRejectedShares(true);
	const TArray<FAIAwarenessEventRow> GuardRows = UE::AIAwarenessInsights::BuildEventRows(Timeline, Guard, Filter);
	TestTrue(TEXT("Fan-out wording"), GuardRows.ContainsByPredicate([](const FAIAwarenessEventRow& Row)
	{
		return Row.Text.Contains(TEXT("Shared awareness of PlayerOne via Squad Alpha [GroupBroadcast]. Accepted by: Archer_8. Rejected by: Sniper_9"));
	}));
	TestTrue(TEXT("Report wording"), GuardRows.ContainsByPredicate([](const FAIAwarenessEventRow& Row) { return Row.Text.Contains(TEXT("Reported PlayerOne to Squad Alpha: seeing")); }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessGroupRowsTest, "AIAwareness.Sharing.GroupListAndDetails", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessGroupRowsTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests::Sharing;

	const FAIAwarenessTimeline Timeline = MakeTimeline();

	const TArray<FAIAwarenessListRow> GroupRows = UE::AIAwarenessInsights::BuildGroupRows(Timeline);
	if (TestEqual(TEXT("One group"), GroupRows.Num(), 1))
	{
		TestEqual(TEXT("Group id"), GroupRows[0].Id, Squad);
		TestTrue(TEXT("Counts the target and its reporter"), GroupRows[0].Text.Contains(TEXT("targets: 1 (from 1 NPCs)")));
		TestTrue(TEXT("Counts accepted shares"), GroupRows[0].Text.Contains(TEXT("shares accepted: 2")));
	}

	FAIAwarenessViewFilter Filter;
	const TArray<FAIAwarenessEventRow> Rows = UE::AIAwarenessInsights::BuildGroupEventRows(Timeline, Squad, Filter);
	// Report, broadcast fan-out, reporter leaving, relay; in time order.
	if (TestEqual(TEXT("Four group events"), Rows.Num(), 4))
	{
		TestTrue(TEXT("Who added the threat"), Rows[0].Text.Contains(TEXT("Guard_7")) && Rows[0].Text.Contains(TEXT("seeing")));
		TestTrue(TEXT("Broadcast through the group"), Rows[1].Text.Contains(TEXT("Guard_7")) && Rows[1].Text.Contains(TEXT("GroupBroadcast")));
		TestTrue(TEXT("Who stopped reporting it"), Rows[2].Text.Contains(TEXT("Guard_7")) && Rows[2].Text.Contains(TEXT("stopped reporting")));
		TestTrue(TEXT("Relay wording"), Rows[3].Text.Contains(TEXT("Relayed PlayerOne (reported by Guard_7) [GroupRelay]. Accepted by: Sniper_9")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessScriptedReportTest, "AIAwareness.Sharing.ScriptedReportsAreNotNpcReporters", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessScriptedReportTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests::Sharing;

	// A script tells the squad about the player; the squad is the reporter.
	FAIAwarenessTimeline Timeline = MakeTimeline();
	AddReport(Timeline, 5.0, Squad, EAIAwarenessGroupThreatChangeKind::ReportedSeeing);

	const TArray<FAIAwarenessListRow> GroupRows = UE::AIAwarenessInsights::BuildGroupRows(Timeline);
	if (TestEqual(TEXT("One group"), GroupRows.Num(), 1))
	{
		TestTrue(TEXT("Only Guard counts as a reporting NPC"), GroupRows[0].Text.Contains(TEXT("targets: 1 (from 1 NPCs)")));
	}

	// A later relay credits Guard and the script, not the squad itself.
	Timeline.AddShare(MakeShare(6.0, Squad, Archer, MechanismRelay, ResultAccepted, true, 3));
	FAIAwarenessViewFilter Filter;
	const TArray<FAIAwarenessEventRow> Rows = UE::AIAwarenessInsights::BuildGroupEventRows(Timeline, Squad, Filter);
	if (TestFalse(TEXT("Has group events"), Rows.IsEmpty()))
	{
		TestTrue(TEXT("Relay credits the script"), Rows.Last().Text.Contains(TEXT("(reported by Guard_7, and a script)")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessInterleavedFanOutTest, "AIAwareness.Sharing.InterleavedFanOutStaysWhole", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessInterleavedFanOutTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests::Sharing;

	// Each receipt has its own timestamp, and Archer passes the player on to Sniper while Guard's broadcast is still going out.
	FAIAwarenessTimeline Timeline = MakeTimeline();
	Timeline.AddShare(MakeShare(6.0, Guard, Archer, MechanismBroadcast, ResultAccepted, true, 3));
	Timeline.AddShare(MakeShare(6.001, Archer, Sniper, MechanismBroadcast, ResultAccepted, true, 4));
	Timeline.AddShare(MakeShare(6.002, Guard, Sniper, MechanismBroadcast, ResultAlreadySeeing, false, 3));
	// Shares without a fan-out id stand alone.
	Timeline.AddShare(MakeShare(7.0, Guard, Archer, MechanismBroadcast, ResultAccepted, true));
	Timeline.AddShare(MakeShare(7.0, Guard, Sniper, MechanismBroadcast, ResultAccepted, true));

	const TArray<FAIAwarenessShareFanOut> FanOuts = UE::AIAwarenessInsights::SharingText::CollectGroupFanOuts(Timeline, Squad,
		[](const FAIAwarenessShareRecord& Share) { return Share.Time >= 6.0; });
	if (TestEqual(TEXT("Guard's and Archer's fan-outs, then the two standalone shares"), FanOuts.Num(), 4))
	{
		TestEqual(TEXT("Guard's fan-out"), FanOuts[0].First->SenderId, Guard);
		TestEqual(TEXT("Guard's accepted"), FanOuts[0].AcceptedBy, TArray<uint64>({ Archer }));
		TestEqual(TEXT("Guard's rejected"), FanOuts[0].RejectedBy, TArray<uint64>({ Sniper }));
		TestEqual(TEXT("Archer's fan-out"), FanOuts[1].First->SenderId, Archer);
		TestEqual(TEXT("Standalone share"), FanOuts[2].AcceptedBy, TArray<uint64>({ Archer }));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessShareTrackTest, "AIAwareness.Sharing.TrackEventsForReceiverAndSender", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessShareTrackTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests::Sharing;

	const FAIAwarenessTimeline Timeline = MakeTimeline();

	const TArray<FAIAwarenessTrackEvent> SniperEvents = UE::AIAwarenessInsights::BuildAgentTrackEvents(Timeline, Sniper, 10.0);
	if (TestEqual(TEXT("Rejected shares are left out without a filter"), SniperEvents.Num(), 1))
	{
		TestEqual(TEXT("Relay event"), SniperEvents[0].Name, FString(TEXT("Relayed")));
	}

	const TArray<FAIAwarenessTrackEvent> GuardEvents = UE::AIAwarenessInsights::BuildAgentTrackEvents(Timeline, Guard, 10.0);
	TestTrue(TEXT("Sender fan-out event"), GuardEvents.ContainsByPredicate([](const FAIAwarenessTrackEvent& Event) { return Event.Name == TEXT("Shared with 1"); }));
	TestTrue(TEXT("Report event"), GuardEvents.ContainsByPredicate([](const FAIAwarenessTrackEvent& Event) { return Event.Name == TEXT("Reported"); }));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
