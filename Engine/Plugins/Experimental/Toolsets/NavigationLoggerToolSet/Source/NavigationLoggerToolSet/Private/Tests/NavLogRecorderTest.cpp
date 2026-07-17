// Copyright Epic Games, Inc. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NavLogTestFlags.h"
#include "SlateNavigationRecorder.h"
#include "NavLogCommonUIIntent.h"
#include "Debugging/SlateDebugging.h"
#include "Widgets/Input/SButton.h"
#include "Layout/WidgetPath.h"
#include "Input/Events.h"
#include "Types/SlateEnums.h"
#include "Input/NavigationReply.h"
#include "SlateNavigationRecorder.h" // FNavLogRecorderConfig (already included below the ifdef too; harmless)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogConfigDefaultBufferTest,
	"SlateNav.Config.DefaultBufferSize", NavLogTest::Flags)

bool FNavLogConfigDefaultBufferTest::RunTest(const FString&)
{
	FNavLogRecorderConfig Cfg;
	TestEqual(TEXT("Default buffer raised to 16384"), Cfg.BufferSize, 16384);
	return true;
}

#if WITH_SLATE_DEBUGGING
#include "Framework/Application/SlateApplication.h" // FSlateApplication::Get() full definition (only forward-declared transitively; unity builds masked the missing include)
#include "HAL/IConsoleManager.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogRecorderFocusTest,
	"SlateNav.Recorder.CapturesFocusReceived", NavLogTest::Flags)

bool FNavLogRecorderFocusTest::RunTest(const FString&)
{
	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();
	FNavLogRecorderConfig Cfg; Cfg.bCaptureCommonUIIntent = false; Cfg.bCaptureCallstack = true;
	Rec.Start(Cfg);

	TSharedRef<SButton> Button = SNew(SButton);
	FWidgetPath EmptyOld;
	FWidgetPath NewPath; // leaf-only path is fine for the handler
	FSlateApplication::Get().FindPathToWidget(Button, NewPath);

	FFocusEvent FocusEvent(EFocusCause::Navigation, 0);
	FSlateDebugging::BroadcastFocusReceived(
		FocusEvent, FWeakWidgetPath(), TSharedPtr<SWidget>(), NewPath, Button);

	TArray<FNavLogRecord> Records;
	Rec.GetRecordsNewestFirst(Records);
	Rec.Stop();

	TestTrue(TEXT("At least one record"), Records.Num() >= 1);
	const FNavLogRecord& R = Records[0];
	TestEqual(TEXT("Is FocusReceived"), R.EventType, ENavLogEventType::FocusReceived);
	TestEqual(TEXT("Cause is Navigation"), R.FocusCause, FString(TEXT("Navigation")));
	// Capture now stores raw addresses; names are resolved lazily at query time, so the
	// recorder-side record has addresses but NOT yet symbolicated names.
	TestTrue(TEXT("Callstack addresses captured"), R.CallstackAddrs.Num() > 0);
	TestEqual(TEXT("Names not resolved at capture time"), R.Callstack.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogRecorderNavTest,
	"SlateNav.Recorder.CapturesNavigation", NavLogTest::Flags)

bool FNavLogRecorderNavTest::RunTest(const FString&)
{
	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();
	FNavLogRecorderConfig Cfg; Cfg.bCaptureCommonUIIntent = false;
	Rec.Start(Cfg);

	TSharedRef<SButton> Source = SNew(SButton);
	TSharedRef<SButton> Dest = SNew(SButton);
	FWidgetPath SourcePath;
	FSlateApplication::Get().FindPathToWidget(Source, SourcePath);

	FNavigationEvent NavEvent(FModifierKeysState(), 0, EUINavigation::Down,
		ENavigationGenesis::Keyboard);
	FNavigationReply Reply = FNavigationReply::Explicit(Dest);

	FSlateDebugging::BroadcastAttemptNavigation(
		NavEvent, Reply, SourcePath, Dest, ESlateDebuggingNavigationMethod::Explicit);

	TArray<FNavLogRecord> Records;
	Rec.GetRecordsNewestFirst(Records);
	Rec.Stop();

	const FNavLogRecord* NavRec = Records.FindByPredicate(
		[](const FNavLogRecord& R){ return R.EventType == ENavLogEventType::AttemptNavigation; });
	TestNotNull(TEXT("Nav record present"), NavRec);
	if (NavRec)
	{
		TestEqual(TEXT("Direction Down"), NavRec->NavDirection, FString(TEXT("Down")));
	}
	return true;
}

// Regression: high-frequency pointer-motion input (e.g. MouseMove) must NOT be recorded,
// otherwise it floods the ring buffer and evicts the focus/navigation records. Key input
// must still be recorded.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogRecorderInputFilterTest,
	"SlateNav.Recorder.FiltersNoisyInput", NavLogTest::Flags)

