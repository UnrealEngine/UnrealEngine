// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneLogTests.h"
#include "Async/Async.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformProcess.h"
#include "JsonObjectConverter.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "ModularTestSuite.h"
#include "PlayCheckSceneLogCapture.h"
#include "PlayCheckSceneRecorder.h"
#include "PlayCheckSceneSnapshot.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"
#include <atomic>

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckSceneLogTests)

using namespace UE::PlayCheckScene;

namespace
{
	const TCHAR* const ExceptionDescription = TEXT("PCS_EXC Accessed None trying to read property Target");
	const TCHAR* const ExceptionSite = TEXT("BP_Door_C.Open");

	// What the engine writes for a script exception: the LogScript warning before the delegate, the PIE error during it.
	void LogExceptionWarning()
	{
		FLogCapture::Get().Serialize(*FString::Printf(TEXT("Script Msg: %s"), ExceptionDescription), ELogVerbosity::Warning, TEXT("LogScript"));
	}
	void LogExceptionPIEError()
	{
		FLogCapture::Get().Serialize(*FString::Printf(TEXT("Blueprint Runtime Error: \"%s\". Node: Open Graph: EventGraph"), ExceptionDescription), ELogVerbosity::Error, TEXT("PIE"));
	}
	void ThrowException(const int32 PIEInstance = INDEX_NONE)
	{
		FLogCapture::Get().CaptureScriptException(ExceptionDescription, ExceptionSite, EBlueprintExceptionType::AccessViolation, TEXT("BP_Door_C.Open\nBP_Door_C.ExecuteUbergraph_BP_Door"), PIEInstance);
	}
}

FString UPlayCheckSceneLogTestBase::GetTags_Implementation() const
{
	return TEXT("[PlayCheck][PlayCheckScene][Log]");
}

void UPlayCheckSceneLogTestBase::Teardown_Implementation(UModularTestSuite* Suite)
{
	for (const TSharedPtr<FLogSubscription>& Subscription : Subscriptions)
	{
		FLogCapture::Get().Unsubscribe(Subscription);
	}
	Subscriptions.Reset();
	Super::Teardown_Implementation(Suite);
}

TSharedRef<FLogSubscription> UPlayCheckSceneLogTestBase::Subscribe(const int32 PIEInstance, const ELogVerbosity::Type MostVerbose, const FString& CategoryPattern)
{
	TSharedRef<FLogSubscription> Subscription = FLogCapture::Get().Subscribe(PIEInstance, MostVerbose, CategoryPattern);
	Subscriptions.Add(Subscription);
	return Subscription;
}

void UPlayCheckSceneLogTestBase::Log(const TCHAR* const Message, const ELogVerbosity::Type Verbosity, const FName Category)
{
	FLogCapture::Get().Serialize(Message, Verbosity, Category);
}

TArray<FCapturedLogLineRef> UPlayCheckSceneLogTestBase::DrainMarked(FLogSubscription& Subscription, const TCHAR* const Marker, int64* const OutDropped)
{
	int64 Dropped = 0;
	TArray<FCapturedLogLineRef> Lines = Subscription.Drain(Dropped);
	if (OutDropped != nullptr)
	{
		*OutDropped = Dropped;
	}
	Lines.RemoveAll([Marker](const FCapturedLogLineRef& Line) { return !Line->Message.Contains(Marker); });
	return Lines;
}

void UPlayCheckSceneTest_CapturesLinesOnceForEverySubscriber::RunTest_Implementation(UModularTestSuite* Suite)
{
	const TSharedRef<FLogSubscription> Warnings = Subscribe(INDEX_NONE, ELogVerbosity::Warning);
	const TSharedRef<FLogSubscription> Everything = Subscribe(INDEX_NONE, ELogVerbosity::Log);
	// The flag bits UE_LOG can carry are not part of the verbosity; a colour change is not a line.
	Log(TEXT("PCS_CAP warning"), static_cast<ELogVerbosity::Type>(ELogVerbosity::Warning | ELogVerbosity::BreakOnLog));
	Log(TEXT("PCS_CAP display"), ELogVerbosity::Display);
	Log(TEXT("PCS_CAP colour"), ELogVerbosity::SetColor);
	Log(TEXT("PCS_CAP too verbose"), ELogVerbosity::Verbose);

	const TArray<FCapturedLogLineRef> WarningLines = DrainMarked(*Warnings, TEXT("PCS_CAP"));
	const TArray<FCapturedLogLineRef> AllLines = DrainMarked(*Everything, TEXT("PCS_CAP"));
	TEST_REQUIRE_EQUAL_INT(TEXT("the Warning subscriber takes only the warning"), WarningLines.Num(), 1);
	TEST_REQUIRE_EQUAL_INT(TEXT("the Log subscriber takes the warning and the display line, not the colour or the Verbose line"), AllLines.Num(), 2);
	const FCapturedLogLine& Warning = WarningLines[0].Get();
	TEST_ASSERT_TRUE(TEXT("its verbosity without the flag bits"), Warning.Verbosity == ELogVerbosity::Warning);
	TEST_ASSERT_TRUE(TEXT("built once and shared by both subscribers"), &AllLines[0].Get() == &Warning);
	TEST_ASSERT_TRUE(TEXT("stamped with this frame and thread"), Warning.Frame == GFrameCounter && Warning.bGameThread && Warning.PIEInstance == INDEX_NONE);
	TEST_ASSERT_TRUE(TEXT("a plain line, in its category"), Warning.Kind == ECapturedLogKind::Line && Warning.Category == FName(TEXT("LogTemp")) && !Warning.bTruncated);
	TEST_ASSERT_TRUE(TEXT("the display line is the second"), AllLines[1]->Verbosity == ELogVerbosity::Display);
}

