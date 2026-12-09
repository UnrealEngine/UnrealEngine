// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "SlateWidgetActivityRecorder.h"
#if WITH_SLATE_DEBUGGING
#include "Algo/StableSort.h"
#include "CoreGlobals.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CoreDelegates.h"
#include "Misc/StringBuilder.h"
#include "Types/ReflectionMetadata.h"
#include "Widgets/SWidget.h"

namespace UE::SlateDebugger::Private
{
	// SlateCore has no LexToString for EWidgetUpdateFlags.
	static FString WidgetUpdateFlagsToString(EWidgetUpdateFlags Flags)
	{
		static const TPair<EWidgetUpdateFlags, const TCHAR*> FlagNames[] =
		{
			{ EWidgetUpdateFlags::NeedsTick, TEXT("NeedsTick") },
			{ EWidgetUpdateFlags::NeedsActiveTimerUpdate, TEXT("NeedsActiveTimerUpdate") },
			{ EWidgetUpdateFlags::NeedsRepaint, TEXT("NeedsRepaint") },
			{ EWidgetUpdateFlags::NeedsRenderTransform, TEXT("NeedsRenderTransform") },
			{ EWidgetUpdateFlags::NeedsVolatilePaint, TEXT("NeedsVolatilePaint") },
			{ EWidgetUpdateFlags::NeedsVolatilePrepass, TEXT("NeedsVolatilePrepass") },
		};

		TStringBuilder<128> Result;
		for (const TPair<EWidgetUpdateFlags, const TCHAR*>& FlagName : FlagNames)
		{
			if (EnumHasAnyFlags(Flags, FlagName.Key))
			{
				if (Result.Len() > 0)
				{
					Result.AppendChar(TEXT('|'));
				}
				Result.Append(FlagName.Value);
			}
		}
		return Result.ToString();
	}
}

FSlateWidgetActivityRecorder::~FSlateWidgetActivityRecorder()
{
	Stop();
}

void FSlateWidgetActivityRecorder::Start(const FSlateWidgetActivityOptions& InOptions)
{
	check(IsInGameThread());
	Stop();
	Options = InOptions;
	ResetCounts();

	if (Options.bCaptureInvalidations)
	{
		FSlateDebugging::WidgetInvalidateEvent.AddRaw(this, &FSlateWidgetActivityRecorder::HandleWidgetInvalidate);
	}
	if (Options.bCapturePaints)
	{
		FSlateDebugging::BeginWidgetPaint.AddRaw(this, &FSlateWidgetActivityRecorder::HandleBeginWidgetPaint);
	}
	if (Options.bCapturePrepasses)
	{
		FSlateDebugging::BeginWidgetPrepass.AddRaw(this, &FSlateWidgetActivityRecorder::HandleBeginWidgetPrepass);
	}
	if (Options.bCaptureUpdates)
	{
		FSlateDebugging::WidgetUpdatedEvent.AddRaw(this, &FSlateWidgetActivityRecorder::HandleWidgetUpdated);
	}
	FCoreDelegates::OnEndFrame.AddRaw(this, &FSlateWidgetActivityRecorder::HandleEndFrame);
	bRecording = true;
}

void FSlateWidgetActivityRecorder::Stop()
{
	check(IsInGameThread());
	if (bRecording)
	{
		FSlateDebugging::WidgetInvalidateEvent.RemoveAll(this);
		FSlateDebugging::BeginWidgetPaint.RemoveAll(this);
		FSlateDebugging::BeginWidgetPrepass.RemoveAll(this);
		FSlateDebugging::WidgetUpdatedEvent.RemoveAll(this);
		FCoreDelegates::OnEndFrame.RemoveAll(this);
		StopTimeSeconds = FPlatformTime::Seconds();
		bRecording = false;
	}
}

void FSlateWidgetActivityRecorder::Clear()
{
	check(IsInGameThread());
	ResetCounts();
}

void FSlateWidgetActivityRecorder::ResetCounts()
{
	Entries.Empty();
	EntryIndexByWidget.Empty();
	FramesRecorded = 0;
	NumEventsDropped = 0;
	StartFrame = GFrameCounter;
	LastEndedFrame = StartFrame;
	StartTimeSeconds = FPlatformTime::Seconds();
	StopTimeSeconds = StartTimeSeconds;
}

FSlateWidgetActivityStatus FSlateWidgetActivityRecorder::GetStatus() const
{
	check(IsInGameThread());
	FSlateWidgetActivityStatus Status;
	Status.bRecording = bRecording;
	Status.FramesRecorded = FramesRecorded;
	Status.DurationSeconds = (bRecording ? FPlatformTime::Seconds() : StopTimeSeconds) - StartTimeSeconds;
	Status.NumWidgets = Entries.Num();
	Status.NumEventsDropped = NumEventsDropped;
	Status.Options = Options;
	return Status;
}

