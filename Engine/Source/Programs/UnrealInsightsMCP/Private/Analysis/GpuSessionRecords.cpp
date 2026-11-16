// Copyright Epic Games, Inc. All Rights Reserved.

#include "GpuSessionRecords.h"

#include "Algo/BinarySearch.h"
#include "Algo/IsSorted.h"
#include "Algo/Sort.h"
#include "Containers/Set.h"
#include "Misc/AssertionMacros.h"

// The queues with a count above 0, with the count: "GPU0-Graphics0: 12, GPU0-Compute0: 3".
template <typename CountType>
static FString FormatGpuQueueCounts(const FGpuData& GpuData, CountType FGpuDataErrors::* Count)
{
	TArray<FString> Parts;
	for (const FGpuQueueInfo& Queue : GpuData.Queues)
	{
		if (Queue.Errors.*Count > 0)
		{
			Parts.Add(FString::Printf(TEXT("%s: %llu"), *Queue.GetDisplayName(), uint64(Queue.Errors.*Count)));
		}
	}
	return FString::Join(Parts, TEXT(", "));
}

FString FGpuQueueInfo::GetDisplayName() const
{
	return FString::Printf(TEXT("GPU%u-%s%u"), uint32(Gpu), *Name, uint32(Index));
}

TArray<FString> FGpuData::MakeLoadWarnings() const
{
	TArray<FString> Warnings;
	// First: a gap is the likely cause of the warnings that follow.
	if (FrameRanges.Num() > 1)
	{
		Warnings.Add(FString::Printf(TEXT("GPU: the GPU data is in %d regions with gaps between them (the gpu trace channel was probably turned off during the capture); the incomplete frame next to each gap is left out; trace_gpu_overview lists the regions. Use time windows inside one region: a window across a gap counts the gap as idle time."),
			FrameRanges.Num()));
	}
	if (Errors.NumFrameDecodeFailures > 0)
	{
		Warnings.Add(FString::Printf(TEXT("GPU: %u work intervals were dropped: no frame number (%s)."),
			Errors.NumFrameDecodeFailures, *FormatGpuQueueCounts(*this, &FGpuDataErrors::NumFrameDecodeFailures)));
	}
	if (Errors.NumEndsWithNoOpenScope > 0)
	{
		Warnings.Add(FString::Printf(TEXT("GPU: %u work end events were dropped: no work interval was open; the queue was declared after its first work, or the begin was not traced (the gpu trace channel was off) (%s)."),
			Errors.NumEndsWithNoOpenScope, *FormatGpuQueueCounts(*this, &FGpuDataErrors::NumEndsWithNoOpenScope)));
	}
	if (Errors.NumScopesWithNoMetadata > 0)
	{
		Warnings.Add(FString::Printf(TEXT("GPU: %u work intervals were dropped: no metadata (%s)."),
			Errors.NumScopesWithNoMetadata, *FormatGpuQueueCounts(*this, &FGpuDataErrors::NumScopesWithNoMetadata)));
	}
	if (Errors.NumDroppedOpenScopes > 0)
	{
		Warnings.Add(FString::Printf(TEXT("GPU: %u work intervals were dropped: the next work interval on the queue began while they were open (%s)."),
			Errors.NumDroppedOpenScopes, *FormatGpuQueueCounts(*this, &FGpuDataErrors::NumDroppedOpenScopes)));
	}
	if (Errors.NumOpenAtEnd > 0)
	{
		Warnings.Add(FString::Printf(TEXT("GPU: %u work intervals were still open at the end of the trace: the frames they belong to are left out, with all their work (%s)."),
			Errors.NumOpenAtEnd, *FormatGpuQueueCounts(*this, &FGpuDataErrors::NumOpenAtEnd)));
	}
	if (Errors.NumUnnamedBreadcrumbs > 0)
	{
		Warnings.Add(FString::Printf(TEXT("GPU: %llu breadcrumb events have no name: their breadcrumb spec is not in the trace (%s)."),
			Errors.NumUnnamedBreadcrumbs, *FormatGpuQueueCounts(*this, &FGpuDataErrors::NumUnnamedBreadcrumbs)));
	}
	if (Errors.NumRedeclarations > 0)
	{
		Warnings.Add(FString::Printf(TEXT("GPU: %u queue declarations with another name were ignored: the first name is kept (%s)."),
			Errors.NumRedeclarations, *FormatGpuQueueCounts(*this, &FGpuDataErrors::NumRedeclarations)));
	}
	if (Errors.NumEventsBeforeQueueSpec > 0)
	{
		Warnings.Add(FString::Printf(TEXT("GPU: %llu work, wait and breadcrumb begin and end events were dropped: they came before their queue was declared (%s)."),
			Errors.NumEventsBeforeQueueSpec, *FormatGpuQueueCounts(*this, &FGpuDataErrors::NumEventsBeforeQueueSpec)));
	}
	if (!NumEventsByUndeclaredQueue.IsEmpty())
	{
		TArray<uint32> QueueIds;
		NumEventsByUndeclaredQueue.GetKeys(QueueIds);
		QueueIds.Sort();
		uint64 NumEvents = 0;
		TArray<FString> Parts;
		for (uint32 QueueId : QueueIds)
		{
			const uint64 Count = NumEventsByUndeclaredQueue[QueueId];
			NumEvents += Count;
			Parts.Add(FString::Printf(TEXT("queue id %u: %llu"), QueueId, Count));
		}
		Warnings.Add(FString::Printf(TEXT("GPU: %llu work, wait and breadcrumb begin and end events were dropped: their queue is not declared in the trace (%s)."),
			NumEvents, *FString::Join(Parts, TEXT(", "))));
	}
	// Last: it can refer to the warnings before it.
	FString NoKeptIntervals = MakeNoKeptIntervalsWarning();
	if (!NoKeptIntervals.IsEmpty())
	{
		Warnings.Add(MoveTemp(NoKeptIntervals));
	}
	return Warnings;
}

