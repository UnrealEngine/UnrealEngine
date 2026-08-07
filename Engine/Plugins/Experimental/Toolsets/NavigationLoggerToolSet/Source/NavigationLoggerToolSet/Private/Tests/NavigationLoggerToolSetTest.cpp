// Copyright Epic Games, Inc. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NavLogTestFlags.h"
#include "NavigationLoggerToolSet.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLoggerToolSetRegistersTest,
	"SlateNav.ToolSet.ClassIsToolsetDefinition", NavLogTest::Flags)

bool FNavLoggerToolSetRegistersTest::RunTest(const FString&)
{
	UClass* Cls = UNavigationLoggerToolSet::StaticClass();
	TestNotNull(TEXT("Toolset class exists"), Cls);
	TestTrue(TEXT("Derives from UToolsetDefinition"),
		Cls->IsChildOf(UToolsetDefinition::StaticClass()));
	return true;
}
#endif

#if WITH_SLATE_DEBUGGING && WITH_DEV_AUTOMATION_TESTS
#include "SlateNavigationRecorder.h"
#include "Debugging/SlateDebugging.h"
#include "Widgets/Input/SButton.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Input/Events.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLoggerToolSetEndToEndTest,
	"SlateNav.ToolSet.EndToEndReconstruct", NavLogTest::Flags)

bool FNavLoggerToolSetEndToEndTest::RunTest(const FString&)
{
	UNavigationLoggerToolSet::StartFocusRecording(true, false, 256);

	TSharedRef<SButton> Button = SNew(SButton);
	FWidgetPath NewPath;
	FSlateApplication::Get().FindPathToWidget(Button, NewPath);
	FFocusEvent FocusEvent(EFocusCause::SetDirectly, 0);
	FSlateDebugging::BroadcastFocusReceived(FocusEvent, FWeakWidgetPath(),
		TSharedPtr<SWidget>(), NewPath, Button);

	FNavLogStatus Status = UNavigationLoggerToolSet::GetFocusLogStatus();
	TestTrue(TEXT("Recording"), Status.bRecording);
	TestTrue(TEXT("Has a record"), Status.RecordCount >= 1);

	TArray<FNavLogRecord> Events = UNavigationLoggerToolSet::GetFocusEvents(TEXT(""), TEXT(""), TEXT(""), -1, 10, true);
	TestTrue(TEXT("Returned events"), Events.Num() >= 1);

	// GetFocusEvents is now LEAN: no callstack names (symbolication only on ReconstructFocusPath).
	const FNavLogRecord* Focus = Events.FindByPredicate(
		[](const FNavLogRecord& R){ return R.EventType == ENavLogEventType::FocusReceived; });
	TestNotNull(TEXT("Focus event present"), Focus);
	if (Focus)
	{
		TestEqual(TEXT("GetFocusEvents carries no callstack (lean)"), Focus->Callstack.Num(), 0);
	}

	// ReconstructFocusPath is the deep-dive: it DOES symbolicate the callstack.
	FFocusPathResult Path = UNavigationLoggerToolSet::ReconstructFocusPath(TEXT(""), 0);
	TestTrue(TEXT("Path found"), Path.bFound);
	TestTrue(TEXT("Path callstack symbolicated"), Path.Callstack.Num() > 0);

	UNavigationLoggerToolSet::StopFocusRecording();
	UNavigationLoggerToolSet::ClearFocusLog();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLoggerToolSetTimelineTest,
	"SlateNav.ToolSet.Timeline", NavLogTest::Flags)

bool FNavLoggerToolSetTimelineTest::RunTest(const FString&)
{
	UNavigationLoggerToolSet::StartFocusRecording(false, false, 256);

	TSharedRef<SButton> Button = SNew(SButton);
	FWidgetPath NewPath;
	FSlateApplication::Get().FindPathToWidget(Button, NewPath);
	FFocusEvent FocusEvent(EFocusCause::SetDirectly, 0);
	FSlateDebugging::BroadcastFocusReceived(FocusEvent, FWeakWidgetPath(), TSharedPtr<SWidget>(), NewPath, Button);

	TArray<FNavLogTimelineEntry> Timeline = UNavigationLoggerToolSet::GetFocusTimeline(50, TEXT(""), TEXT(""), -1);
	TestTrue(TEXT("Timeline has an entry"), Timeline.Num() >= 1);
	const FNavLogTimelineEntry& Last = Timeline.Last();
	TestEqual(TEXT("Last entry is FocusReceived"), Last.EventType, ENavLogEventType::FocusReceived);
	TestEqual(TEXT("Cause SetDirectly"), Last.FocusCause, FString(TEXT("SetDirectly")));

	UNavigationLoggerToolSet::StopFocusRecording();
	UNavigationLoggerToolSet::ClearFocusLog();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLoggerToolSetDetailBySeqTest,
	"SlateNav.ToolSet.DetailBySeq", NavLogTest::Flags)

