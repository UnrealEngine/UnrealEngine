// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "PerceptionDetails.h"
#include "PerceptionTraceProvider.h"
#include "PerceptionTraceTimeline.h"

namespace UE::VersePerception::Editor::AwarenessTests
{
	/** Entity carrying the awareness component. */
	constexpr uint64 Receiver = 10;

	/** First detected entity. */
	constexpr uint64 EntityA = 20;

	/** Second detected entity. */
	constexpr uint64 EntityB = 21;

	/** Sight event about EntityA. */
	constexpr uint64 SightEvent = 30;

	/** Hearing event about EntityA. */
	constexpr uint64 HearingEvent = 31;

	/** Custom-sense event about EntityB. */
	constexpr uint64 CustomEvent = 32;

	/** Names objects without a label by id. */
	FString NameById(uint64 ObjectId)
	{
		return FString::Printf(TEXT("Object %llu"), ObjectId);
	}

	/** Appends a live awareness event. */
	void Append(FPerceptionTraceProvider& Provider, double Time, uint64 EventId, uint64 Entity, EAwarenessKind Kind, TOptional<ESense> Sense, const TCHAR* EventClass, EState State = EState::Active, bool bBaseline = false)
	{
		Provider.AppendAwareness(Time, Receiver, EventId, Entity, Kind, Sense, State, bBaseline, EventClass);
	}

	/** The receiver's records about Entity over all time. */
	TArray<FAwarenessRecord> GetRecords(const FPerceptionTraceProvider& Provider, uint64 Entity)
	{
		TArray<FAwarenessRecord> Records;
		Provider.EnumerateAwarenessRecords(Receiver, Entity, 0.0, TNumericLimits<double>::Max(), [&Records](const FAwarenessRecord& Record) { Records.Add(Record); });
		return Records;
	}