bool FGpuData::HasGpuWork() const
{
	return NumWorkIntervals > 0;
}

bool FGpuData::HasGpuWait() const
{
	return NumWaitIntervals > 0;
}

bool FGpuData::HasNoGpuScopes() const
{
	return !Queues.IsEmpty() && NumWorkEvents == 0 && NumBreadcrumbs == 0 && Errors.NumEventsBeforeQueueSpec == 0
		&& NumEventsByUndeclaredQueue.IsEmpty();
}

bool FGpuData::HasDroppedGpuEvents() const
{
	return Errors.NumFrameDecodeFailures > 0 || Errors.NumScopesWithNoMetadata > 0 || Errors.NumEndsWithNoOpenScope > 0
		|| Errors.NumEventsBeforeQueueSpec > 0 || !NumEventsByUndeclaredQueue.IsEmpty();
}

FString FGpuData::MakeNoKeptIntervalsWarning() const
{
	const bool bDroppedEvents = HasDroppedGpuEvents();
	if (NumWorkIntervals > 0 || NumWaitIntervals > 0 || (NumFrameZeroIntervals == 0 && !bDroppedEvents))
	{
		return FString();
	}
	const TCHAR* const FrameZeroText = TEXT("Frame 0 is the work before the queue's first frame boundary, or before its second when the trace starts with the engine.");
	if (!bDroppedEvents)
	{
		return FString::Printf(TEXT("GPU: the trace has no GPU times: all its %llu work and wait intervals are in GPU frame 0, which the GPU tools leave out, as it is not one whole frame. %s"),
			NumFrameZeroIntervals, FrameZeroText);
	}
	if (NumFrameZeroIntervals == 0)
	{
		return TEXT("GPU: the trace has no GPU times: no GPU work or wait interval was kept, and GPU events were dropped while loading, as the GPU warnings before this one say.");
	}
	return FString::Printf(TEXT("GPU: the trace has no GPU times: no GPU work or wait interval was kept. %llu work and wait intervals are in GPU frame 0, which the GPU tools leave out, as it is not one whole frame, and GPU events were dropped while loading, as the GPU warnings before this one say. %s"),
		NumFrameZeroIntervals, FrameZeroText);
}