void UPlayCheckSceneTest_CapsTheQueueAndMarksCuts::RunTest_Implementation(UModularTestSuite* Suite)
{
	const TSharedRef<FLogSubscription> Everything = Subscribe(INDEX_NONE, ELogVerbosity::Log);
	const TSharedRef<FLogSubscription> OneCategory = Subscribe(INDEX_NONE, ELogVerbosity::Log, TEXT("/^LogPCSWanted$/"));
	constexpr int32 Extra = 5;
	for (int32 Index = 0; Index < FLogSubscription::MaxQueuedLines + Extra; ++Index)
	{
		Log(TEXT("PCS_QUEUE flood"), ELogVerbosity::Log);
	}
	Log(TEXT("PCS_QUEUE wanted"), ELogVerbosity::Log, TEXT("LogPCSWanted"));

	int64 Dropped = 0;
	const TArray<FCapturedLogLineRef> Kept = Everything->Drain(Dropped);
	TEST_ASSERT_EQUAL_INT(TEXT("the queue holds at most MaxQueuedLines"), Kept.Num(), FLogSubscription::MaxQueuedLines);
	TEST_ASSERT_TRUE(TEXT("and counts the rest as dropped"), Dropped >= Extra);
	Everything->Drain(Dropped);
	TEST_ASSERT_TRUE(TEXT("a drain resets the dropped count"), Dropped == 0);

	int64 FilteredDropped = 0;
	const TArray<FCapturedLogLineRef> Wanted = OneCategory->Drain(FilteredDropped);
	TEST_ASSERT_TRUE(TEXT("lines from other categories never take queue space"), Wanted.Num() == 1 && FilteredDropped == 0 && Wanted[0]->Message.Contains(TEXT("wanted")));

	const FString Long = TEXT("PCS_QUEUE long ") + FString::ChrN(FLogCapture::MaxMessageChars + 100, TEXT('x'));
	Log(*Long, ELogVerbosity::Log);
	Log(TEXT("PCS_QUEUE short"), ELogVerbosity::Log);
	const TArray<FCapturedLogLineRef> Cut = DrainMarked(*Everything, TEXT("PCS_QUEUE"));
	TEST_REQUIRE_EQUAL_INT(TEXT("both lines"), Cut.Num(), 2);
	TEST_ASSERT_TRUE(TEXT("a long message is cut and marked"), Cut[0]->Message.Len() == FLogCapture::MaxMessageChars && Cut[0]->bTruncated);
	TEST_ASSERT_FALSE(TEXT("a short one is not marked"), Cut[1]->bTruncated);
}

void UPlayCheckSceneTest_StopsDeliveringOnceUnsubscribed::RunTest_Implementation(UModularTestSuite* Suite)
{
	const TSharedRef<FLogSubscription> Subscription = Subscribe(INDEX_NONE, ELogVerbosity::Log);
	std::atomic<bool> bStop{ false };
	std::atomic<int32> Logged{ 0 };
	TFuture<void> Logger = Async(EAsyncExecution::Thread, [&bStop, &Logged]()
	{
		while (!bStop.load())
		{
			FLogCapture::Get().Serialize(TEXT("PCS_UNSUB from a worker"), ELogVerbosity::Log, TEXT("LogTemp"));
			Logged.fetch_add(1);
		}
	});
	while (Logged.load() < 100)
	{
		FPlatformProcess::Sleep(0.001f);
	}
	FLogCapture::Get().Unsubscribe(Subscription);
	const int32 LoggedAtUnsubscribe = Logged.load();
	const TArray<FCapturedLogLineRef> Queued = DrainMarked(*Subscription, TEXT("PCS_UNSUB"));
	// The worker keeps logging well past the unsubscribe.
	while (Logged.load() < LoggedAtUnsubscribe + 100)
	{
		FPlatformProcess::Sleep(0.001f);
	}
	const TArray<FCapturedLogLineRef> After = DrainMarked(*Subscription, TEXT("PCS_UNSUB"));
	bStop.store(true);
	Logger.Wait();
	TEST_ASSERT_TRUE(TEXT("what was queued before unsubscribing is all there"), Queued.Num() >= 100 && Queued.Num() <= LoggedAtUnsubscribe + 1);
	TEST_ASSERT_EQUAL_INT(TEXT("nothing arrives after"), After.Num(), 0);
	TEST_ASSERT_FALSE(TEXT("lines from the worker say so"), Queued.Num() > 0 && Queued[0]->bGameThread);
}