bool FNavLogRecorderInputFilterTest::RunTest(const FString&)
{
	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();
	FNavLogRecorderConfig Cfg; Cfg.bCaptureCommonUIIntent = false; Cfg.bCaptureCallstack = false;
	Rec.Start(Cfg);

	TSharedPtr<SWidget> W = SNew(SButton);
	const FReply Unhandled = FReply::Unhandled();
	Rec.OnInputEvent(ESlateDebuggingInputEvent::MouseMove, Unhandled, W);   // dropped
	Rec.OnInputEvent(ESlateDebuggingInputEvent::MouseEnter, Unhandled, W);  // dropped
	Rec.OnInputEvent(ESlateDebuggingInputEvent::KeyDown, Unhandled, W);     // recorded

	TArray<FNavLogRecord> Records;
	Rec.GetRecordsNewestFirst(Records);
	Rec.Stop();

	int32 InputCount = 0;
	for (const FNavLogRecord& R : Records) { if (R.EventType == ENavLogEventType::Input) { ++InputCount; } }
	TestEqual(TEXT("Only the key input recorded; mouse-move/enter dropped"), InputCount, 1);
	return true;
}

// SlateNav.CaptureCallstack 0 must suppress address capture entirely.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogRecorderCallstackCVarTest,
	"SlateNav.Recorder.CallstackCVarGate", NavLogTest::Flags)

bool FNavLogRecorderCallstackCVarTest::RunTest(const FString&)
{
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SlateNav.CaptureCallstack"));
	TestNotNull(TEXT("CVar exists"), CVar);
	if (!CVar) { return false; }
	const int32 Saved = CVar->GetInt();

	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();
	FNavLogRecorderConfig Cfg; Cfg.bCaptureCommonUIIntent = false; Cfg.bCaptureCallstack = true;
	Rec.Start(Cfg);
	CVar->Set(0, ECVF_SetByCode); // override AFTER Start's sync, before the event

	TSharedRef<SButton> Button = SNew(SButton);
	FWidgetPath NewPath;
	FSlateApplication::Get().FindPathToWidget(Button, NewPath);
	FFocusEvent FocusEvent(EFocusCause::SetDirectly, 0);
	FSlateDebugging::BroadcastFocusReceived(FocusEvent, FWeakWidgetPath(), TSharedPtr<SWidget>(), NewPath, Button);

	TArray<FNavLogRecord> Records;
	Rec.GetRecordsNewestFirst(Records);
	Rec.Stop();
	CVar->Set(Saved, ECVF_SetByCode);

	TestTrue(TEXT("Have a record"), Records.Num() >= 1);
	TestEqual(TEXT("No addresses captured when CVar=0"), Records[0].CallstackAddrs.Num(), 0);
	return true;
}

// Start() must override even a prior CONSOLE set of SlateNav.CaptureCallstack. A plain
// Set(...,ECVF_SetByCode) would be rejected by CanChange after a console set; SetWithCurrentPriority
// must win so the StartFocusRecording argument is honored.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogRecorderCallstackStartOverridesConsoleTest,
	"SlateNav.Recorder.CallstackStartOverridesConsole", NavLogTest::Flags)

bool FNavLogRecorderCallstackStartOverridesConsoleTest::RunTest(const FString&)
{
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SlateNav.CaptureCallstack"));
	TestNotNull(TEXT("CVar exists"), CVar);
	if (!CVar) { return false; }
	const int32 Saved = CVar->GetInt();

	// Simulate a user disabling capture from the console (higher priority than SetByCode).
	CVar->Set(0, ECVF_SetByConsole);

	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();
	FNavLogRecorderConfig Cfg; Cfg.bCaptureCommonUIIntent = false; Cfg.bCaptureCallstack = true;
	Rec.Start(Cfg); // must override the console value

	const int32 AfterStart = CVar->GetInt();
	Rec.Stop();
	CVar->Set(Saved, ECVF_SetByConsole);

	TestEqual(TEXT("Start() overrode the console set"), AfterStart, 1);
	return true;
}

// Regression: a KeyChar event is delivered as FCharacterEvent, NOT FKeyEvent. OnProcessInput
// must not static_cast it to FKeyEvent (that read a bogus FKey and crashed releasing its cached
// TSharedPtr<FKeyDetails>). KeyChar carries no key, so the recorded input's KeyName must be None.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogRecorderKeyCharNoCrashTest,
	"SlateNav.Recorder.KeyCharDoesNotCrash", NavLogTest::Flags)