void FGpuData::GetTimeSpan(double& OutStart, double& OutEnd) const
{
	const bool bHasIntervals = NumWorkIntervals + NumWaitIntervals > 0;
	OutStart = bHasIntervals ? EarliestStartTime : 0.0;
	OutEnd = bHasIntervals ? LatestEndTime : 0.0;
}

TArray<FGpuQueueWindowStats> FGpuData::ComputeQueueWindowStats(double StartTime, double EndTime) const
{
	TArray<FGpuQueueWindowStats> Result;
	Result.Reserve(Queues.Num());
	for (const FGpuQueueInfo& Queue : Queues)
	{
		FGpuQueueWindowStats& Stats = Result.AddDefaulted_GetRef();
		const TArray<FGpuWorkInterval>* Intervals = WorkIntervals.Find(Queue.QueueId);
		if (Intervals == nullptr)
		{
			continue;
		}

		TSet<uint32> FramesWithWork;
		for (const FGpuWorkInterval& Interval : *Intervals)
		{
			if (Interval.StartTime < StartTime || Interval.StartTime >= EndTime)
			{
				continue;
			}

			const bool bZeroLength = Interval.EndTime == Interval.StartTime;
			const double Seconds = Interval.EndTime - Interval.StartTime;
			if (Interval.bIsWait)
			{
				Stats.WaitSeconds += Seconds;
				continue;
			}
			++Stats.WorkCount;
			Stats.ZeroLengthWorkCount += bZeroLength ? 1 : 0;
			Stats.BusySeconds += Seconds;
			FramesWithWork.Add(Interval.Frame);
		}
		Stats.NumFramesWithWork = FramesWithWork.Num();
	}
	return Result;
}