void UPlayCheckSceneTest_ReplacesAnExceptionsEchoes::RunTest_Implementation(UModularTestSuite* Suite)
{
	const TSharedRef<FLogSubscription> Everything = Subscribe(INDEX_NONE, ELogVerbosity::Log);
	// Takes LogScript but not the BlueprintException category, so it never gets the exception, and keeps the echoes.
	const TSharedRef<FLogSubscription> ScriptOnly = Subscribe(INDEX_NONE, ELogVerbosity::Log, TEXT("/^LogScript$/"));
	++GFrameCounter;
	LogExceptionWarning();
	Log(TEXT("PCS_EXC an unrelated script warning"), ELogVerbosity::Warning, TEXT("LogScript"));
	ThrowException();
	LogExceptionPIEError();

	const TArray<FCapturedLogLineRef> Lines = DrainMarked(*Everything, TEXT("PCS_EXC"));
	TEST_REQUIRE_EQUAL_INT(TEXT("the unrelated warning and the exception, without its two echoes"), Lines.Num(), 2);
	TEST_ASSERT_TRUE(TEXT("the unrelated warning stays"), Lines[0]->Message.Contains(TEXT("unrelated")));
	const FCapturedLogLine& Exception = Lines[1].Get();
	TEST_ASSERT_TRUE(TEXT("one structured exception entry"), Exception.Kind == ECapturedLogKind::BlueprintException && Exception.Category == GetBlueprintExceptionCategory()
		&& Exception.Verbosity == ELogVerbosity::Error && Exception.Message == ExceptionDescription);
	TEST_ASSERT_TRUE(TEXT("naming its site, type and call stack"), Exception.Site == ExceptionSite && Exception.ExceptionType == TEXT("AccessViolation")
		&& Exception.CallStack.Contains(TEXT("ExecuteUbergraph_BP_Door")));
	TEST_ASSERT_EQUAL_INT(TEXT("a subscriber without the exception keeps the LogScript lines"), DrainMarked(*ScriptOnly, TEXT("PCS_EXC")).Num(), 2);

	// The next frame starts afresh: the same text is a line again.
	++GFrameCounter;
	LogExceptionPIEError();
	TEST_ASSERT_EQUAL_INT(TEXT("a later frame's line with the same text is kept"), DrainMarked(*Everything, TEXT("PCS_EXC")).Num(), 1);

	// Routed by the world it was thrown in.
	const TSharedRef<FLogSubscription> World1 = Subscribe(1, ELogVerbosity::Log);
	const TSharedRef<FLogSubscription> World2 = Subscribe(2, ELogVerbosity::Log);
	++GFrameCounter;
	ThrowException(1);
	const TArray<FCapturedLogLineRef> InWorld1 = DrainMarked(*World1, TEXT("PCS_EXC"));
	TEST_ASSERT_TRUE(TEXT("its own world's subscriber takes it, with that PIE instance"), InWorld1.Num() == 1 && InWorld1[0]->PIEInstance == 1);
	TEST_ASSERT_EQUAL_INT(TEXT("another world's does not"), DrainMarked(*World2, TEXT("PCS_EXC")).Num(), 0);
	TEST_ASSERT_EQUAL_INT(TEXT("a subscriber of every world does"), DrainMarked(*Everything, TEXT("PCS_EXC")).Num(), 1);

	// A server and a client running the same Blueprint throw the same exception in one frame: each world's echoes go.
	++GFrameCounter;
	const int32 PreviousPlayInEditorID = UE::GetPlayInEditorID();
	for (const int32 World : { 1, 2 })
	{
		UE::SetPlayInEditorID(World);
		LogExceptionWarning();
		ThrowException(World);
		LogExceptionPIEError();
	}
	UE::SetPlayInEditorID(PreviousPlayInEditorID);
	for (const TSharedRef<FLogSubscription>& WorldSubscription : { World1, World2 })
	{
		const TArray<FCapturedLogLineRef> WorldLines = DrainMarked(*WorldSubscription, TEXT("PCS_EXC"));
		TEST_ASSERT_TRUE(TEXT("each world has its own exception and none of its echoes"), WorldLines.Num() == 1 && WorldLines[0]->Kind == ECapturedLogKind::BlueprintException);
	}
	TEST_ASSERT_EQUAL_INT(TEXT("a subscriber of every world has both exceptions, no echoes"), DrainMarked(*Everything, TEXT("PCS_EXC")).Num(), 2);

	// A full queue drops the exception, so it keeps the warning: it still has one of the two.
	const TSharedRef<FLogSubscription> Full = Subscribe(INDEX_NONE, ELogVerbosity::Log);
	for (int32 Index = 0; Index < FLogSubscription::MaxQueuedLines - 1; ++Index)
	{
		Log(TEXT("PCS_FILL"), ELogVerbosity::Log);
	}
	++GFrameCounter;
	LogExceptionWarning();
	ThrowException();
	int64 FullDropped = 0;
	const TArray<FCapturedLogLineRef> FullLines = DrainMarked(*Full, TEXT("PCS_EXC"), &FullDropped);
	TEST_ASSERT_TRUE(TEXT("the warning stays when the exception could not be queued"), FullLines.Num() == 1 && FullLines[0]->Category == FName(TEXT("LogScript")) && FullDropped >= 1);
	TEST_ASSERT_EQUAL_INT(TEXT("a subscriber with room has the exception instead"), DrainMarked(*Everything, TEXT("PCS_EXC")).Num(), 1);
	Everything->Drain(FullDropped);
}