bool FNavLogRecorderKeyCharNoCrashTest::RunTest(const FString&)
{
	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();
	FNavLogRecorderConfig Cfg; Cfg.bCaptureCommonUIIntent = false; Cfg.bCaptureCallstack = false;
	Rec.Start(Cfg);

	// FCharacterEvent is the real runtime type behind a KeyChar event; casting it to FKeyEvent
	// (as the old code did) is undefined behaviour. This call must not crash.
	FCharacterEvent CharEvent(TEXT('a'), FModifierKeysState(), 0, false);
	Rec.OnProcessInput(ESlateDebuggingInputEvent::KeyChar, CharEvent);

	const FReply Unhandled = FReply::Unhandled();
	TSharedPtr<SWidget> W = SNew(SButton);
	Rec.OnInputEvent(ESlateDebuggingInputEvent::KeyChar, Unhandled, W);

	TArray<FNavLogRecord> Records;
	Rec.GetRecordsNewestFirst(Records);
	Rec.Stop();

	const FNavLogRecord* KeyCharRec = Records.FindByPredicate(
		[](const FNavLogRecord& R){ return R.EventType == ENavLogEventType::Input; });
	TestNotNull(TEXT("KeyChar input recorded"), KeyCharRec);
	if (KeyCharRec)
	{
		TestTrue(TEXT("KeyChar carries no key name"), KeyCharRec->KeyName.IsNone());
	}
	return true;
}

// GetNextSeq() must climb as events arrive and reset to 0 on (re)Start — the cheap signal the
// editor window polls to detect new events and buffer resets (incl. resets driven by the MCP tools).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogRecorderNextSeqResetsTest,
	"SlateNav.Recorder.NextSeqResetsOnStart", NavLogTest::Flags)

bool FNavLogRecorderNextSeqResetsTest::RunTest(const FString&)
{
	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();
	FNavLogRecorderConfig Cfg; Cfg.bCaptureCommonUIIntent = false; Cfg.bCaptureCallstack = false;
	Rec.Start(Cfg);
	TestEqual(TEXT("Fresh Start -> NextSeq 0"), Rec.GetNextSeq(), (int64)0);

	TSharedRef<SButton> Button = SNew(SButton);
	FWidgetPath NewPath;
	FSlateApplication::Get().FindPathToWidget(Button, NewPath);
	FFocusEvent FocusEvent(EFocusCause::SetDirectly, 0);
	FSlateDebugging::BroadcastFocusReceived(FocusEvent, FWeakWidgetPath(), TSharedPtr<SWidget>(), NewPath, Button);
	TestTrue(TEXT("NextSeq climbed after an event"), Rec.GetNextSeq() > 0);

	Rec.Start(Cfg); // re-Start resets the sequence back to 0
	TestEqual(TEXT("Re-Start -> NextSeq back to 0"), Rec.GetNextSeq(), (int64)0);
	Rec.Stop();
	Rec.Clear();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogSelfFilterTest,
	"SlateNav.Recorder.IgnoresOwnWindowEvents", NavLogTest::Flags)

bool FNavLogSelfFilterTest::RunTest(const FString&)
{
	TSharedRef<SVerticalBox> Root = SNew(SVerticalBox);
	TSharedRef<SBox> Child = SNew(SBox);
	Root->AddSlot()[ Child ];
	TSharedRef<SBox> Outsider = SNew(SBox);

	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();
	Rec.SetOwnWindowRoot(Root);

	TestTrue(TEXT("root is inside own window"),       Rec.IsInsideOwnWindow(&Root.Get()));
	TestTrue(TEXT("descendant is inside own window"), Rec.IsInsideOwnWindow(&Child.Get()));
	TestFalse(TEXT("unrelated widget is outside"),    Rec.IsInsideOwnWindow(&Outsider.Get()));

	Rec.SetOwnWindowRoot(nullptr);
	TestFalse(TEXT("null root -> nothing is inside"), Rec.IsInsideOwnWindow(&Child.Get()));
	return true;
}

// Regression: a focus event whose OLD widget is inside our own window (focus LEAVING the tab) must
// be filtered. The self-filter previously inspected only NewFocusedWidget, so a FocusLost from our
// own widget leaked into the log when focus moved out to an external widget.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogSelfFilterOldWidgetTest,
	"SlateNav.Recorder.IgnoresOwnWindowFocusLost", NavLogTest::Flags)

