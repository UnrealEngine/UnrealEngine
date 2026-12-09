// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/Transform.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "PerceptionDetails.h"
#include "PerceptionTraceProvider.h"
#include "PerceptionTraceTimeline.h"

namespace UE::VersePerception::Editor::DetailsTests
{
	/** Sight detector id. */
	constexpr uint64 SightDetector = 10;

	/** Hearing detector id. */
	constexpr uint64 HearingDetector = 11;

	/** Emitter the sight detector sees. */
	constexpr uint64 SeenEmitter = 20;

	/** Emitter the hearing detector hears. */
	constexpr uint64 NoisyEmitter = 21;

	/** Entity the detections attribute to. */
	constexpr uint64 Entity = 30;

	/** Receiver of every delivery. */
	constexpr uint64 Receiver = 40;

	/** Names objects without a label by id. */
	FString NameById(uint64 ObjectId)
	{
		return FString::Printf(TEXT("Object %llu"), ObjectId);
	}

	/** A payload carrying Value. */
	FDetectionPayload MakePayload(float Value)
	{
		FDetectionPayload Payload;
		Payload.Value = Value;
		return Payload;
	}

	/** A sight detector with a cone that sees SeenEmitter from 1 s to 3 s and delivers it to Receiver, and a hearing detector with footstep Instants of NoisyEmitter. */
	void Populate(FPerceptionTraceProvider& Provider)
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendParticipantLabel(SightDetector, TEXT("Guard"));
		Provider.AppendParticipantLabel(SeenEmitter, TEXT("Target"));
		Provider.AppendParticipantLabel(Receiver, TEXT("Brain"));
		Provider.AppendSightCone(0.0, SightDetector, UE_PI / 4.f, UE_PI / 3.f, 1500.f, 1700.f, 10.f);

		Provider.AppendTransition(1.0, SightDetector, SeenEmitter, Entity, ESense::Sight, EState::Active, false, MakePayload(0.85f));
		Provider.AppendDelivery(1.0, SightDetector, SeenEmitter, Receiver, /*SubscriptionId*/ 1, EState::Active, true, false);
		Provider.AppendTransition(3.0, SightDetector, SeenEmitter, Entity, ESense::Sight, EState::Inactive, false, MakePayload(0.2f));
		Provider.AppendDelivery(3.0, SightDetector, SeenEmitter, Receiver, /*SubscriptionId*/ 1, EState::Inactive, true, false);