void FGpuData::BuildFrames(const TMap<uint32, double>& InIncompleteFrameStarts)
{
	Frames.Reset();
	FrameQueues.Reset();
	FrameRanges.Reset();

	// The GpuWork intervals of all queues, sorted by frame then start. Each frame's run gives its start, its last work
	// end and the union of its intervals: overlapping intervals are merged, as the engine computes its GPU frame time.
	struct FFrameWork
	{
		uint32 Frame;
		double StartTime;
		double EndTime;
	};
	TArray64<FFrameWork> Work;
	Work.Reserve(static_cast<int64>(NumWorkIntervals));
	for (const FGpuQueueInfo& Queue : Queues)
	{
		if (const TArray<FGpuWorkInterval>* Intervals = WorkIntervals.Find(Queue.QueueId))
		{
			for (const FGpuWorkInterval& Interval : *Intervals)
			{
				if (!Interval.bIsWait)
				{
					Work.Add({ Interval.Frame, Interval.StartTime, Interval.EndTime });
				}
			}
		}
	}
	Algo::Sort(Work, [](const FFrameWork& A, const FFrameWork& B)
	{
		return A.Frame != B.Frame ? A.Frame < B.Frame : A.StartTime < B.StartTime;
	});

	double MergeStart = 0.0;
	double MergeEnd = 0.0;
	for (int64 Index = 0; Index < Work.Num(); ++Index)
	{
		const FFrameWork& Item = Work[Index];
		if (Frames.IsEmpty() || Frames.Last().Frame != Item.Frame)
		{
			FGpuFrame& Frame = Frames.AddDefaulted_GetRef();
			Frame.Frame = Item.Frame;
			Frame.StartTime = Item.StartTime;
			Frame.LastWorkEnd = Item.EndTime;
			MergeStart = Item.StartTime;
			MergeEnd = Item.EndTime;
		}
		else
		{
			FGpuFrame& Frame = Frames.Last();
			Frame.LastWorkEnd = FMath::Max(Frame.LastWorkEnd, Item.EndTime);
			if (Item.StartTime > MergeEnd)
			{
				Frame.UnionSeconds += MergeEnd - MergeStart;
				MergeStart = Item.StartTime;
				MergeEnd = Item.EndTime;
			}
			else
			{
				MergeEnd = FMath::Max(MergeEnd, Item.EndTime);
			}
		}

		if (Index + 1 == Work.Num() || Work[Index + 1].Frame != Item.Frame)
		{
			Frames.Last().UnionSeconds += MergeEnd - MergeStart;
		}
	}
	Work.Empty();

	// A frame number with only GpuWait intervals is a frame too, with no work: it spans its GpuWait intervals.
	const int32 NumFramesWithWork = Frames.Num();
	TMap<uint32, int32> FrameIndexes;
	FrameIndexes.Reserve(Frames.Num());
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FrameIndexes.Add(Frames[Index].Frame, Index);
	}
	for (const FGpuQueueInfo& Queue : Queues)
	{
		if (const TArray<FGpuWorkInterval>* Intervals = WorkIntervals.Find(Queue.QueueId))
		{
			for (const FGpuWorkInterval& Interval : *Intervals)
			{
				if (!Interval.bIsWait)
				{
					continue;
				}
				if (const int32* Index = FrameIndexes.Find(Interval.Frame))
				{
					if (*Index >= NumFramesWithWork)
					{
						FGpuFrame& Frame = Frames[*Index];
						Frame.StartTime = FMath::Min(Frame.StartTime, Interval.StartTime);
						Frame.LastWorkEnd = FMath::Max(Frame.LastWorkEnd, Interval.EndTime);
					}
					continue;
				}
				FrameIndexes.Add(Interval.Frame, Frames.Num());
				FGpuFrame& Frame = Frames.AddDefaulted_GetRef();
				Frame.Frame = Interval.Frame;
				Frame.StartTime = Interval.StartTime;
				Frame.LastWorkEnd = Interval.EndTime;
			}
		}
	}

	// The largest frame number with an interval: the last frame, which the trace stop can cut. 0 when there is none (frame
	// 0 is never in the data).
	uint32 LastFrame = 0;
	for (const FGpuFrame& Frame : Frames)
	{
		LastFrame = FMath::Max(LastFrame, Frame.Frame);
	}

	// A frame that lost all its intervals to the drop is added, with no work, at the start of its earliest lost scope. Else
	// the frame before it would span the gap, and would be taken as the frame before a jump in the frame numbers and
	// removed, though it is complete: the work after the "on" goes with the lost frame. It is removed below.
	for (const TPair<uint32, double>& Lost : InIncompleteFrameStarts)
	{
		if (!FrameIndexes.Contains(Lost.Key))
		{
			FrameIndexes.Add(Lost.Key, Frames.Num());
			FGpuFrame& Frame = Frames.AddDefaulted_GetRef();
			Frame.Frame = Lost.Key;
			Frame.StartTime = Lost.Value;
			Frame.LastWorkEnd = Lost.Value;
		}
	}

	// A frame that lost a scope starts, for the spans, where its earliest lost scope began. Else, when the gpu trace
	// channel was turned off in its first scope, it would start after the gap, and the frame before it would span the gap.
	// The frame itself is removed below, so only that span changes.
	for (FGpuFrame& Frame : Frames)
	{
		if (const double* Start = InIncompleteFrameStarts.Find(Frame.Frame))
		{
			Frame.StartTime = FMath::Min(Frame.StartTime, *Start);
		}
	}

	Algo::Sort(Frames, [](const FGpuFrame& A, const FGpuFrame& B)
	{
		return A.StartTime != B.StartTime ? A.StartTime < B.StartTime : A.Frame < B.Frame;
	});
	for (int32 FrameIndex = 0; FrameIndex < Frames.Num(); ++FrameIndex)
	{
		Frames[FrameIndex].SpanEnd = FrameIndex + 1 < Frames.Num() ? Frames[FrameIndex + 1].StartTime : Frames[FrameIndex].LastWorkEnd;
	}

	// Idle time: the span minus the time when any queue runs GpuWork, of any frame. A frame's work can run in the next
	// frame's span (async compute), so this is not the span minus the frame's own union. The spans are in time order and
	// do not overlap, and the busy runs come in time order, so one pass over both is enough. It runs on all frames, before
	// the incomplete frames are removed: their work ran, so it is not idle time in the frames around them.
	for (int32 FrameIndex = 0; FrameIndex < Frames.Num(); ++FrameIndex)
	{
		Frames[FrameIndex].IdleSeconds = GetFrameSpanSeconds(FrameIndex);
	}
	int32 FirstOpenFrame = 0;
	auto RemoveBusyTime = [this, &FirstOpenFrame](double BusyStart, double BusyEnd)
	{
		while (FirstOpenFrame < Frames.Num() && Frames[FirstOpenFrame].SpanEnd <= BusyStart)
		{
			++FirstOpenFrame;
		}
		for (int32 FrameIndex = FirstOpenFrame; FrameIndex < Frames.Num() && Frames[FrameIndex].StartTime < BusyEnd; ++FrameIndex)
		{
			const double OverlapStart = FMath::Max(BusyStart, Frames[FrameIndex].StartTime);
			const double OverlapEnd = FMath::Min(BusyEnd, Frames[FrameIndex].SpanEnd);
			Frames[FrameIndex].IdleSeconds -= FMath::Max(0.0, OverlapEnd - OverlapStart);
		}
	};

	// The busy runs: the GpuWork of all queues merged in start order. A queue's intervals are stored when they end,
	// which is their start order when the queue has no nested work. The order is checked, not assumed: a queue out of
	// order gets a sorted copy.
	TArray<TArray<FGpuWorkInterval>> SortedCopies;
	SortedCopies.Reserve(Queues.Num()); // the views below must not move
	TArray<TConstArrayView<FGpuWorkInterval>> QueueIntervals;
	for (const FGpuQueueInfo& Queue : Queues)
	{
		if (const TArray<FGpuWorkInterval>* Intervals = WorkIntervals.Find(Queue.QueueId))
		{
			if (Algo::IsSortedBy(*Intervals, &FGpuWorkInterval::StartTime))
			{
				QueueIntervals.Add(*Intervals);
			}
			else
			{
				TArray<FGpuWorkInterval>& Copy = SortedCopies.Add_GetRef(*Intervals);
				Algo::SortBy(Copy, &FGpuWorkInterval::StartTime);
				QueueIntervals.Add(Copy);
			}
		}
	}
	TArray<int32> NextIndexes;
	NextIndexes.SetNumZeroed(QueueIntervals.Num());
	bool bHasBusy = false;
	double BusyStart = 0.0;
	double BusyEnd = 0.0;
	for (;;)
	{
		// The GpuWork interval with the earliest start among the next ones of each queue
		const FGpuWorkInterval* Item = nullptr;
		int32 ItemQueue = INDEX_NONE;
		for (int32 QueueIndex = 0; QueueIndex < QueueIntervals.Num(); ++QueueIndex)
		{
			const TConstArrayView<FGpuWorkInterval> Intervals = QueueIntervals[QueueIndex];
			int32& Next = NextIndexes[QueueIndex];
			while (Next < Intervals.Num() && Intervals[Next].bIsWait)
			{
				++Next;
			}
			if (Next < Intervals.Num() && (!Item || Intervals[Next].StartTime < Item->StartTime))
			{
				Item = &Intervals[Next];
				ItemQueue = QueueIndex;
			}
		}
		if (!Item)
		{
			break;
		}
		++NextIndexes[ItemQueue];

		if (bHasBusy && Item->StartTime <= BusyEnd)
		{
			BusyEnd = FMath::Max(BusyEnd, Item->EndTime);
			continue;
		}
		if (bHasBusy)
		{
			RemoveBusyTime(BusyStart, BusyEnd);
		}
		bHasBusy = true;
		BusyStart = Item->StartTime;
		BusyEnd = Item->EndTime;
	}
	if (bHasBusy)
	{
		RemoveBusyTime(BusyStart, BusyEnd);
	}

	// Incomplete frames lost work, so they are removed with all their intervals: the frame before each jump in the frame
	// numbers (e.g. the gpu trace channel turned off for a time), the last frame (LastFrame), and the frames that lost a
	// scope while loading. The frame ranges are the runs of consecutive numbers of the frames kept. Each frame number is in
	// Frames once, so the count tells if there is a jump. Only then, or with frames that lost a scope, a copy is sorted by
	// frame number: Frames is in StartTime order. Else only the last frame is removed, and one range is left.
	if (Frames.Num() > 0)
	{
		uint32 MinFrame = Frames[0].Frame;
		uint32 MaxFrame = Frames[0].Frame;
		for (const FGpuFrame& Frame : Frames)
		{
			MinFrame = FMath::Min(MinFrame, Frame.Frame);
			MaxFrame = FMath::Max(MaxFrame, Frame.Frame);
		}
		TSet<uint32> IncompleteFrameNumbers;
		InIncompleteFrameStarts.GetKeys(IncompleteFrameNumbers);
		IncompleteFrameNumbers.Add(LastFrame);
		if (uint64(MaxFrame) - MinFrame + 1 != uint64(Frames.Num()) || !InIncompleteFrameStarts.IsEmpty())
		{
			TArray<int32> IndexesByFrame;
			IndexesByFrame.Reserve(Frames.Num());
			for (int32 Index = 0; Index < Frames.Num(); ++Index)
			{
				IndexesByFrame.Add(Index);
			}
			Algo::SortBy(IndexesByFrame, [this](int32 Index)
			{
				return Frames[Index].Frame;
			});
			for (int32 Position = 1; Position < IndexesByFrame.Num(); ++Position)
			{
				const uint32 FrameBefore = Frames[IndexesByFrame[Position - 1]].Frame;
				if (Frames[IndexesByFrame[Position]].Frame - FrameBefore > 1)
				{
					IncompleteFrameNumbers.Add(FrameBefore);
				}
			}
			for (int32 Index : IndexesByFrame)
			{
				const FGpuFrame& Frame = Frames[Index];
				if (IncompleteFrameNumbers.Contains(Frame.Frame))
				{
					continue;
				}
				if (!FrameRanges.IsEmpty() && Frame.Frame == FrameRanges.Last().StartFrame + uint32(FrameRanges.Last().NumFrames))
				{
					FGpuFrameRange& Range = FrameRanges.Last();
					Range.StartTime = FMath::Min(Range.StartTime, Frame.StartTime);
					Range.EndTime = FMath::Max(Range.EndTime, Frame.LastWorkEnd);
					++Range.NumFrames;
				}
				else
				{
					FrameRanges.Add({ Frame.StartTime, Frame.LastWorkEnd, Frame.Frame, 1 });
				}
			}
		}
		else if (Frames.Num() > 1)
		{
			FGpuFrameRange& Range = FrameRanges.Add_GetRef({ std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest(), MinFrame, Frames.Num() - 1 });
			for (const FGpuFrame& Frame : Frames)
			{
				if (Frame.Frame != MaxFrame)
				{
					Range.StartTime = FMath::Min(Range.StartTime, Frame.StartTime);
					Range.EndTime = FMath::Max(Range.EndTime, Frame.LastWorkEnd);
				}
			}
		}

		NumIncompleteFrames = Frames.RemoveAll([&IncompleteFrameNumbers](const FGpuFrame& Frame)
		{
			return IncompleteFrameNumbers.Contains(Frame.Frame);
		});

		// The whole-trace values describe the intervals kept: they are counted again, as the earliest start and the latest
		// end cannot be updated by removing intervals.
		NumWorkIntervals = 0;
		NumWaitIntervals = 0;
		NumIncompleteFrameIntervals = 0;
		EarliestStartTime = std::numeric_limits<double>::max();
		LatestEndTime = std::numeric_limits<double>::lowest();
		for (TPair<uint32, TArray<FGpuWorkInterval>>& Pair : WorkIntervals)
		{
			NumIncompleteFrameIntervals += Pair.Value.RemoveAll([&IncompleteFrameNumbers](const FGpuWorkInterval& Interval)
			{
				return IncompleteFrameNumbers.Contains(Interval.Frame);
			});
			for (const FGpuWorkInterval& Interval : Pair.Value)
			{
				NumWorkIntervals += Interval.bIsWait ? 0 : 1;
				NumWaitIntervals += Interval.bIsWait ? 1 : 0;
				EarliestStartTime = FMath::Min(EarliestStartTime, Interval.StartTime);
				LatestEndTime = FMath::Max(LatestEndTime, Interval.EndTime);
			}
		}
	}

	// The per-queue values, in the sorted frame order.
	FrameIndexes.Reset();
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		FrameIndexes.Add(Frames[Index].Frame, Index);
	}
	const int32 NumQueues = Queues.Num();
	FrameQueues.SetNum(Frames.Num() * NumQueues);
	for (int32 QueueIndex = 0; QueueIndex < NumQueues; ++QueueIndex)
	{
		if (const TArray<FGpuWorkInterval>* Intervals = WorkIntervals.Find(Queues[QueueIndex].QueueId))
		{
			for (const FGpuWorkInterval& Interval : *Intervals)
			{
				FGpuFrameQueueValues& Values = FrameQueues[FrameIndexes.FindChecked(Interval.Frame) * NumQueues + QueueIndex];
				const double Seconds = Interval.EndTime - Interval.StartTime;
				if (Interval.bIsWait)
				{
					Values.WaitSeconds += Seconds;
				}
				else
				{
					Values.BusySeconds += Seconds;
					Values.bHasWork = true;
				}
			}
		}
	}

	// The union is at most the sum of the queues' times, and at least the busiest queue's time: a queue's work does not
	// overlap, as a scope still open when the next one begins is dropped. A queue's busy + wait is not checked against the
	// frame span: a frame's work can run after the next frame starts (async compute). The tolerance covers rounding.
	constexpr double ToleranceSeconds = 1e-9;
	for (int32 FrameIndex = 0; FrameIndex < Frames.Num(); ++FrameIndex)
	{
		const FGpuFrame& Frame = Frames[FrameIndex];
		double MaxBusySeconds = 0.0;
		double SumBusySeconds = 0.0;
		for (int32 QueueIndex = 0; QueueIndex < NumQueues; ++QueueIndex)
		{
			const FGpuFrameQueueValues& Values = GetFrameQueue(FrameIndex, QueueIndex);
			MaxBusySeconds = FMath::Max(MaxBusySeconds, Values.BusySeconds);
			SumBusySeconds += Values.BusySeconds;
		}
		ensureMsgf(MaxBusySeconds <= Frame.UnionSeconds + ToleranceSeconds && Frame.UnionSeconds <= SumBusySeconds + ToleranceSeconds,
			TEXT("GPU frame %u: the union of the work is not between the busiest queue's time and the sum of the queues' times"), Frame.Frame);
	}
}

