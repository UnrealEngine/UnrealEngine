// Copyright Epic Games, Inc. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NavLogTestFlags.h"
#include "NavLogUI.h"
#include "NavLogTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogUIColorTest, "SlateNav.UI.EventTypeColorsDistinct", NavLogTest::Flags)
bool FNavLogUIColorTest::RunTest(const FString&)
{
	const FLinearColor Recv = NavLogUI::EventTypeColor(ENavLogEventType::FocusReceived);
	const FLinearColor Lost = NavLogUI::EventTypeColor(ENavLogEventType::FocusLost);
	const FLinearColor Nav  = NavLogUI::EventTypeColor(ENavLogEventType::AttemptNavigation);
	TestFalse(TEXT("received != lost"), Recv.Equals(Lost));
	TestFalse(TEXT("received != nav"),  Recv.Equals(Nav));
	TestTrue(TEXT("green-ish received"), Recv.G > Recv.R && Recv.G > Recv.B);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogUISortTest, "SlateNav.UI.SortEntries", NavLogTest::Flags)
bool FNavLogUISortTest::RunTest(const FString&)
{
	auto Make = [](int64 Seq, double T){ auto E = MakeShared<FNavLogTimelineEntry>(); E->Seq = Seq; E->TimeSeconds = T; return E; };
	TArray<TSharedPtr<FNavLogTimelineEntry>> A = { Make(3, 30.0), Make(1, 10.0), Make(2, 20.0) };

	NavLogUI::SortEntries(A, FName("Seq"), true);
	TestEqual(TEXT("seq asc[0]"), A[0]->Seq, (int64)1);
	TestEqual(TEXT("seq asc[2]"), A[2]->Seq, (int64)3);

	NavLogUI::SortEntries(A, FName("Seq"), false);
	TestEqual(TEXT("seq desc[0]"), A[0]->Seq, (int64)3);

	NavLogUI::SortEntries(A, FName("Time"), true);
	TestEqual(TEXT("time asc[0]"), A[0]->Seq, (int64)1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogUIFormatTest, "SlateNav.UI.FormatEntryLine", NavLogTest::Flags)
bool FNavLogUIFormatTest::RunTest(const FString&)
{
	FNavLogTimelineEntry E;
	E.Seq = 5; E.EventType = ENavLogEventType::FocusReceived; E.FocusCause = TEXT("Mouse");
	E.ToLeaf = TEXT("SButton");
	const FString Line = NavLogUI::FormatEntryLine(E);
	TestTrue(TEXT("has seq"),   Line.Contains(TEXT("5")));
	TestTrue(TEXT("has cause"), Line.Contains(TEXT("Mouse")));
	TestTrue(TEXT("has leaf"),  Line.Contains(TEXT("SButton")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogUIWidgetRefSummaryTest, "SlateNav.UI.WidgetRefSummary", NavLogTest::Flags)
bool FNavLogUIWidgetRefSummaryTest::RunTest(const FString&)
{
	TestEqual(TEXT("both empty"), NavLogUI::WidgetRefSummary(TEXT(""), TEXT("")), FString(TEXT("(none)")));
	TestEqual(TEXT("class only"), NavLogUI::WidgetRefSummary(TEXT("SButton"), TEXT("")), FString(TEXT("SButton")));
	TestEqual(TEXT("debug only"), NavLogUI::WidgetRefSummary(TEXT(""), TEXT("Btn_1")), FString(TEXT("[Btn_1]")));
	TestEqual(TEXT("both"),       NavLogUI::WidgetRefSummary(TEXT("SButton"), TEXT("Btn_1")), FString(TEXT("SButton [Btn_1]")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogUIWidgetPathTest, "SlateNav.UI.FormatWidgetPath", NavLogTest::Flags)
bool FNavLogUIWidgetPathTest::RunTest(const FString&)
{
	TestEqual(TEXT("empty"), NavLogUI::FormatWidgetPath({}), FString(TEXT("(no path)")));
	FNavLogWidgetRef A; A.ClassName = TEXT("A");
	FNavLogWidgetRef B; B.ClassName = TEXT("B"); B.DebugName = TEXT("b");
	TArray<FNavLogWidgetRef> Path = { A, B };
	TestEqual(TEXT("two"), NavLogUI::FormatWidgetPath(Path), FString(TEXT("A\nB [b]")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogUICallstackTest, "SlateNav.UI.FormatCallstack", NavLogTest::Flags)
bool FNavLogUICallstackTest::RunTest(const FString&)
{
	TestEqual(TEXT("empty"), NavLogUI::FormatCallstack({}), FString(TEXT("(no callstack captured)")));
	TArray<FString> Frames = { TEXT("f0"), TEXT("f1") };
	TestEqual(TEXT("two"), NavLogUI::FormatCallstack(Frames), FString(TEXT("f0\nf1")));
	return true;
}
#endif