	/** The receiver's awareness details at ScrubTime, optionally narrowed to Entity. */
	FAwarenessDetails Build(const FPerceptionTraceProvider& Provider, double ScrubTime, TOptional<uint64> Entity = {})
	{
		FAwarenessDetails Details;
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		BuildAwarenessDetails(Provider, Receiver, Entity, ScrubTime, [](uint64 ObjectId) { return NameById(ObjectId); }, Details);
		return Details;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionAwarenessLifecycleTest, "UE.VersePerception.Awareness.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionAwarenessLifecycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::AwarenessTests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Append(Provider, 1.0, SightEvent, EntityA, EAwarenessKind::Received, ESense::Sight, TEXT("sight_detection_event"), EState::Active);
		Append(Provider, 1.0, SightEvent, EntityA, EAwarenessKind::Began, ESense::Sight, TEXT("sight_detection_event"));
		Append(Provider, 2.0, SightEvent, EntityA, EAwarenessKind::Received, ESense::Sight, TEXT("sight_detection_event"), EState::Inactive);
		Append(Provider, 2.0, SightEvent, EntityA, EAwarenessKind::Ended, ESense::Sight, TEXT("sight_detection_event"));
		Append(Provider, 5.0, SightEvent, EntityA, EAwarenessKind::Forgot, ESense::Sight, TEXT("sight_detection_event"));
		Append(Provider, 6.0, SightEvent, EntityA, EAwarenessKind::Received, ESense::Sight, TEXT("sight_detection_event"), EState::Active);
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	TestEqual(TEXT("Every append changes the serial"), Provider.GetChangeSerial(), 6u);
	TestTrue(TEXT("The receiver has awareness data"), Provider.HasAwarenessData(Receiver));
	TestFalse(TEXT("A detected entity has no awareness data"), Provider.HasAwarenessData(EntityA));
	TestTrue(TEXT("Awareness alone counts as recorded perception"), Provider.HasAnyData());

	const TArray<FAwarenessRecord> Records = GetRecords(Provider, EntityA);
	if (!TestEqual(TEXT("A Received after Forgot starts a second record"), Records.Num(), 2))
	{
		return false;
	}
	const FAwarenessRecord& First = Records[0];
	TestEqual(TEXT("The record is known from its first Received"), First.KnownStart, 1.0);
	TestTrue(TEXT("The record keeps its sense"), First.Sense == TOptional<ESense>(ESense::Sight));
	TestEqual(TEXT("The record keeps its event class"), First.EventClass, FString(TEXT("sight_detection_event")));
	TestTrue(TEXT("Began and Ended make one detected span"), First.DetectedSpans.Num() == 1 && First.DetectedSpans[0].StartTime == 1.0
		&& First.DetectedSpans[0].EndTime == TOptional<double>(2.0));
	TestTrue(TEXT("Forgot drops the record"), First.ForgottenTime == TOptional<double>(5.0) && !First.bForgottenByReset);
	TestTrue(TEXT("Received points keep their states"), First.Received.Num() == 2 && First.Received[1].State == EState::Inactive);
	TestTrue(TEXT("The record is retained after it is lost"), First.IsKnownAt(3.0) && First.FindDetectedSpan(3.0) == nullptr);
	TestFalse(TEXT("The record is unknown after Forgot"), First.IsKnownAt(5.0));
	TestFalse(TEXT("The second record is still known"), Records[1].ForgottenTime.IsSet());

	FTimelineRow Row;
	BuildAwarenessTimeline(Provider, Receiver, EntityA, 0.0, 10.0, 8.0, Row);
	TestEqual(TEXT("The row has a detected window and retained windows"), Row.Windows.Num(), 3);
	if (Row.Windows.Num() == 3)
	{
		TestTrue(TEXT("Retained runs from Ended to Forgot"), Row.Windows[1].StartTime == 2.0 && Row.Windows[1].EndTime == 5.0);
		TestEqual(TEXT("A known record is retained to the end of the recording"), Row.Windows[2].EndTime, 8.0);
	}
	TestEqual(TEXT("The row has three Received points and a Forgot point"), Row.Points.Num(), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionAwarenessForgetAndResetTest, "UE.VersePerception.Awareness.ForgetAndReset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionAwarenessForgetAndResetTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::AwarenessTests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Append(Provider, 1.0, SightEvent, EntityA, EAwarenessKind::Began, ESense::Sight, TEXT("sight_detection_event"));
		Append(Provider, 1.0, HearingEvent, EntityA, EAwarenessKind::Began, ESense::Hearing, TEXT("hearing_detection_event"));
		Append(Provider, 1.5, CustomEvent, EntityB, EAwarenessKind::Received, {}, TEXT("debug_zone_event"));
		Append(Provider, 1.5, CustomEvent, EntityB, EAwarenessKind::Began, {}, TEXT("debug_zone_event"));
		Append(Provider, 2.0, 0, EntityA, EAwarenessKind::ForgotEntity, {}, TEXT(""));
		Append(Provider, 3.0, 0, 0, EAwarenessKind::Reset, {}, TEXT(""));
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	const FAwarenessReceiverRecord* Awareness = Provider.FindAwareness(Receiver);
	if (!TestNotNull(TEXT("The receiver is recorded"), Awareness))
	{
		return false;
	}
	TestTrue(TEXT("ForgotEntity is kept per entity"), Awareness->EntityForgets.Num() == 1 && Awareness->EntityForgets[0].DetectedEntityId == EntityA);
	TestTrue(TEXT("Reset is kept"), Awareness->Resets.Num() == 1 && Awareness->Resets[0] == 3.0);
	TestTrue(TEXT("Every record is closed"), Awareness->OpenRecords.IsEmpty());

	const TConstArrayView<uint64> Entities = Provider.GetAwarenessEntities(Receiver);
	TestTrue(TEXT("Entities are listed in first-seen order"), Entities.Num() == 2 && Entities[0] == EntityA && Entities[1] == EntityB);

	for (const FAwarenessRecord& Record : GetRecords(Provider, EntityA))
	{
		TestTrue(TEXT("ForgotEntity drops the entity's records and ends their detection"), Record.ForgottenTime == TOptional<double>(2.0)
			&& Record.DetectedSpans.Num() == 1 && Record.DetectedSpans[0].EndTime == TOptional<double>(2.0));
	}

	const TArray<FAwarenessRecord> Custom = GetRecords(Provider, EntityB);
	if (TestEqual(TEXT("The custom event has one record"), Custom.Num(), 1))
	{
		TestFalse(TEXT("A custom sense has no sense"), Custom[0].Sense.IsSet());
		TestEqual(TEXT("A custom sense keeps its event class"), Custom[0].EventClass, FString(TEXT("debug_zone_event")));
		TestTrue(TEXT("Reset closes the open record"), Custom[0].ForgottenTime == TOptional<double>(3.0) && Custom[0].bForgottenByReset
			&& Custom[0].DetectedSpans.Num() == 1 && Custom[0].DetectedSpans[0].EndTime == TOptional<double>(3.0));
		TestEqual(TEXT("A custom sense is named by its event class"), GetAwarenessSourceName(Custom[0]).ToString(), FString(TEXT("debug_zone_event")));
	}

	FTimelineRow Row;
	BuildAwarenessTimeline(Provider, Receiver, EntityB, 0.0, 10.0, 8.0, Row);
	TestTrue(TEXT("A custom sense is drawn in its own colour"), Row.Windows.Num() == 1 && Row.Windows[0].Color == GetAwarenessColor({})
		&& GetAwarenessColor({}) != GetSenseColor(ESense::Hearing));
	TestTrue(TEXT("The row shows the Reset"), Row.Points.ContainsByPredicate([](const FTimelinePoint& Point) { return Point.Time == 3.0 && Point.Color == GetForgottenColor(); }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionAwarenessBaselineTest, "UE.VersePerception.Awareness.Baseline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionAwarenessBaselineTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::AwarenessTests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Append(Provider, 4.0, SightEvent, EntityA, EAwarenessKind::Began, ESense::Sight, TEXT("sight_detection_event"), EState::Active, true);
		Append(Provider, 4.0, HearingEvent, EntityA, EAwarenessKind::Ended, ESense::Hearing, TEXT("hearing_detection_event"), EState::Active, true);
		Append(Provider, 4.0, SightEvent, EntityA, EAwarenessKind::Began, ESense::Sight, TEXT("sight_detection_event"), EState::Active, true);
		Append(Provider, 6.0, SightEvent, EntityA, EAwarenessKind::Ended, ESense::Sight, TEXT("sight_detection_event"));
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	const TArray<FAwarenessRecord> Records = GetRecords(Provider, EntityA);
	if (!TestEqual(TEXT("Each baseline record exists once"), Records.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("A baseline Began is detected from the baseline time"), Records[0].KnownStart == 4.0 && Records[0].DetectedSpans.Num() == 1
		&& Records[0].DetectedSpans[0].bBaseline && Records[0].DetectedSpans[0].EndTime == TOptional<double>(6.0));
	TestTrue(TEXT("A baseline Ended is known but not detected"), Records[1].KnownStart == 4.0 && Records[1].DetectedSpans.IsEmpty() && Records[1].bLostAtBaseline);

	const FAwarenessDetails Details = Build(Provider, 5.0);
	TestEqual(TEXT("Both records are listed under one entity"), Details.AwareLines.Num(), 1);
	if (Details.AwareLines.Num() == 1)
	{
		const FString Aware = Details.AwareLines[0].ToString();
		TestTrue(TEXT("The baseline Began is detected"), Aware.Contains(TEXT("Detected by Sight since 4.000 s (sight_detection_event)")));
		TestTrue(TEXT("The baseline Ended is retained"), Aware.Contains(TEXT("Hearing: lost before 4.000 s, retained (hearing_detection_event)")));
	}
	TestTrue(TEXT("Baseline events are not listed as recent events"), Details.RecentEvents.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionAwarenessDetailsTest, "UE.VersePerception.Awareness.Details",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionAwarenessDetailsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::AwarenessTests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendParticipantLabel(Receiver, TEXT("Guard"));
		Provider.AppendParticipantLabel(EntityA, TEXT("Zed"));
		Provider.AppendParticipantLabel(EntityB, TEXT("Alpha"));
		Append(Provider, 1.0, SightEvent, EntityA, EAwarenessKind::Received, ESense::Sight, TEXT("sight_detection_event"));
		Append(Provider, 1.0, SightEvent, EntityA, EAwarenessKind::Began, ESense::Sight, TEXT("sight_detection_event"));
		Append(Provider, 2.0, SightEvent, EntityA, EAwarenessKind::Ended, ESense::Sight, TEXT("sight_detection_event"));
		Append(Provider, 2.5, CustomEvent, EntityB, EAwarenessKind::Began, {}, TEXT("debug_zone_event"));
		for (int32 Step = 0; Step < 30; ++Step)
		{
			Append(Provider, 3.0 + 0.1 * Step, HearingEvent, EntityB, EAwarenessKind::Received, ESense::Hearing, TEXT("hearing_detection_event"), EState::Instant);
		}
		Append(Provider, 8.0, SightEvent, EntityA, EAwarenessKind::Forgot, ESense::Sight, TEXT("sight_detection_event"));
	}

	const FAwarenessDetails AtStart = Build(Provider, 0.5);
	TestTrue(TEXT("Nothing is known before the first event"), AtStart.AwareLines.IsEmpty() && AtStart.RecentEvents.IsEmpty());
	TestEqual(TEXT("The title names the receiver"), AtStart.Title.ToString(), FString(TEXT("Guard \u2014 awareness")));
	const FDetailsContent Empty = MakeAwarenessContent(AtStart, 0.5);
	TestTrue(TEXT("The content has aware and recent sections with empty texts"), Empty.Sections.Num() == 2
		&& Empty.Sections[0].EmptyText.ToString() == TEXT("Not aware of anything at this time") && Empty.Sections[1].EmptyText.ToString() == TEXT("No awareness events yet"));

	const FAwarenessDetails AtOne = Build(Provider, 1.5);
	TestTrue(TEXT("A detected record is listed"), AtOne.AwareLines.Num() == 1 && AtOne.AwareLines[0].ToString().Contains(TEXT("Detected by Sight since 1.000 s (sight_detection_event)")));
	TestTrue(TEXT("Recent events are newest first"), AtOne.RecentEvents.Num() == 2
		&& AtOne.RecentEvents[0].Text.ToString() == TEXT("Began detecting Zed (sight_detection_event)")
		&& AtOne.RecentEvents[1].Text.ToString() == TEXT("Received Active of Zed (sight_detection_event)"));

	const FAwarenessDetails AtThree = Build(Provider, 3.05);
	if (TestEqual(TEXT("Each known entity has an entry"), AtThree.AwareLines.Num(), 2))
	{
		TestTrue(TEXT("Entities are sorted by label"), AtThree.AwareLines[0].ToString().StartsWith(TEXT("Alpha")) && AtThree.AwareLines[1].ToString().StartsWith(TEXT("Zed")));
		TestTrue(TEXT("A custom sense is named by its event class"), AtThree.AwareLines[0].ToString().Contains(TEXT("Detected by debug_zone_event since 2.500 s")));
		TestTrue(TEXT("A lost record is retained"), AtThree.AwareLines[1].ToString().Contains(TEXT("Sight: lost at 2.000 s, retained (sight_detection_event)")));
	}

	const FAwarenessDetails AtEnd = Build(Provider, 10.0);
	TestEqual(TEXT("Recent events are capped"), AtEnd.RecentEvents.Num(), MaxRecentDetailEvents);
	TestTrue(TEXT("The newest event comes first"), !AtEnd.RecentEvents.IsEmpty() && AtEnd.RecentEvents[0].Text.ToString() == TEXT("Forgot Zed (sight_detection_event)"));

	const FAwarenessDetails Narrowed = Build(Provider, 10.0, EntityA);
	TestEqual(TEXT("The narrowed title names the entity"), Narrowed.Title.ToString(), FString(TEXT("Guard \u2014 awareness of Zed")));
	TestEqual(TEXT("Narrowing keeps only that entity's events"), Narrowed.RecentEvents.Num(), 4);
	TestTrue(TEXT("A forgotten entity is no longer listed"), Narrowed.AwareLines.IsEmpty());
	const FAwarenessDetails NarrowedB = Build(Provider, 10.0, EntityB);
	TestTrue(TEXT("Narrowing lists only that entity"), NarrowedB.AwareLines.Num() == 1 && NarrowedB.AwareLines[0].ToString().StartsWith(TEXT("Alpha")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