		for (int32 Step = 0; Step < 30; ++Step)
		{
			Provider.AppendTransition(0.1 * Step, HearingDetector, NoisyEmitter, Entity, ESense::Hearing, EState::Instant, false, MakePayload(60.f));
			Provider.AppendDelivery(0.1 * Step, HearingDetector, NoisyEmitter, Receiver, /*SubscriptionId*/ 1, EState::Instant, Step % 2 == 0, false);
		}
	}

	/** What Receiver was offered at ScrubTime, narrowed by Filter. */
	FReceiverDetails BuildReceiver(const FPerceptionTraceProvider& Provider, double ScrubTime, const FReceiverDetailsFilter& Filter = {})
	{
		FReceiverDetails Details;
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		BuildReceiverDetails(Provider, Receiver, Filter, ScrubTime, [](uint64 ObjectId) { return NameById(ObjectId); }, Details);
		return Details;
	}

	/** The details of DetectorId at ScrubTime. */
	FDetectorDetails Build(const FPerceptionTraceProvider& Provider, uint64 DetectorId, double ScrubTime, TOptional<uint64> EmitterId = {})
	{
		FDetectorDetails Details;
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		BuildDetectorDetails(Provider, DetectorId, EmitterId, ScrubTime, [](uint64 ObjectId) { return NameById(ObjectId); }, Details);
		return Details;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionDetailsSightTest, "UE.VersePerception.Details.Sight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionDetailsSightTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::DetailsTests;

	FPerceptionTraceProvider Provider;
	Populate(Provider);

	const FDetectorDetails During = Build(Provider, SightDetector, 2.0);
	TestTrue(TEXT("The title names the detector and its sense"), During.Title.ToString().Contains(TEXT("Guard")) && During.Title.ToString().Contains(TEXT("Sight")));
	TestTrue(TEXT("A sight detector lists its cone"), During.ShapeLines.Num() == 3 && During.ShapeLines[0].ToString().Contains(TEXT("45")));
	TestTrue(TEXT("The active detection names its emitter"), During.ActiveLines.Num() == 1 && During.ActiveLines[0].ToString().Contains(TEXT("Target")));
	TestTrue(TEXT("Recent events are newest first"), During.RecentEvents.Num() == 2 && During.RecentEvents[0].Time >= During.RecentEvents[1].Time);
	TestTrue(TEXT("A delivery event names its receiver"), During.RecentEvents.ContainsByPredicate([](const FDetailsEvent& Event) { return Event.Text.ToString().Contains(TEXT("Brain")); }));
	TestTrue(TEXT("The receiver holds the Active"), During.DeliveryLines.Num() == 1 && During.DeliveryLines[0].ToString().Contains(TEXT("holds an Active")));

	const FDetectorDetails After = Build(Provider, SightDetector, 4.0);
	TestTrue(TEXT("Nothing is active after the Inactive"), After.ActiveLines.IsEmpty());
	TestTrue(TEXT("The Inactive is the newest event"), After.RecentEvents.Num() == 4 && After.RecentEvents[0].Time == 3.0);
	TestTrue(TEXT("The receiver no longer holds the Active"), After.DeliveryLines.Num() == 1 && After.DeliveryLines[0].ToString().Contains(TEXT("holds nothing")));

	const FDetectorDetails Before = Build(Provider, SightDetector, 0.5);
	TestTrue(TEXT("Nothing is listed before the first event"), Before.ActiveLines.IsEmpty() && Before.RecentEvents.IsEmpty());

	const FDetectorDetails OtherEmitter = Build(Provider, SightDetector, 2.0, NoisyEmitter);
	TestTrue(TEXT("An emitter filter hides other emitters"), OtherEmitter.ActiveLines.IsEmpty() && OtherEmitter.RecentEvents.IsEmpty() && OtherEmitter.DeliveryLines.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionDetailsInstantsTest, "UE.VersePerception.Details.Instants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionDetailsInstantsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::DetailsTests;

	FPerceptionTraceProvider Provider;
	Populate(Provider);

	const FDetectorDetails Details = Build(Provider, HearingDetector, 10.0);
	TestTrue(TEXT("Instants are never active"), Details.ActiveLines.IsEmpty());
	TestEqual(TEXT("Recent events are capped"), Details.RecentEvents.Num(), MaxRecentDetailEvents);
	TestTrue(TEXT("The newest Instant comes first"), !Details.RecentEvents.IsEmpty() && FMath::IsNearlyEqual(Details.RecentEvents[0].Time, 2.9));
	TestTrue(TEXT("A filtered delivery is listed as filtered"), Details.RecentEvents.ContainsByPredicate([](const FDetailsEvent& Event) { return Event.Text.ToString().StartsWith(TEXT("Filtered")); }));
	TestTrue(TEXT("A hearing detector without a recorded volume says so"), Details.ShapeLines.Num() == 1);
	TestTrue(TEXT("An unlabelled detector falls back to the resolver"), Details.Title.ToString().Contains(NameById(HearingDetector)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionDeliveryTargetsTest, "UE.VersePerception.Details.DeliveryTargets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionDeliveryTargetsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::DetailsTests;

	FPerceptionTraceProvider Provider;
	Populate(Provider);
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendTransition(5.0, HearingDetector, SeenEmitter, Entity, ESense::Hearing, EState::Instant, false, MakePayload(40.f));
		Provider.AppendDelivery(5.0, HearingDetector, SeenEmitter, Receiver, /*SubscriptionId*/ 1, EState::Instant, true, false);
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	const TArray<FDeliveryTarget> Targets = GetReceiverTargets(Provider, Receiver);
	if (!TestEqual(TEXT("One target per emitter"), Targets.Num(), 2))
	{
		return false;
	}
	const FDeliveryTarget* Seen = Targets.FindByPredicate([](const FDeliveryTarget& Target) { return Target.EmitterId == SeenEmitter; });
	const FDeliveryTarget* Noisy = Targets.FindByPredicate([](const FDeliveryTarget& Target) { return Target.EmitterId == NoisyEmitter; });
	TestTrue(TEXT("An emitter offered by two senses gets a row per sense, in sense order"), Seen != nullptr && Seen->Senses.Num() == 2
		&& Seen->Senses[0] == TOptional<ESense>(ESense::Sight) && Seen->Senses[1] == TOptional<ESense>(ESense::Hearing));
	TestTrue(TEXT("An emitter offered by one sense gets one row"), Noisy != nullptr && Noisy->Senses.Num() == 1 && Noisy->Senses[0] == TOptional<ESense>(ESense::Hearing));

	FTimelineRow SightRow;
	BuildReceiverSenseTimeline(Provider, Receiver, SeenEmitter, ESense::Sight, 0.0, 10.0, 10.0, [](uint64 ObjectId) { return NameById(ObjectId); }, SightRow);
	TestTrue(TEXT("The sight row holds the sight detector's delivered window"), SightRow.Windows.Num() == 1 && SightRow.Points.IsEmpty());
	TestTrue(TEXT("The window names its detector"), SightRow.Windows.Num() == 1 && SightRow.Windows[0].Description.ToString().Contains(TEXT("Guard")));

	FTimelineRow HearingRow;
	BuildReceiverSenseTimeline(Provider, Receiver, SeenEmitter, ESense::Hearing, 0.0, 10.0, 10.0, [](uint64 ObjectId) { return NameById(ObjectId); }, HearingRow);
	TestTrue(TEXT("The hearing row holds only the hearing Instant"), HearingRow.Windows.IsEmpty() && HearingRow.Points.Num() == 1 && HearingRow.Points[0].Time == 5.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionReceiverDetailsTest, "UE.VersePerception.Details.Receiver",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionReceiverDetailsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::DetailsTests;

	FPerceptionTraceProvider Provider;
	Populate(Provider);

	const FReceiverDetails During = BuildReceiver(Provider, 2.05);
	TestEqual(TEXT("One line per detector subscription"), During.SubscriptionLines.Num(), 2);
	TestTrue(TEXT("The held Active names its target, source and payload"), During.HeldLines.Num() == 1
		&& During.HeldLines[0].ToString().Contains(TEXT("Target")) && During.HeldLines[0].ToString().Contains(TEXT("Guard")) && During.HeldLines[0].ToString().Contains(TEXT("0.85")));
	TestTrue(TEXT("Only delivered offers are listed"), During.RecentDeliveries.Num() == 12
		&& !During.RecentDeliveries.ContainsByPredicate([](const FDetailsEvent& Event) { return !Event.Text.ToString().StartsWith(TEXT("Delivered")); }));
	TestTrue(TEXT("Recent deliveries are newest first and carry the payload"), During.RecentDeliveries.Num() > 1
		&& During.RecentDeliveries[0].Time > During.RecentDeliveries[1].Time && During.RecentDeliveries[0].Text.ToString().Contains(TEXT("Loudness")));

	FReceiverDetailsFilter SightOfTarget;
	SightOfTarget.EmitterId = SeenEmitter;
	SightOfTarget.bFilterSense = true;
	SightOfTarget.Sense = ESense::Sight;
	const FReceiverDetails After = BuildReceiver(Provider, 4.0, SightOfTarget);
	TestTrue(TEXT("Nothing is held after the Inactive"), After.HeldLines.IsEmpty());
	TestTrue(TEXT("The Inactive delivery carries the Inactive's payload"), After.RecentDeliveries.Num() == 2
		&& After.RecentDeliveries[0].Text.ToString().StartsWith(TEXT("Delivered Inactive")) && After.RecentDeliveries[0].Text.ToString().Contains(TEXT("0.2")));

	FReceiverDetailsFilter HearingOfTarget = SightOfTarget;
	HearingOfTarget.Sense = ESense::Hearing;
	const FReceiverDetails NoHearing = BuildReceiver(Provider, 4.0, HearingOfTarget);
	TestTrue(TEXT("A sense the target was never offered by shows nothing"), NoHearing.SubscriptionLines.IsEmpty() && NoHearing.RecentDeliveries.IsEmpty());

	const FDetailsContent Content = MakeReceiverContent(After, 4.0);
	TestTrue(TEXT("The content has subscriptions, held and recent sections"), Content.Sections.Num() == 3 && Content.Sections[1].Lines.IsEmpty() && !Content.Sections[1].EmptyText.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionToolbarVisibilityTest, "UE.VersePerception.Details.ToolbarVisibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionToolbarVisibilityTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::DetailsTests;

	FPerceptionTraceProvider Empty;
	FPerceptionTraceProvider Recorded;
	Populate(Recorded);

	TestFalse(TEXT("Hidden without a provider"), IsPerceptionToolbarVisible(nullptr, true));
	TestFalse(TEXT("Hidden when nothing was recorded"), IsPerceptionToolbarVisible(&Empty, true));
	TestTrue(TEXT("Shown when perception was recorded"), IsPerceptionToolbarVisible(&Recorded, true));
	TestFalse(TEXT("Hidden when the CVar is off"), IsPerceptionToolbarVisible(&Recorded, false));

	TArray<FDetectorSummary> Summaries;
	{
		TraceServices::FProviderReadScopeLock ReadScope(Recorded);
		Summaries = GatherDetectorSummaries(Recorded, 2.0, [](uint64 ObjectId) { return NameById(ObjectId); });
	}
	TestTrue(TEXT("The summary marks a detector detecting at the scrub time"), Summaries.Num() == 2 && Summaries[0].bDetectingNow && !Summaries[1].bDetectingNow);

	constexpr uint64 GuardHearingDetector = 32;
	constexpr uint64 ArcherSightDetector = 31;
	{
		TraceServices::FProviderEditScopeLock EditScope(Recorded);
		Recorded.AppendParticipantLabel(GuardHearingDetector, TEXT("Guard"));
		Recorded.AppendParticipantLabel(ArcherSightDetector, TEXT("Archer"));
		Recorded.AppendTransition(6.0, GuardHearingDetector, NoisyEmitter, Entity, ESense::Hearing, EState::Instant, false, MakePayload(50.f));
		Recorded.AppendTransition(6.0, ArcherSightDetector, SeenEmitter, Entity, ESense::Sight, EState::Instant, false, MakePayload(0.5f));
	}
	{
		TraceServices::FProviderReadScopeLock ReadScope(Recorded);
		Summaries = GatherDetectorSummaries(Recorded, 2.0, [](uint64 ObjectId) { return NameById(ObjectId); });
	}
	TArray<uint64> Order;
	Algo::Transform(Summaries, Order, &FDetectorSummary::DetectorId);
	TestTrue(TEXT("Detectors are listed by subject, then by sense"), Order == TArray<uint64>{ ArcherSightDetector, SightDetector, GuardHearingDetector, HearingDetector });

	constexpr uint64 AwareEvent = 50;
	{
		TraceServices::FProviderEditScopeLock EditScope(Recorded);
		Recorded.AppendParticipantLabel(SightDetector + 100, TEXT("Guard"));
		Recorded.AppendAwareness(1.0, SightDetector + 100, AwareEvent, Entity, EAwarenessKind::Received, ESense::Sight, EState::Active, false, TEXT("sight_detection_event"));
		Recorded.AppendAwareness(1.0, SightDetector + 100, AwareEvent, Entity, EAwarenessKind::Began, ESense::Sight, EState::Active, false, TEXT("sight_detection_event"));
	}
	{
		TraceServices::FProviderReadScopeLock ReadScope(Recorded);
		Summaries = GatherDetectorSummaries(Recorded, 2.0, [](uint64 ObjectId) { return NameById(ObjectId); });
	}
	const FDetectorSummary* Aware = Summaries.FindByPredicate([](const FDetectorSummary& Summary) { return Summary.bAwareness; });
	TestTrue(TEXT("An awareness component is listed after its subject's senses"), Summaries.Num() == 5 && Summaries[3].bAwareness && Summaries[3].DetectorId == SightDetector + 100);
	TestTrue(TEXT("The awareness row counts records and is aware at the scrub time"), Aware != nullptr && Aware->DetectionCount == 1 && Aware->bDetectingNow);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