void UPlayCheckSceneTest_RecordsExceptionsAndDrops::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Still"), FVector(100.0, 0.0, 0.0));
	FPlayCheckSceneRecordOptions Options;
	Options.Subject = TEXT("none");
	Options.Name = TEXT("MTF_PlayCheckScene_ExceptionsAndDrops");
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 1);
	LogExceptionWarning();
	ThrowException();
	Log(*(TEXT("PCS_REC long ") + FString::ChrN(FLogCapture::MaxMessageChars, TEXT('x'))), ELogVerbosity::Log);
	TickWorld(Suite, 1);
	// More between two samples than a recording holds: the rest are dropped, and the recording says where.
	for (int32 Index = 0; Index < FLogSubscription::MaxQueuedLines + 5; ++Index)
	{
		Log(TEXT("PCS_REC flood"), ELogVerbosity::Log);
	}
	TickWorld(Suite, 1);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_REQUIRE_TRUE(TEXT("files reported"), Status.Files.IsSet());
	TEST_ASSERT_TRUE(TEXT("the status counts the drop"), Status.LogLinesDropped >= 5);

	const FPlayCheckSceneLogs Live = GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT("/PCS_EXC|PCS_REC long/"), EPlayCheckSceneLogVerbosity::Verbose, 10).GetValue();
	const FPlayCheckSceneLogEntry* const Exception = Live.Lines.FindByPredicate([](const FPlayCheckSceneLogEntry& Line) { return Line.Kind == EPlayCheckSceneLogKind::BlueprintException; });
	TEST_REQUIRE_TRUE(TEXT("the exception is recorded"), Exception != nullptr);
	TEST_ASSERT_TRUE(TEXT("with its site, type and call stack"), Exception->Category == TEXT("BlueprintException") && Exception->Site.Get(TEXT("")) == ExceptionSite
		&& Exception->ExceptionType.Get(TEXT("")) == TEXT("AccessViolation") && Exception->CallStack.IsSet() && Exception->Verbosity == EPlayCheckSceneLogVerbosity::Error);
	TEST_ASSERT_FALSE(TEXT("its LogScript echo is not"), Live.Lines.ContainsByPredicate([](const FPlayCheckSceneLogEntry& Line) { return Line.Category == TEXT("LogScript"); }));
	const FPlayCheckSceneLogEntry* const Cut = Live.Lines.FindByPredicate([](const FPlayCheckSceneLogEntry& Line) { return Line.Message.StartsWith(TEXT("PCS_REC long")); });
	TEST_ASSERT_TRUE(TEXT("a cut message is marked"), Cut != nullptr && Cut->bTruncated && Cut->Message.Len() == FLogCapture::MaxMessageChars);
	TEST_ASSERT_FALSE(TEXT("a plain line has no exception fields"), Cut == nullptr || Cut->Site.IsSet() || Cut->LinesDropped.IsSet());

	const FPlayCheckSceneLogs Tail = GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT("/PCS_REC flood|dropped/"), EPlayCheckSceneLogVerbosity::Verbose, 3).GetValue();
	TEST_ASSERT_TRUE(TEXT("the drop marker comes after the lines that were kept, which are the earliest"), Tail.Lines.Num() == 3
		&& Tail.Lines.Last().Kind == EPlayCheckSceneLogKind::LinesDropped && Tail.Lines[0].Kind == EPlayCheckSceneLogKind::Line);
	const FPlayCheckSceneLogs Drops = GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT("dropped"), EPlayCheckSceneLogVerbosity::Warning, 10).GetValue();
	const FPlayCheckSceneLogEntry* const Drop = Drops.Lines.FindByPredicate([](const FPlayCheckSceneLogEntry& Line) { return Line.Kind == EPlayCheckSceneLogKind::LinesDropped; });
	TEST_ASSERT_TRUE(TEXT("the drop is on the timeline, with how many"), Drop != nullptr && Drop->LinesDropped.Get(0) == Status.LogLinesDropped);

	TValueOrError<FPlayCheckSceneLogs, FString> FromFile = LoadRecordingLogs(Status.Files->BinaryPath, {}, {}, TEXT("/^BlueprintException$/"), TEXT(""), EPlayCheckSceneLogVerbosity::Error, 10);
	TEST_REQUIRE_TRUE(TEXT("the file has the exception"), FromFile.HasValue() && FromFile.GetValue().Lines.Num() == 1);
	TEST_ASSERT_EQUAL_STRING(TEXT("the file's entry is the live entry"), ToJson(FromFile.GetValue().Lines[0]), ToJson(*Exception));
	TArray<FString> JsonLines;
	TEST_REQUIRE_TRUE(TEXT("JSON Lines file reads"), FFileHelper::LoadFileToStringArray(JsonLines, *Status.Files->JsonLinesPath));
	TEST_ASSERT_TRUE(TEXT("the JSON Lines file has the exception"), JsonLines.ContainsByPredicate([](const FString& Line)
		{ return Line.Contains(TEXT("\"kind\":\"BlueprintException\"")) && Line.Contains(TEXT("\"site\":\"BP_Door_C.Open\"")); }));
	TEST_ASSERT_TRUE(TEXT("and the drop"), JsonLines.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("\"kind\":\"LinesDropped\"")); }));
}

