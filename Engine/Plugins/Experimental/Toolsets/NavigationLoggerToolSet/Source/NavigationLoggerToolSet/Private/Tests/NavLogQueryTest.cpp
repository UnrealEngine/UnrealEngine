// Copyright Epic Games, Inc. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NavLogTestFlags.h"
#include "NavLogQuery.h"

static FNavLogRecord Rec(int64 Seq, ENavLogEventType Type, int32 User)
{
	FNavLogRecord R; R.Seq = Seq; R.EventType = Type; R.UserIndex = User; R.FrameCounter = Seq; return R;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogFilterTest,
	"SlateNav.Query.FilterByWidget", NavLogTest::Flags)

bool FNavLogFilterTest::RunTest(const FString&)
{
	TArray<FNavLogRecord> Recs; // newest-first
	FNavLogRecord A = Rec(3, ENavLogEventType::FocusReceived, 0);
	A.NewWidget.ClassName = TEXT("SButton"); A.NewWidget.DebugName = TEXT("PlayButton");
	FNavLogRecord B = Rec(2, ENavLogEventType::FocusReceived, 0);
	B.NewWidget.ClassName = TEXT("STextBlock"); B.NewWidget.DebugName = TEXT("Title");
	Recs.Add(A); Recs.Add(B);

	TArray<FNavLogRecord> Out = NavLogQuery::FilterEvents(Recs, TEXT("play"), TEXT(""), TEXT(""), -1, 50);
	TestEqual(TEXT("One match (case-insensitive)"), Out.Num(), 1);
	TestEqual(TEXT("Matched PlayButton"), Out[0].NewWidget.DebugName, FString(TEXT("PlayButton")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogFilterBySourceLeafTest,
	"SlateNav.Query.FilterBySourceLeaf", NavLogTest::Flags)

bool FNavLogFilterBySourceLeafTest::RunTest(const FString&)
{
	TArray<FNavLogRecord> Recs; // newest-first
	FNavLogRecord N = Rec(5, ENavLogEventType::AttemptNavigation, 0);
	N.SourceWidget.ClassName = TEXT("SButton"); N.SourceWidget.DebugName = TEXT("SourceTile");
	N.DestinationWidget.DebugName = TEXT("DestTile");
	Recs.Add(N);
	// Matching on the source LEAF must still work after the full SourcePath array is removed.
	TArray<FNavLogRecord> Out = NavLogQuery::FilterEvents(Recs, TEXT("sourcetile"), TEXT(""), TEXT(""), -1, 50);
	TestEqual(TEXT("Matched via source leaf"), Out.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogReconstructTest,
	"SlateNav.Query.ReconstructPath", NavLogTest::Flags)

bool FNavLogReconstructTest::RunTest(const FString&)
{
	// newest-first: focus(4) <- executenav(3) <- attemptnav(2) <- input(1)
	TArray<FNavLogRecord> Recs;
	FNavLogRecord Focus = Rec(4, ENavLogEventType::FocusReceived, 0);
	Focus.FocusCause = TEXT("Navigation");
	Focus.NewWidget.ClassName = TEXT("SButton"); Focus.NewWidget.DebugName = TEXT("NextButton");
	FNavLogRecord Exec = Rec(3, ENavLogEventType::ExecuteNavigation, 0);
	FNavLogRecord Attempt = Rec(2, ENavLogEventType::AttemptNavigation, 0);
	Attempt.NavDirection = TEXT("Down");
	FNavLogRecord Input = Rec(1, ENavLogEventType::Input, 0);
	Input.KeyName = FName(TEXT("Gamepad_DPad_Down"));
	// A real input->nav->focus chain occurs within a single frame; place all records in
	// the same frame so they fall inside ReconstructPath's +/-1 FrameCounter window.
	Focus.FrameCounter = Exec.FrameCounter = Attempt.FrameCounter = Input.FrameCounter = 100;
	Recs.Add(Focus); Recs.Add(Exec); Recs.Add(Attempt); Recs.Add(Input);

	FFocusPathResult R = NavLogQuery::ReconstructPath(Recs, TEXT("NextButton"), 0);
	TestTrue(TEXT("Found"), R.bFound);
	TestEqual(TEXT("Focus cause"), R.FocusRecord.FocusCause, FString(TEXT("Navigation")));
	TestEqual(TEXT("Linked nav direction"), R.NavigationRecord.NavDirection, FString(TEXT("Down")));
	TestEqual(TEXT("Linked input key"), R.InputRecord.KeyName, FName(TEXT("Gamepad_DPad_Down")));
	TestFalse(TEXT("Not ambiguous"), R.bCorrelationAmbiguous);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogTimelineTest,
	"SlateNav.Query.BuildTimeline", NavLogTest::Flags)

bool FNavLogTimelineTest::RunTest(const FString&)
{
	// newest-first input
	TArray<FNavLogRecord> Recs;
	FNavLogRecord Focus = Rec(3, ENavLogEventType::FocusReceived, 0);
	Focus.FocusCause = TEXT("Navigation");
	Focus.OldWidget.DebugName = TEXT("A"); Focus.NewWidget.DebugName = TEXT("B");
	FNavLogRecord Nav = Rec(2, ENavLogEventType::AttemptNavigation, 0);
	Nav.NavDirection = TEXT("Down");
	Nav.SourceWidget.DebugName = TEXT("S"); Nav.DestinationWidget.DebugName = TEXT("D");
	FNavLogRecord In = Rec(1, ENavLogEventType::Input, 1);
	In.HandlerWidget.DebugName = TEXT("H");
	Recs.Add(Focus); Recs.Add(Nav); Recs.Add(In);

	TArray<FNavLogTimelineEntry> T = NavLogQuery::BuildTimeline(Recs, TEXT(""), TEXT(""), -1, 50);
	TestEqual(TEXT("All three"), T.Num(), 3);
	TestEqual(TEXT("Chronological oldest first (seq 1)"), T[0].Seq, (int64)1);
	TestEqual(TEXT("Newest last (seq 3)"), T.Last().Seq, (int64)3);
	TestEqual(TEXT("Input handler in ToLeaf"), T[0].ToLeaf, FString(TEXT("H")));
	TestEqual(TEXT("Input FromLeaf empty"), T[0].FromLeaf, FString());
	TestEqual(TEXT("Nav source->dest"), T[1].FromLeaf, FString(TEXT("S")));
	TestEqual(TEXT("Nav dest"), T[1].ToLeaf, FString(TEXT("D")));
	TestEqual(TEXT("Focus old->new"), T.Last().FromLeaf, FString(TEXT("A")));
	TestEqual(TEXT("Focus new"), T.Last().ToLeaf, FString(TEXT("B")));

	// User filter keeps only user 1 (the input)
	TArray<FNavLogTimelineEntry> U = NavLogQuery::BuildTimeline(Recs, TEXT(""), TEXT(""), 1, 50);
	TestEqual(TEXT("User filter"), U.Num(), 1);
	TestEqual(TEXT("User-1 is the input"), U[0].Seq, (int64)1);

	// Type filter
	TArray<FNavLogTimelineEntry> F = NavLogQuery::BuildTimeline(Recs, TEXT("AttemptNavigation"), TEXT(""), -1, 50);
	TestEqual(TEXT("Type filter one"), F.Num(), 1);
	TestEqual(TEXT("Type filter matched nav"), F[0].Seq, (int64)2);

	// MaxCount cap keeps the most-recent N, still chronological (cap-then-reverse).
	TArray<FNavLogTimelineEntry> Cap = NavLogQuery::BuildTimeline(Recs, TEXT(""), TEXT(""), -1, 1);
	TestEqual(TEXT("Cap to 1"), Cap.Num(), 1);
	TestEqual(TEXT("Cap keeps newest (seq 3)"), Cap[0].Seq, (int64)3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogReconstructBySeqTest,
	"SlateNav.Query.ReconstructBySeq", NavLogTest::Flags)

bool FNavLogReconstructBySeqTest::RunTest(const FString&)
{
	// newest-first: focus(4) <- attemptnav(2) <- input(1), all same frame so correlation links.
	TArray<FNavLogRecord> Recs;
	FNavLogRecord Focus = Rec(4, ENavLogEventType::FocusReceived, 0);
	Focus.FocusCause = TEXT("Navigation"); Focus.NewWidget.DebugName = TEXT("NextButton");
	FNavLogRecord Attempt = Rec(2, ENavLogEventType::AttemptNavigation, 0);
	Attempt.NavDirection = TEXT("Down");
	FNavLogRecord Input = Rec(1, ENavLogEventType::Input, 0);
	Input.KeyName = FName(TEXT("Gamepad_DPad_Down"));
	Focus.FrameCounter = Attempt.FrameCounter = Input.FrameCounter = 100;
	Recs.Add(Focus); Recs.Add(Attempt); Recs.Add(Input);

	// Hit on a focus seq -> full correlation.
	FFocusPathResult R = NavLogQuery::ReconstructBySeq(Recs, 4);
	TestTrue(TEXT("Found by seq"), R.bFound);
	TestEqual(TEXT("Focus cause"), R.FocusRecord.FocusCause, FString(TEXT("Navigation")));
	TestEqual(TEXT("Linked nav"), R.NavigationRecord.NavDirection, FString(TEXT("Down")));
	TestEqual(TEXT("Linked input"), R.InputRecord.KeyName, FName(TEXT("Gamepad_DPad_Down")));

	// Hit on a non-focus seq -> that record, bare, no correlation.
	FFocusPathResult R2 = NavLogQuery::ReconstructBySeq(Recs, 1);
	TestTrue(TEXT("Found non-focus by seq"), R2.bFound);
	TestEqual(TEXT("Bare record is the input"), R2.FocusRecord.Seq, (int64)1);
	TestEqual(TEXT("No linked nav on bare"), R2.NavigationRecord.NavDirection, FString());

	// Miss.
	FFocusPathResult R3 = NavLogQuery::ReconstructBySeq(Recs, 999);
	TestFalse(TEXT("Miss for absent seq"), R3.bFound);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogCauseFilterTest,
	"SlateNav.Query.FocusCauseFilter", NavLogTest::Flags)

bool FNavLogCauseFilterTest::RunTest(const FString&)
{
	TArray<FNavLogRecord> Recs; // newest-first
	FNavLogRecord A = Rec(3, ENavLogEventType::FocusReceived, 0);
	A.FocusCause = TEXT("SetDirectly"); A.NewWidget.DebugName = TEXT("Coded");
	FNavLogRecord B = Rec(2, ENavLogEventType::FocusReceived, 0);
	B.FocusCause = TEXT("Mouse"); B.NewWidget.DebugName = TEXT("Clicked");
	FNavLogRecord C = Rec(1, ENavLogEventType::Input, 0); // no cause
	C.HandlerWidget.DebugName = TEXT("Handler");
	Recs.Add(A); Recs.Add(B); Recs.Add(C);

	// FilterEvents: SetDirectly returns only the code-driven focus event.
	TArray<FNavLogRecord> Out = NavLogQuery::FilterEvents(Recs, TEXT(""), TEXT(""), TEXT("SetDirectly"), -1, 50);
	TestEqual(TEXT("Only SetDirectly"), Out.Num(), 1);
	TestEqual(TEXT("Matched coded"), Out[0].NewWidget.DebugName, FString(TEXT("Coded")));

	// Empty cause filter = all (input included).
	TArray<FNavLogRecord> All = NavLogQuery::FilterEvents(Recs, TEXT(""), TEXT(""), TEXT(""), -1, 50);
	TestEqual(TEXT("Empty cause = all three"), All.Num(), 3);

	// BuildTimeline cause filter excludes the Input (empty cause).
	TArray<FNavLogTimelineEntry> T = NavLogQuery::BuildTimeline(Recs, TEXT(""), TEXT("Mouse"), -1, 50);
	TestEqual(TEXT("Only Mouse in timeline"), T.Num(), 1);
	TestEqual(TEXT("Mouse entry to-leaf"), T[0].ToLeaf, FString(TEXT("Clicked")));
	return true;
}
#endif