bool FNavLoggerToolSetDetailBySeqTest::RunTest(const FString&)
{
	UNavigationLoggerToolSet::StartFocusRecording(true, false, 256);

	TSharedRef<SButton> Button = SNew(SButton);
	FWidgetPath NewPath;
	FSlateApplication::Get().FindPathToWidget(Button, NewPath);
	FFocusEvent FocusEvent(EFocusCause::SetDirectly, 0);
	FSlateDebugging::BroadcastFocusReceived(FocusEvent, FWeakWidgetPath(), TSharedPtr<SWidget>(), NewPath, Button);

	// Learn the seq from the timeline, then fetch that exact event's detail.
	TArray<FNavLogTimelineEntry> Timeline = UNavigationLoggerToolSet::GetFocusTimeline(50, TEXT(""), TEXT(""), -1);
	TestTrue(TEXT("Timeline has an entry"), Timeline.Num() >= 1);
	const int64 Seq = Timeline.Last().Seq;

	FFocusPathResult R = UNavigationLoggerToolSet::GetFocusEventDetail(Seq);
	TestTrue(TEXT("Detail found by seq"), R.bFound);
	TestEqual(TEXT("Right record"), R.FocusRecord.Seq, Seq);
	TestTrue(TEXT("Callstack symbolicated in detail"), R.Callstack.Num() > 0);

	// A bogus seq -> not found.
	FFocusPathResult Miss = UNavigationLoggerToolSet::GetFocusEventDetail(Seq + 999999);
	TestFalse(TEXT("Miss for bogus seq"), Miss.bFound);

	UNavigationLoggerToolSet::StopFocusRecording();
	UNavigationLoggerToolSet::ClearFocusLog();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLoggerToolSetNoPathTest,
	"SlateNav.ToolSet.EventsNoPath", NavLogTest::Flags)

bool FNavLoggerToolSetNoPathTest::RunTest(const FString&)
{
	UNavigationLoggerToolSet::StartFocusRecording(false, false, 256);

	TSharedRef<SButton> Button = SNew(SButton);
	FWidgetPath NewPath;
	FSlateApplication::Get().FindPathToWidget(Button, NewPath);
	FFocusEvent FocusEvent(EFocusCause::SetDirectly, 0);
	FSlateDebugging::BroadcastFocusReceived(FocusEvent, FWeakWidgetPath(), TSharedPtr<SWidget>(), NewPath, Button);

	// bIncludePath=false -> records come back with an empty path but populated leaf.
	TArray<FNavLogRecord> Lean = UNavigationLoggerToolSet::GetFocusEvents(TEXT(""), TEXT(""), TEXT(""), -1, 10, /*bIncludePath*/false);
	const FNavLogRecord* Focus = Lean.FindByPredicate(
		[](const FNavLogRecord& R){ return R.EventType == ENavLogEventType::FocusReceived; });
	TestNotNull(TEXT("Focus event present"), Focus);
	if (Focus)
	{
		TestEqual(TEXT("Path omitted when bIncludePath=false"), Focus->NewWidgetPath.Num(), 0);
		TestFalse(TEXT("Leaf still populated"), Focus->NewWidget.DebugName.IsEmpty());
	}

	UNavigationLoggerToolSet::StopFocusRecording();
	UNavigationLoggerToolSet::ClearFocusLog();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogRecorderTryGetBySeqTest,
	"SlateNav.Recorder.TryGetRecordBySeq", NavLogTest::Flags)

bool FNavLogRecorderTryGetBySeqTest::RunTest(const FString&)
{
	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();
	FNavLogRecorderConfig Cfg; Cfg.bCaptureCommonUIIntent = false; Cfg.bCaptureCallstack = false;
	Rec.Start(Cfg);

	TSharedRef<SButton> Button = SNew(SButton);
	FWidgetPath NewPath;
	FSlateApplication::Get().FindPathToWidget(Button, NewPath);
	FFocusEvent FocusEvent(EFocusCause::SetDirectly, 0);
	FSlateDebugging::BroadcastFocusReceived(FocusEvent, FWeakWidgetPath(), TSharedPtr<SWidget>(), NewPath, Button);

	TArray<FNavLogRecord> Recs;
	Rec.GetRecordsNewestFirst(Recs);
	TestTrue(TEXT("Have a record"), Recs.Num() >= 1);
	const int64 Seq = Recs[0].Seq;

	FNavLogRecord Hit;
	TestTrue(TEXT("Hit by seq"), Rec.TryGetRecordBySeq(Seq, Hit));
	TestEqual(TEXT("Right record"), Hit.Seq, Seq);
	FNavLogRecord Miss;
	TestFalse(TEXT("Miss for bogus seq"), Rec.TryGetRecordBySeq(Seq + 999999, Miss));

	Rec.Stop();
	Rec.Clear();
	return true;
}
#endif