bool FNavLogSelfFilterOldWidgetTest::RunTest(const FString&)
{
	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();
	FNavLogRecorderConfig Cfg; Cfg.bCaptureCommonUIIntent = false; Cfg.bCaptureCallstack = false;
	Rec.Start(Cfg);

	TSharedRef<SVerticalBox> Root = SNew(SVerticalBox);
	TSharedRef<SButton> Inside = SNew(SButton);
	Root->AddSlot()[ Inside ];
	TSharedRef<SButton> Outside = SNew(SButton);
	Rec.SetOwnWindowRoot(Root);

	// Focus leaves the tab: OLD = Inside (ours), NEW = Outside (external). Path is irrelevant here —
	// the self-filter runs before any path is built — so an empty new path keeps the test minimal.
	FFocusEvent FocusEvent(EFocusCause::SetDirectly, 0);
	FSlateDebugging::BroadcastFocusLost(FocusEvent, FWeakWidgetPath(), Inside, FWidgetPath(), Outside);

	TArray<FNavLogRecord> Records;
	Rec.GetRecordsNewestFirst(Records);
	Rec.SetOwnWindowRoot(nullptr);
	Rec.Stop();
	Rec.Clear();

	TestEqual(TEXT("FocusLost from our own widget is filtered out"), Records.Num(), 0);
	return true;
}

// Regression: when the tab is reopened the new instance re-registers its root; the OLD instance's
// destructor must NOT clear the live registration. ClearOwnWindowRootIf(Expected) clears only when
// Expected is still the registered owner.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogOwnRootReopenTest,
	"SlateNav.Recorder.OwnRootReopenKeepsLiveRegistration", NavLogTest::Flags)

bool FNavLogOwnRootReopenTest::RunTest(const FString&)
{
	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();
	TSharedRef<SBox> OldRoot = SNew(SBox);
	TSharedRef<SBox> NewRoot = SNew(SBox);

	Rec.SetOwnWindowRoot(OldRoot);            // old tab registers
	Rec.SetOwnWindowRoot(NewRoot);            // reopened tab re-registers (both instances alive)

	Rec.ClearOwnWindowRootIf(&OldRoot.Get()); // old tab tears down -> must be a no-op
	TestTrue(TEXT("live (new) registration survives old-tab teardown"), Rec.IsInsideOwnWindow(&NewRoot.Get()));

	Rec.ClearOwnWindowRootIf(&NewRoot.Get()); // genuine owner tears down
	TestFalse(TEXT("owner clear removes registration"), Rec.IsInsideOwnWindow(&NewRoot.Get()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogCandidateBuilderTest,
	"SlateNav.Recorder.BuildsNavCandidates", NavLogTest::Flags)

bool FNavLogCandidateBuilderTest::RunTest(const FString&)
{
	TSharedRef<SBox> A = SNew(SBox);   // winner
	TSharedRef<SBox> B = SNew(SBox);
	TSharedRef<SBox> C = SNew(SBox);

	TArray<TPair<const SWidget*, FString>> Considered;
	Considered.Emplace(&A.Get(), TEXT("Valid"));
	Considered.Emplace(&B.Get(), TEXT("DoesNotIntersect"));
	Considered.Emplace(&C.Get(), TEXT("Disabled"));

	TArray<FNavLogNavCandidate> Out = NavLogTypes::BuildNavCandidates(Considered, &A.Get());
	TestEqual(TEXT("three candidates"), Out.Num(), 3);
	int32 WinnerCount = 0; FString WinnerReason;
	for (const FNavLogNavCandidate& Cand : Out) { if (Cand.bIsWinner) { ++WinnerCount; WinnerReason = Cand.Reason; } }
	TestEqual(TEXT("exactly one winner"), WinnerCount, 1);
	TestEqual(TEXT("winner reason preserved"), WinnerReason, FString(TEXT("Valid")));

	TSharedRef<SBox> D = SNew(SBox);
	TArray<FNavLogNavCandidate> Out2 = NavLogTypes::BuildNavCandidates(Considered, &D.Get());
	TestEqual(TEXT("winner appended"), Out2.Num(), 4);
	TestTrue(TEXT("last entry is winner"), Out2.Last().bIsWinner);

	TArray<FNavLogNavCandidate> Out3 = NavLogTypes::BuildNavCandidates(Considered, nullptr);
	int32 W3 = 0; for (const FNavLogNavCandidate& Cand : Out3) { if (Cand.bIsWinner) { ++W3; } }
	TestEqual(TEXT("no winner flagged"), W3, 0);
	return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogIntentNoRouterTest,
	"SlateNav.Intent.NoRouterIsInvalid", NavLogTest::Flags)

bool FNavLogIntentNoRouterTest::RunTest(const FString&)
{
	// With no PIE world / local player, intent must be gracefully invalid, not crash.
	FNavLogCommonUIIntent Intent = NavLogCommonUI::CaptureCommonUIIntent(0);
	TestFalse(TEXT("Invalid when no router"), Intent.bValid);
	return true;
}
#endif