void UPlayCheckSceneTest_TallyFoldsAndCountsExceptionsOnce::RunTest_Implementation(UModularTestSuite* Suite)
{
	const auto FindTop = [](const TArray<FLogMessageCount>& Top, const TCHAR* const Prefix)
	{
		return Top.FindByPredicate([Prefix](const FLogMessageCount& Message) { return Message.Message.StartsWith(Prefix); });
	};
	{
		FLogTally Tally;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Log(TEXT("PCS_TALLY Accessed None trying to read property Target"), ELogVerbosity::Error, TEXT("PIE"));
		}
		Log(TEXT("PCS_TALLY a warning"), ELogVerbosity::Warning);
		Log(TEXT("PCS_TALLY a plain line"), ELogVerbosity::Log);
		int32 Errors = 0, Warnings = 0, ScriptErrors = 0;
		TArray<FLogMessageCount> Top;
		Tally.Summarize(Errors, Warnings, ScriptErrors, Top, 1000);
		// Other systems may log while the tally listens, so this test's own lines are looked up.
		TEST_ASSERT_TRUE(TEXT("the totals cover the three errors and the warning"), Errors >= 3 && Warnings >= 1);
		const FLogMessageCount* const Folded = FindTop(Top, TEXT("PCS_TALLY Accessed None"));
		TEST_REQUIRE_TRUE(TEXT("the repeated error folds into one message"), Folded != nullptr);
		TEST_ASSERT_TRUE(TEXT("with its count, verbosity and category"), Folded->Count == 3 && Folded->Verbosity == TEXT("Error") && Folded->Category == TEXT("PIE"));
		TEST_ASSERT_TRUE(TEXT("a Log line is not counted"), FindTop(Top, TEXT("PCS_TALLY a plain line")) == nullptr);
		TEST_ASSERT_TRUE(TEXT("errors rank before warnings"), Top.Num() > 0 && Top[0].Verbosity != TEXT("Warning"));
	}
	{
		FLogTally Tally;
		++GFrameCounter;
		LogExceptionWarning();
		ThrowException();
		LogExceptionPIEError();
		int32 Errors = 0, Warnings = 0, ScriptErrors = 0;
		TArray<FLogMessageCount> Top;
		Tally.Summarize(Errors, Warnings, ScriptErrors, Top, 1000);
		TEST_ASSERT_EQUAL_INT(TEXT("the exception counts once, as a script error"), ScriptErrors, 1);
		const FLogMessageCount* const Exception = FindTop(Top, ExceptionDescription);
		TEST_REQUIRE_TRUE(TEXT("as one message naming its site"), Exception != nullptr);
		TEST_ASSERT_TRUE(TEXT("in the BlueprintException category"), Exception->Count == 1 && Exception->Category == TEXT("BlueprintException") && Exception->Message.EndsWith(TEXT("(BP_Door_C.Open)")));
		TEST_ASSERT_FALSE(TEXT("its LogScript and PIE echoes are not counted"), Top.ContainsByPredicate([](const FLogMessageCount& Message)
			{ return (Message.Category == TEXT("LogScript") || Message.Category == TEXT("PIE")) && Message.Message.Contains(TEXT("PCS_EXC")); }));
		TEST_ASSERT_TRUE(TEXT("with the call stack of its first occurrence"), Exception->CallStack.Contains(TEXT("ExecuteUbergraph_BP_Door")));
	}
	{
		// Fed directly, so nothing else the process logs meanwhile is counted.
		FLogTally Tally;
		const auto Line = [](const FString& Message, const ELogVerbosity::Type Verbosity)
		{
			FCapturedLogLine Captured;
			Captured.Verbosity = Verbosity;
			Captured.Category = TEXT("LogPlayCheck");
			Captured.Message = Message;
			return Captured;
		};
		// More distinct warnings than the tally keeps, each different, as "frame N was not drawn" lines are.
		for (int32 Index = 0; Index < FLogTally::MaxKeys + 10; ++Index)
		{
			Tally.Add(Line(FString::Printf(TEXT("PCS_BUDGET frame %d was not drawn"), Index), ELogVerbosity::Warning));
		}
		Tally.Add(Line(TEXT("PCS_BUDGET first error"), ELogVerbosity::Error));
		Tally.Add(Line(TEXT("PCS_BUDGET second error"), ELogVerbosity::Error));
		int32 Errors = 0, Warnings = 0, ScriptErrors = 0;
		TArray<FLogMessageCount> Top;
		Tally.Summarize(Errors, Warnings, ScriptErrors, Top, 3);
		TEST_ASSERT_TRUE(TEXT("errors after a flood of distinct warnings still reach the top messages"), Top.Num() == 3
			&& Top[0].Message == TEXT("PCS_BUDGET first error") && Top[1].Message == TEXT("PCS_BUDGET second error"));
		TEST_ASSERT_TRUE(TEXT("equal counts keep the order they were logged in"), Top.Num() == 3 && Top[2].Message == TEXT("PCS_BUDGET frame 0 was not drawn"));
		TEST_ASSERT_TRUE(TEXT("the totals count every one"), Warnings >= FLogTally::MaxKeys + 10 && Errors >= 2);
	}
}

