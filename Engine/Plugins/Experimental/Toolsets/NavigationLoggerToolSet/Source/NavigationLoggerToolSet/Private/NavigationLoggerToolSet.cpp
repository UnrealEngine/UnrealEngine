// Copyright Epic Games, Inc. All Rights Reserved.
#include "NavigationLoggerToolSet.h"
#include "NavLogQuery.h"
#include "NavLogSymbolication.h"
#include "NavLogCompactPath.h"
#include "Debugging/SlateDebugging.h"

#if WITH_SLATE_DEBUGGING
#include "SlateNavigationRecorder.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#endif

void UNavigationLoggerToolSet::StartFocusRecording(bool bCaptureCallstack, bool bCaptureCommonUIIntent, int32 BufferSize)
{
#if WITH_SLATE_DEBUGGING
	FNavLogRecorderConfig Cfg;
	Cfg.bCaptureCallstack = bCaptureCallstack;
	Cfg.bCaptureCommonUIIntent = bCaptureCommonUIIntent;
	Cfg.BufferSize = BufferSize;
	FSlateNavigationRecorder::Get().Start(Cfg);
	UE_LOGF(LogSlateNav, Log, "Focus recording started (buffer=%d)", BufferSize);
#else
	UE_LOGF(LogSlateNav, Warning, "SlateNav unavailable: WITH_SLATE_DEBUGGING is off in this build.");
#endif
}

void UNavigationLoggerToolSet::StopFocusRecording()
{
#if WITH_SLATE_DEBUGGING
	FSlateNavigationRecorder::Get().Stop();
#endif
}

void UNavigationLoggerToolSet::ClearFocusLog()
{
#if WITH_SLATE_DEBUGGING
	FSlateNavigationRecorder::Get().Clear();
#endif
}

FNavLogStatus UNavigationLoggerToolSet::GetFocusLogStatus()
{
#if WITH_SLATE_DEBUGGING
	return FSlateNavigationRecorder::Get().GetStatus();
#else
	return FNavLogStatus{};
#endif
}

TArray<FNavLogRecord> UNavigationLoggerToolSet::GetFocusEvents(const FString& WidgetNameFilter, const FString& EventTypeFilter, const FString& FocusCauseFilter, int32 UserIndex, int32 MaxCount, bool bIncludePath)
{
#if WITH_SLATE_DEBUGGING
	TArray<FNavLogRecord> All;
	FSlateNavigationRecorder::Get().GetRecordsNewestFirst(All);
	TArray<FNavLogRecord> Filtered = NavLogQuery::FilterEvents(All, WidgetNameFilter, EventTypeFilter, FocusCauseFilter, UserIndex, MaxCount);
	for (FNavLogRecord& R : Filtered)
	{
		if (bIncludePath)
		{
			// Lean surface: compact the path to named/Blueprint nodes. No callstack here (that's
			// a GetFocusEventDetail/ReconstructFocusPath deep-dive).
			TArray<FNavLogWidgetRef> Compact;
			NavLogCompactPath::BuildCompactPath(R.NewWidgetPath, Compact);
			R.NewWidgetPath = MoveTemp(Compact);
		}
		else
		{
			// Path omitted for cheap bulk browsing; leaf refs + cause + intent remain.
			R.NewWidgetPath.Reset();
		}
	}
	return Filtered;
#else
	return {};
#endif
}

FFocusPathResult UNavigationLoggerToolSet::ReconstructFocusPath(const FString& WidgetName, int32 OccurrenceFromEnd)
{
#if WITH_SLATE_DEBUGGING
	TArray<FNavLogRecord> All;
	FSlateNavigationRecorder::Get().GetRecordsNewestFirst(All);
	FFocusPathResult R = NavLogQuery::ReconstructPath(All, WidgetName, OccurrenceFromEnd);
	if (R.bFound)
	{
		// At this point R.FocusRecord.Callstack is still empty; the raw return addresses live in the
		// non-reflected FocusRecord.CallstackAddrs. Symbolicate to populate FocusRecord.Callstack
		// (function names), then copy those names up to the top-level Callstack the caller reads.
		NavLogSymbolication::SymbolicateInPlace(R.FocusRecord);
		R.Callstack = R.FocusRecord.Callstack;
	}
	else
	{
		R.Summary = FString::Printf(TEXT("No FocusReceived recorded for widget matching '%s'."), *WidgetName);
	}
	return R;
#else
	return FFocusPathResult{};
#endif
}

FNavLogRecord UNavigationLoggerToolSet::GetCurrentFocus(int32 UserIndex)
{
	FNavLogRecord R;
	R.EventType = ENavLogEventType::FocusReceived;
#if WITH_SLATE_DEBUGGING
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication& App = FSlateApplication::Get();
		const int32 User = (UserIndex < 0) ? App.GetUserIndexForKeyboard() : UserIndex;
		R.UserIndex = User;
		if (TSharedPtr<SWidget> Focused = App.GetUserFocusedWidget(User))
		{
			R.NewWidget = NavLogTypes::MakeWidgetRef(Focused.Get());
			FWidgetPath Path;
			if (App.FindPathToWidget(Focused.ToSharedRef(), Path))
			{
				TArray<FNavLogWidgetRef> FullPath;
				NavLogTypes::BuildPathFromWidgetPath(Path, FullPath);
				NavLogCompactPath::BuildCompactPath(FullPath, R.NewWidgetPath);
			}
		}
	}
#endif
	return R;
}

TArray<FNavLogTimelineEntry> UNavigationLoggerToolSet::GetFocusTimeline(int32 MaxCount, const FString& EventTypeFilter, const FString& FocusCauseFilter, int32 UserIndex)
{
#if WITH_SLATE_DEBUGGING
	TArray<FNavLogRecord> All;
	FSlateNavigationRecorder::Get().GetRecordsNewestFirst(All);
	return NavLogQuery::BuildTimeline(All, EventTypeFilter, FocusCauseFilter, UserIndex, MaxCount);
#else
	return {};
#endif
}

FFocusPathResult UNavigationLoggerToolSet::GetFocusEventDetail(int64 Seq)
{
#if WITH_SLATE_DEBUGGING
	TArray<FNavLogRecord> All;
	FSlateNavigationRecorder::Get().GetRecordsNewestFirst(All);
	FFocusPathResult R = NavLogQuery::ReconstructBySeq(All, Seq);
	if (R.bFound)
	{
		// Deep-dive: symbolicate the focus record's callstack and surface it at the top level
		// (identical treatment to ReconstructFocusPath).
		NavLogSymbolication::SymbolicateInPlace(R.FocusRecord);
		R.Callstack = R.FocusRecord.Callstack;
	}
	else
	{
		R.Summary = FString::Printf(TEXT("No recorded event with seq %lld (evicted or never recorded)."), Seq);
	}
	return R;
#else
	return FFocusPathResult{};
#endif
}

bool UNavigationLoggerToolSet::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}