const FGpuFrameQueueValues& FGpuData::GetFrameQueue(int32 FrameIndex, int32 QueueIndex) const
{
	return FrameQueues[FrameIndex * Queues.Num() + QueueIndex];
}

double FGpuData::GetFrameSpanSeconds(int32 FrameIndex) const
{
	const FGpuFrame& Frame = Frames[FrameIndex];
	return Frame.SpanEnd - Frame.StartTime;
}

double FGpuData::GetFrameMaxQueueBusySeconds(int32 FrameIndex) const
{
	double MaxBusySeconds = 0.0;
	for (int32 QueueIndex = 0; QueueIndex < Queues.Num(); ++QueueIndex)
	{
		MaxBusySeconds = FMath::Max(MaxBusySeconds, GetFrameQueue(FrameIndex, QueueIndex).BusySeconds);
	}
	return MaxBusySeconds;
}

FGpuFrameSummary FGpuData::ComputeFrameSummary(double StartTime, double EndTime, double BudgetMs, int32 TopN) const
{
	// Frames is in StartTime order, so the frames in the range are next to each other.
	const int32 FirstFrame = StartTime >= 0.0 ? Algo::LowerBoundBy(Frames, StartTime, &FGpuFrame::StartTime) : 0;
	const int32 EndFrame = EndTime >= 0.0 ? Algo::LowerBoundBy(Frames, EndTime, &FGpuFrame::StartTime) : Frames.Num();

	FGpuFrameSummary Summary;
	Summary.FirstFrame = FirstFrame;
	Summary.NumFrames = FMath::Max(0, EndFrame - FirstFrame);
	Summary.GpuTimeMs.Reserve(Summary.NumFrames);
	Summary.MaxQueueBusyMs.Reserve(Summary.NumFrames);
	Summary.IdleMs.Reserve(Summary.NumFrames);
	Summary.WorstFrames.Reserve(Summary.NumFrames);
	Summary.Queues.SetNum(Queues.Num());
	for (FGpuFrameSummary::FQueue& Queue : Summary.Queues)
	{
		Queue.BusyMs.Reserve(Summary.NumFrames);
		Queue.WaitMs.Reserve(Summary.NumFrames);
	}

	for (int32 FrameIndex = FirstFrame; FrameIndex < FirstFrame + Summary.NumFrames; ++FrameIndex)
	{
		const FGpuFrame& Frame = Frames[FrameIndex];
		const double GpuTimeMs = Frame.UnionSeconds * 1000.0;
		const double MaxQueueBusyMs = GetFrameMaxQueueBusySeconds(FrameIndex) * 1000.0;
		Summary.GpuTimeMs.Add(GpuTimeMs);
		Summary.MaxQueueBusyMs.Add(MaxQueueBusyMs);
		// The subtractions of the busy times can leave a tiny negative rest.
		Summary.IdleMs.Add(FMath::Max(0.0, Frame.IdleSeconds) * 1000.0);
		Summary.OverBudgetCount += GpuTimeMs > BudgetMs ? 1 : 0;
		Summary.MaxQueueOverBudgetCount += MaxQueueBusyMs > BudgetMs ? 1 : 0;
		Summary.WorstFrames.Add(FrameIndex);

		for (int32 QueueIndex = 0; QueueIndex < Queues.Num(); ++QueueIndex)
		{
			const FGpuFrameQueueValues& Values = GetFrameQueue(FrameIndex, QueueIndex);
			FGpuFrameSummary::FQueue& Queue = Summary.Queues[QueueIndex];
			Queue.BusyMs.Add(Values.BusySeconds * 1000.0);
			Queue.WaitMs.Add(Values.WaitSeconds * 1000.0);
			Queue.NumFramesWithWork += Values.bHasWork ? 1 : 0;
		}
	}

	Summary.GpuTimeMs.Sort();
	Summary.MaxQueueBusyMs.Sort();
	Summary.IdleMs.Sort();
	for (FGpuFrameSummary::FQueue& Queue : Summary.Queues)
	{
		Queue.BusyMs.Sort();
		Queue.WaitMs.Sort();
	}

	Algo::Sort(Summary.WorstFrames, [this](int32 A, int32 B)
	{
		const FGpuFrame& FrameA = Frames[A];
		const FGpuFrame& FrameB = Frames[B];
		return FrameA.UnionSeconds != FrameB.UnionSeconds ? FrameA.UnionSeconds > FrameB.UnionSeconds : FrameA.Frame < FrameB.Frame;
	});
	Summary.WorstFrames.SetNum(FMath::Clamp(TopN, 0, Summary.WorstFrames.Num()));

	return Summary;
}