void UPlayCheckSceneTest_TimelineKeepsSharedLinesOnce::RunTest_Implementation(UModularTestSuite* Suite)
{
	// Two worlds in one process, as under multiplayer PIE: a line from outside either reaches both recordings.
	UWorld* const Second = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, TEXT("PCS_SecondWorld"));
	TEST_REQUIRE_TRUE(TEXT("a second world"), Second != nullptr && GEngine != nullptr);
	// Recordings describe their world from its engine context.
	FWorldContext& SecondContext = GEngine->CreateNewWorldContext(EWorldType::Game);
	SecondContext.SetCurrentWorld(Second);
	ON_SCOPE_EXIT
	{
		if (UPlayCheckSceneRecorder* const Recorder = Second->GetSubsystem<UPlayCheckSceneRecorder>(); Recorder != nullptr && Recorder->IsRecording())
		{
			(void)Recorder->StopRecording();
		}
		GEngine->DestroyWorldContext(Second);
		Second->DestroyWorld(/*bInformEngineOfWorld=*/false);
	};
	UPlayCheckSceneRecorder* const SecondRecorder = Second->GetSubsystem<UPlayCheckSceneRecorder>();
	TEST_REQUIRE_TRUE(TEXT("with a recorder"), SecondRecorder != nullptr);
	Spawn(Suite, TEXT("Still"), FVector(100.0, 0.0, 0.0));
	FPlayCheckSceneRecordOptions Options;
	Options.Subject = TEXT("none");
	Options.bWriteJsonLines = false;
	Options.Name = TEXT("MTF_PlayCheckScene_SharedA");
	FPlayCheckSceneRecordOptions SecondOptions = Options;
	SecondOptions.Name = TEXT("MTF_PlayCheckScene_SharedB");
	++GFrameCounter;
	// The second world's recording starts first, so it has a line the first one misses: in this frame, once in the
	// first recording and twice in the second.
	TEST_REQUIRE_TRUE(TEXT("second recording started"), SecondRecorder->StartRecording(SecondOptions).HasValue());
	Log(TEXT("PCS_SHARED skewed"), ELogVerbosity::Display);
	TEST_REQUIRE_TRUE(TEXT("first recording started"), Start(Suite, Options));
	Log(TEXT("PCS_SHARED skewed"), ELogVerbosity::Display);
	Log(TEXT("PCS_SHARED one line"), ELogVerbosity::Display);
	Log(TEXT("PCS_SHARED twice in a frame"), ELogVerbosity::Display);
	Log(TEXT("PCS_SHARED twice in a frame"), ELogVerbosity::Display);
	Suite->GetTestWorld()->Tick(LEVELTICK_All, 1.0f / 30.0f);
	Second->Tick(LEVELTICK_All, 1.0f / 30.0f);
	const FPlayCheckSceneRecordingStatus A = Stop(Suite);
	const TValueOrError<FPlayCheckSceneRecordingStatus, FString> B = SecondRecorder->StopRecording();
	TEST_REQUIRE_TRUE(TEXT("both files"), A.Files.IsSet() && B.HasValue() && B.GetValue().Files.IsSet());

	TValueOrError<FPlayCheckSceneTimeline, FString> Timeline = MergeRecordingLogs({ A.Files->BinaryPath, B.GetValue().Files->BinaryPath }, {}, {}, TEXT(""), TEXT("PCS_SHARED"),
		EPlayCheckSceneLogVerbosity::Log, 100);
	TEST_REQUIRE_TRUE(TEXT("merged"), Timeline.HasValue());
	const FPlayCheckSceneTimeline& Merged = Timeline.GetValue();
	// one line once, the line logged twice twice, and the skewed line as often as the recording with most copies has it.
	TEST_ASSERT_EQUAL_INT(TEXT("each shared line as often as any one recording has it"), Merged.Lines.Num(), 5);
	TEST_ASSERT_EQUAL_INT(TEXT("the other copies are counted"), Merged.Stats.DuplicatesMerged, 4);
	const int32 Skewed = Merged.Lines.FilterByPredicate([](const FPlayCheckSceneLogEntry& Line) { return Line.Message.Contains(TEXT("skewed")); }).Num();
	TEST_ASSERT_EQUAL_INT(TEXT("a line one recording has twice is not lost because another has it once"), Skewed, 2);
	TEST_ASSERT_EQUAL_INT(TEXT("both recordings name this process"), Merged.Sources[0].Recording.ProcessId, static_cast<int32>(FPlatformProcess::GetCurrentProcessId()));
	TEST_ASSERT_TRUE(TEXT("by its instance GUID, which no other process shares"), Merged.Sources[0].Recording.ProcessInstance == FApp::GetInstanceId().ToString(EGuidFormats::DigitsWithHyphens)
		&& Merged.Sources[1].Recording.ProcessInstance == Merged.Sources[0].Recording.ProcessInstance);

	TValueOrError<FPlayCheckSceneTimeline, FString> One = MergeRecordingLogs({ A.Files->BinaryPath, B.GetValue().Files->BinaryPath }, {}, {}, TEXT(""), TEXT("PCS_SHARED"),
		EPlayCheckSceneLogVerbosity::Log, 1);
	TEST_ASSERT_TRUE(TEXT("MaxLines 1 keeps the latest line and still counts every match"), One.HasValue() && One.GetValue().Lines.Num() == 1
		&& One.GetValue().Stats.LinesMatched == 5 && One.GetValue().Stats.bTruncated && One.GetValue().Lines[0].Message == Merged.Lines.Last().Message);
}