int32 FSlateWidgetActivityRecorder::GetWholeFramesActive(const FEntry& Entry) const
{
	// The frame of the latest event is still running, or ended after the stop, so FramesRecorded leaves it out too.
	const bool bLastFrameUnfinished = Entry.LastFrame != StartFrame && Entry.LastFrame > LastEndedFrame;
	return Entry.FramesActive - (bLastFrameUnfinished ? 1 : 0);
}

FSlateWidgetActivityResult FSlateWidgetActivityRecorder::Query(const FString& WidgetNameFilter, ESlateWidgetActivitySort SortBy, int32 MinFramesActive, int32 MaxCount, bool bIncludePath) const
{
	check(IsInGameThread());
	struct FMatch
	{
		const FEntry* Entry = nullptr;
		int32 FramesActive = 0;
		int32 SortCount = 0;
	};

	// UMG names a widget after building it, so a live widget can have a newer name than its first event saw.
	const auto CurrentWidgetRef = [](const FEntry& Entry, const TSharedPtr<const SWidget>& LiveWidget)
	{
		return LiveWidget ? NavLogTypes::MakeWidgetRef(LiveWidget.Get()) : Entry.WidgetRef;
	};

	TArray<FMatch> Matches;
	for (const FEntry& Entry : Entries)
	{
		const int32 FramesActive = GetWholeFramesActive(Entry);
		if (FramesActive < MinFramesActive)
		{
			continue;
		}
		if (!WidgetNameFilter.IsEmpty())
		{
			const FNavLogWidgetRef WidgetRef = CurrentWidgetRef(Entry, Entry.Widget.Pin());
			if (!WidgetRef.ClassName.Contains(WidgetNameFilter) && !WidgetRef.DebugName.Contains(WidgetNameFilter))
			{
				continue;
			}
		}

		int32 SortCount = FramesActive;
		switch (SortBy)
		{
		case ESlateWidgetActivitySort::Invalidations: SortCount = Entry.InvalidationCount; break;
		case ESlateWidgetActivitySort::Paints:        SortCount = Entry.PaintCount; break;
		case ESlateWidgetActivitySort::Prepasses:     SortCount = Entry.PrepassCount; break;
		case ESlateWidgetActivitySort::Updates:       SortCount = Entry.UpdateCount; break;
		default: break;
		}
		Matches.Add({ &Entry, FramesActive, SortCount });
	}

	// Stable, so ties keep the order the widgets were first seen in.
	Algo::StableSort(Matches, [](const FMatch& A, const FMatch& B)
	{
		return A.SortCount != B.SortCount ? A.SortCount > B.SortCount : A.FramesActive > B.FramesActive;
	});

	FSlateWidgetActivityResult Result;
	Result.NumMatching = Matches.Num();
	Result.FramesRecorded = FramesRecorded;
	Result.NumEventsDropped = NumEventsDropped;
	const int32 NumReturned = FMath::Min(MaxCount, Matches.Num());
	Result.Widgets.Reserve(NumReturned);
	for (int32 Index = 0; Index < NumReturned; ++Index)
	{
		const FEntry& Entry = *Matches[Index].Entry;
		const TSharedPtr<const SWidget> LiveWidget = Entry.Widget.Pin();

		FSlateWidgetActivity& Activity = Result.Widgets.AddDefaulted_GetRef();
		Activity.Widget = CurrentWidgetRef(Entry, LiveWidget);
		if (bIncludePath && LiveWidget)
		{
			Activity.WidgetPath = FReflectionMetaData::GetWidgetPath(LiveWidget.Get(), /*bShort*/ true, /*bNativePathOnly*/ false);
		}
		Activity.bProjectContent = Entry.bProjectContent;
		Activity.bDestroyed = !LiveWidget;
		Activity.FramesActive = Matches[Index].FramesActive;
		Activity.FirstFrame = Entry.FirstFrame;
		Activity.LastFrame = Entry.LastFrame;
		Activity.InvalidationCount = Entry.InvalidationCount;
		if (Entry.InvalidationReasons != EInvalidateWidgetReason::None)
		{
			Activity.InvalidationReasons = LexToString(Entry.InvalidationReasons);
		}
		if (Entry.InvalidationRootReasons != ESlateDebuggingInvalidateRootReason::None)
		{
			Activity.InvalidationRootReasons = LexToString(Entry.InvalidationRootReasons);
		}
		Activity.LastInvalidator = Entry.LastInvalidator;
		Activity.PaintCount = Entry.PaintCount;
		Activity.PrepassCount = Entry.PrepassCount;
		Activity.UpdateCount = Entry.UpdateCount;
		Activity.UpdateFlags = UE::SlateDebugger::Private::WidgetUpdateFlagsToString(Entry.UpdateFlags);
	}
	return Result;
}