void UPlayCheckSceneTest_CapturesARealScriptException::RunTest_Implementation(UModularTestSuite* Suite)
{
	AActor* const Thrower = Spawn(Suite, TEXT("Thrower"), FVector::ZeroVector);
	UFunction* const Function = AActor::StaticClass()->FindFunctionByName(TEXT("K2_DestroyActor"));
	TEST_REQUIRE_TRUE(TEXT("an actor and a function to throw from"), Thrower != nullptr && Function != nullptr);
	// The engine's LogScript warning would reach the test framework too; the delegate fires regardless.
	const ELogVerbosity::Type PreviousScriptVerbosity = LogScript.GetVerbosity();
	LogScript.SetVerbosity(ELogVerbosity::Error);
	ON_SCOPE_EXIT { LogScript.SetVerbosity(PreviousScriptVerbosity); };
	const auto Throw = [Thrower, Function](const TCHAR* const Description)
	{
		FFrame Stack(Thrower, Function, nullptr);
		FBlueprintCoreDelegates::ThrowScriptException(Thrower, Stack, FBlueprintExceptionInfo(EBlueprintExceptionType::NonFatalError, FText::FromString(Description)));
	};

	// Thrown before subscribing: a subscriber only gets what happens while it listens.
	Throw(TEXT("PCS_REAL before subscribing"));
	const TSharedRef<FLogSubscription> Subscription = Subscribe(INDEX_NONE, ELogVerbosity::Log);
	Throw(TEXT("PCS_REAL while subscribed"));
	const TArray<FCapturedLogLineRef> Lines = DrainMarked(*Subscription, TEXT("PCS_REAL"));
	TEST_REQUIRE_EQUAL_INT(TEXT("only the exception thrown while subscribed"), Lines.Num(), 1);
	const FCapturedLogLine& Exception = Lines[0].Get();
	TEST_ASSERT_TRUE(TEXT("an exception entry with the description"), Exception.Kind == ECapturedLogKind::BlueprintException && Exception.Message == TEXT("PCS_REAL while subscribed"));
	TEST_ASSERT_EQUAL_STRING(TEXT("its site is the class that owns the function, not the instance's class"), Exception.Site, TEXT("Actor.K2_DestroyActor"));
	TEST_ASSERT_EQUAL_STRING(TEXT("its type"), Exception.ExceptionType, TEXT("NonFatalError"));
	TEST_ASSERT_TRUE(TEXT("a call stack naming the function"), Exception.CallStack.Contains(TEXT("K2_DestroyActor")));
	TEST_ASSERT_EQUAL_INT(TEXT("thrown outside PIE, so no world to route by"), Exception.PIEInstance, INDEX_NONE);

	// Routed by the object's own world when it has one, whatever world is ticking.
	UPackage* const Package = Suite->GetTestWorld()->GetOutermost();
	const int32 PreviousPackageInstance = Package->GetPIEInstanceID();
	const int32 PreviousPlayInEditorID = UE::GetPlayInEditorID();
	ON_SCOPE_EXIT
	{
		Package->SetPIEInstanceID(PreviousPackageInstance);
		UE::SetPlayInEditorID(PreviousPlayInEditorID);
	};
	Package->SetPIEInstanceID(1);
	UE::SetPlayInEditorID(2);
	Throw(TEXT("PCS_REAL from an actor in world 1"));
	// An object with no world (as a widget, the GameInstance's subsystems or a function library's outer may be) takes the
	// world that is ticking, not every world.
	{
		FFrame Stack(GetMutableDefault<AActor>(), Function, nullptr);
		FBlueprintCoreDelegates::ThrowScriptException(GetMutableDefault<AActor>(), Stack, FBlueprintExceptionInfo(EBlueprintExceptionType::NonFatalError, FText::FromString(TEXT("PCS_REAL from an object with no world"))));
	}
	const TArray<FCapturedLogLineRef> Routed = DrainMarked(*Subscription, TEXT("PCS_REAL"));
	TEST_REQUIRE_EQUAL_INT(TEXT("both exceptions"), Routed.Num(), 2);
	TEST_ASSERT_EQUAL_INT(TEXT("the actor's own world"), Routed[0]->PIEInstance, 1);
	TEST_ASSERT_EQUAL_INT(TEXT("no world of its own: the ticking world"), Routed[1]->PIEInstance, 2);
}

void UPlayCheckSceneTest_RecordsObjectNamesForLogJoins::RunTest_Implementation(UModularTestSuite* Suite)
{
	AActor* const Grenade = SpawnMover(Suite, TEXT("BP_Grenade_C_7"), FVector(0.0, 0.0, 100.0), FVector(100.0, 0.0, 0.0));
	TEST_REQUIRE_TRUE(TEXT("spawned"), Grenade != nullptr);
#if WITH_EDITOR
	// In the editor an actor's label is what recordings show, and it is not what Print String names it by.
	Grenade->SetActorLabel(TEXT("BP_Grenade7"));
#endif
	const FString Label = Grenade->GetActorNameOrLabel();
	FPlayCheckSceneRecordOptions Options;
	Options.Subject = TEXT("none");
	Options.Name = TEXT("MTF_PlayCheckScene_ObjectNames");
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 1);
	// How a Blueprint's Print String reads in the log: prefixed with the object name.
	Log(TEXT("[BP_Grenade_C_7] PCS_JOIN exploded"), ELogVerbosity::Log, TEXT("LogBlueprintUserMessages"));
	TickWorld(Suite, 2);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_REQUIRE_TRUE(TEXT("files reported"), Status.Files.IsSet());

	const FPlayCheckSceneFrames ByObjectName = Frames(Suite, {}, {}, 1, TEXT("BP_Grenade_C_7"));
	const FPlayCheckSceneRecordedActor* const Recorded = ByObjectName.Actors.FindByPredicate([](const FPlayCheckSceneRecordedActor& Actor) { return Actor.ObjectName == TEXT("BP_Grenade_C_7"); });
	TEST_REQUIRE_TRUE(TEXT("the actor table has the object name, next to the label"), Recorded != nullptr && Recorded->Name == Label);
	TEST_ASSERT_TRUE(TEXT("a NamePattern matches the object name, so frames follow the actor a log line names"),
		ByObjectName.Frames.Num() > 0 && FrameActor(ByObjectName.Frames.Last(), Label) != nullptr);
	const FPlayCheckSceneLogs Logs = GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT("PCS_JOIN"), EPlayCheckSceneLogVerbosity::Log, 10).GetValue();
	TEST_REQUIRE_EQUAL_INT(TEXT("the line is recorded"), Logs.Lines.Num(), 1);
	const FPlayCheckSceneFrames AtLine = Frames(Suite, Logs.Lines[0].Frame, Logs.Lines[0].Frame, 1, TEXT("BP_Grenade_C_7"), 1);
	TEST_ASSERT_TRUE(TEXT("and the line's frame has that actor"), AtLine.Frames.Num() == 1 && FrameActor(AtLine.Frames[0], Label) != nullptr);

	TArray<FString> JsonLines;
	TEST_REQUIRE_TRUE(TEXT("JSON Lines file reads"), FFileHelper::LoadFileToStringArray(JsonLines, *Status.Files->JsonLinesPath));
	TEST_ASSERT_TRUE(TEXT("its actorAdded event carries the object name"), JsonLines.ContainsByPredicate([](const FString& Line)
		{ return Line.Contains(TEXT("\"event\":\"actorAdded\"")) && Line.Contains(TEXT("\"objectName\":\"BP_Grenade_C_7\"")); }));
	TValueOrError<FPlayCheckSceneFrames, FString> FromFile = LoadRecordingFrames(Status.Files->BinaryPath, {}, {}, 1, TEXT("BP_Grenade_C_7"), 10);
	TEST_ASSERT_TRUE(TEXT("so does the binary file"), FromFile.HasValue() && FromFile.GetValue().Actors.ContainsByPredicate([](const FPlayCheckSceneRecordedActor& Actor) { return Actor.ObjectName == TEXT("BP_Grenade_C_7"); }));
	TEST_ASSERT_EQUAL_INT(TEXT("a name nothing has matches nothing"), Frames(Suite, {}, {}, 1, TEXT("BP_Grenade_C_8")).Actors.Num(), 0);
}

void UPlayCheckSceneTest_StopsLogLinesAtTheMemoryCap::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Still"), FVector(100.0, 0.0, 0.0));
	FPlayCheckSceneRecordOptions Options = InMemory(TEXT("none"));
	Options.MaxMemoryMB = 1;
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 1);
	// About 8 MB of long lines between two samples, against a 1 MB cap.
	const FString Long = TEXT("PCS_CAP ") + FString::ChrN(FLogCapture::MaxMessageChars - 8, TEXT('x'));
	for (int32 Index = 0; Index < 1000; ++Index)
	{
		Log(*Long, ELogVerbosity::Log);
	}
	TickWorld(Suite, 1);
	const FPlayCheckSceneRecordingStatus Status = GetRecorder(Suite)->GetStatus();
	TEST_ASSERT_FALSE(TEXT("the recording stopped"), Status.bRecording);
	TEST_ASSERT_TRUE(TEXT("because of the cap"), Status.StoppedBecause.Contains(TEXT("MaxMemoryMB")));
	TEST_ASSERT_TRUE(TEXT("near the cap, not far past it"), Status.Bytes < 2 * 1024 * 1024);
	TEST_ASSERT_TRUE(TEXT("the lines past it are counted as dropped"), Status.LogLinesDropped > 0 && Status.LogLines < 1000);
	const FPlayCheckSceneLogs Drops = GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT("MaxMemoryMB"), EPlayCheckSceneLogVerbosity::Warning, 10).GetValue();
	TEST_ASSERT_TRUE(TEXT("and the recording says so where it happened"), Drops.Lines.Num() == 1 && Drops.Lines[0].Kind == EPlayCheckSceneLogKind::LinesDropped
		&& Drops.Lines[0].LinesDropped.Get(0) == Status.LogLinesDropped);
}