FSlateWidgetActivityRecorder::FEntry* FSlateWidgetActivityRecorder::FindOrAddEntry(const SWidget& Widget)
{
	// AsWeak asserts while the widget is constructed or destroyed, when no shared reference holds it.
	const bool bHasSharedInstance = Widget.DoesSharedInstanceExist();
	const uint64 Frame = GFrameCounter;

	if (const int32* ExistingIndex = EntryIndexByWidget.Find(&Widget))
	{
		FEntry& Entry = Entries[*ExistingIndex];
		// A live widget at the address of an expired entry is a new widget.
		if (!bHasSharedInstance || Entry.Widget.IsValid())
		{
			if (Entry.LastFrame != Frame)
			{
				Entry.LastFrame = Frame;
				++Entry.FramesActive;
			}
			Entry.bProjectContent = Widget.IsProjectContent();
			return &Entry;
		}
	}

	// A widget being destroyed gets no new entry: it could never be reported as destroyed.
	if (!bHasSharedInstance)
	{
		return nullptr;
	}
	if (Entries.Num() >= Options.MaxWidgets)
	{
		++NumEventsDropped;
		return nullptr;
	}

	const int32 NewIndex = Entries.AddDefaulted();
	EntryIndexByWidget.Add(&Widget, NewIndex);
	FEntry& Entry = Entries[NewIndex];
	Entry.Widget = Widget.AsWeak();
	Entry.WidgetRef = NavLogTypes::MakeWidgetRef(&Widget);
	Entry.FirstFrame = Frame;
	Entry.LastFrame = Frame;
	// The start frame is partial, not a whole frame.
	Entry.FramesActive = Frame != StartFrame ? 1 : 0;
	Entry.bProjectContent = Widget.IsProjectContent();
	return &Entry;
}

void FSlateWidgetActivityRecorder::HandleWidgetInvalidate(const FSlateDebuggingInvalidateArgs& Args)
{
	if (!IsInGameThread() || !Args.WidgetInvalidated || (Options.bProjectContentOnly && !Args.WidgetInvalidated->IsProjectContent()))
	{
		return;
	}
	if (FEntry* Entry = FindOrAddEntry(*Args.WidgetInvalidated))
	{
		++Entry->InvalidationCount;
		Entry->InvalidationReasons |= Args.InvalidateWidgetReason;
		Entry->InvalidationRootReasons |= Args.InvalidateInvalidationRootReason;

		const SWidget* Investigator = Args.WidgetInvalidateInvestigator;
		if (!Investigator)
		{
			Entry->LastInvalidator = FNavLogWidgetRef();
			Entry->LastInvalidatorWidget.Reset();
			Entry->LastInvalidatorAddress = nullptr;
		}
		else if (Investigator != Entry->LastInvalidatorAddress || !Entry->LastInvalidatorWidget.IsValid())
		{
			// Naming a widget builds strings, so a repeated invalidator keeps the name it already has.
			Entry->LastInvalidator = NavLogTypes::MakeWidgetRef(Investigator);
			Entry->LastInvalidatorWidget = Investigator->DoesSharedInstanceExist() ? Investigator->AsWeak() : TWeakPtr<const SWidget>();
			Entry->LastInvalidatorAddress = Investigator;
		}
	}
}

void FSlateWidgetActivityRecorder::HandleBeginWidgetPaint(const SWidget* Widget, const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& CullingRect, const FSlateWindowElementList& DrawElements, int32 LayerId)
{
	if (!IsInGameThread() || !Widget || (Options.bProjectContentOnly && !Widget->IsProjectContent()))
	{
		return;
	}
	if (FEntry* Entry = FindOrAddEntry(*Widget))
	{
		++Entry->PaintCount;
	}
}

void FSlateWidgetActivityRecorder::HandleBeginWidgetPrepass(const SWidget* Widget)
{
	if (!IsInGameThread() || !Widget || (Options.bProjectContentOnly && !Widget->IsProjectContent()))
	{
		return;
	}
	if (FEntry* Entry = FindOrAddEntry(*Widget))
	{
		++Entry->PrepassCount;
	}
}

void FSlateWidgetActivityRecorder::HandleWidgetUpdated(const FSlateDebuggingWidgetUpdatedEventArgs& Args)
{
	// Every paint reports the widget's flags, usually none; only flagged updates are work.
	if (!IsInGameThread() || !Args.Widget || Args.UpdateFlags == EWidgetUpdateFlags::None
		|| (Options.bProjectContentOnly && !Args.Widget->IsProjectContent()))
	{
		return;
	}
	if (FEntry* Entry = FindOrAddEntry(*Args.Widget))
	{
		++Entry->UpdateCount;
		Entry->UpdateFlags |= Args.UpdateFlags;
	}
}

void FSlateWidgetActivityRecorder::HandleEndFrame()
{
	if (GFrameCounter == StartFrame)
	{
		return;
	}
	++FramesRecorded;
	LastEndedFrame = GFrameCounter;
	if (Options.MaxFrames > 0 && FramesRecorded >= Options.MaxFrames)
	{
		Stop();
	}
}
#endif // WITH_SLATE_DEBUGGING
