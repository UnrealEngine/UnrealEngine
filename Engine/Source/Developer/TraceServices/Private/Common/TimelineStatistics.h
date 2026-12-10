// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Containers/Map.h"
#include "Containers/Queue.h"
#include "HAL/UnrealMemory.h"
#include "Misc/QueuedThreadPool.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"

// TraceServices
#include "TraceServices/Common/CancellationToken.h"
#include "TraceServices/Containers/Allocators.h"
#include "TraceServices/Containers/SlabAllocator.h"
#include "TraceServices/Containers/Timelines.h"

#include <cfloat>

namespace TraceServices
{

struct FAggregatedTimingStats
{
	uint64 InstanceCount = 0;
	double AverageInstanceCount = 0.0;
	double TotalInclusiveTime = 0.0;
	double MinInclusiveTime = DBL_MAX;
	double MaxInclusiveTime = -DBL_MAX;
	double AverageInclusiveTime = 0.0;
	double MedianInclusiveTime = 0.0;
	double TotalExclusiveTime = 0.0;
	double MinExclusiveTime = DBL_MAX;
	double MaxExclusiveTime = -DBL_MAX;
	double AverageExclusiveTime = 0.0;
	double MedianExclusiveTime = 0.0;
};

struct FFrameData
{
	double StartTime;
	double EndTime;
};

class FTimelineStatistics
{
public:
	template<typename KeyType, typename ValueType>
	class TAggregationResult
	{
	private:
		static constexpr uint64 AllocatorSlabSize = 1 * 1024 * 1024;

	public:
		TAggregationResult()
			: Allocator(AllocatorSlabSize)
		{
		}

		TAggregationResult(TSparseMap<KeyType, ValueType>& InMap)
			: Allocator(AllocatorSlabSize)
			, Map(InMap)
		{
		}

		// Non-copyable
		TAggregationResult(const TAggregationResult&) = delete;
		TAggregationResult& operator=(const TAggregationResult&) = delete;

		~TAggregationResult()
		{
		}

		ILinearAllocator& GetAllocator()
		{
			return Allocator;
		}

		TSparseMap<KeyType, ValueType>& GetMap()
		{
			return Map;
		}

		const TSparseMap<KeyType, ValueType>& GetMap() const
		{
			return Map;
		}

	private:
		FSlabAllocator Allocator; // to allocate extra data for histograms
		TSparseMap<KeyType, ValueType> Map;
	};

public:
	template<
		typename TimelineType,
		typename BucketMappingFunc,
		typename BucketKeyType
	>
	static void CreateAggregation(
		const TArray<const TimelineType*>& Timelines,
		BucketMappingFunc BucketMapper,
		double IntervalStart,
		double IntervalEnd,
		TSharedPtr<FCancellationToken> CancellationToken,
		TAggregationResult<BucketKeyType, FAggregatedTimingStats>& Result)
	{
		TAggregationResult<BucketKeyType, FInternalAggregationEntry> InternalResult;

		// Compute instance count and total/min/max inclusive/exclusive times for each timer.
		for (const TimelineType* Timeline : Timelines)
		{
			if (CancellationToken.IsValid() && CancellationToken->ShouldCancel())
			{
				return;
			}
			ProcessTimeline(Timeline, BucketMapper, UpdateTotalMinMaxTimerAggregationStats, IntervalStart, IntervalEnd, InternalResult);
		}

		// Now, as we know min/max inclusive/exclusive times for each timer, we can compute histogram and median values.
		const bool bComputeMedian = true;
		if (bComputeMedian)
		{
			// Update bucket size (DT) for computing histogram.
			for (auto& KV : InternalResult.GetMap())
			{
				InitHistogram(KV.Value, InternalResult.GetAllocator());
			}

			// Compute histogram.
			for (const TimelineType* Timeline : Timelines)
			{
				if (CancellationToken.IsValid() && CancellationToken->ShouldCancel())
				{
					return;
				}
				ProcessTimeline(Timeline, BucketMapper, UpdateHistogram, IntervalStart, IntervalEnd, InternalResult);
			}
		}

		// Compute average and median inclusive/exclusive times.
		for (auto& KV : InternalResult.GetMap())
		{
			PostProcessTimerStats(KV.Value, bComputeMedian);
			Result.GetMap().Add(KV.Key, KV.Value.Stats);
		}
	};

	template<
		typename TimelineType,
		typename BucketMappingFunc,
		typename BucketKeyType
	>
	static void CreateFrameStatsAggregation(
		const TArray<const TimelineType*>& Timelines,
		BucketMappingFunc BucketMapper,
		const TArray<FFrameData>& Frames,
		TSharedPtr<FCancellationToken> CancellationToken,
		TAggregationResult<BucketKeyType, FAggregatedTimingStats>& Result,
		double RatioOfThreadsToUse,
		// Caps the number of frames processed per enumeration pass (0 = automatic). Smaller values reduce
		// the per-task working set at the cost of more enumerations. Primarily a test hook to exercise the
		// multi-chunk path on small inputs; it can only shrink the chunk, never past the automatic budget.
		int32 InMaxFramesPerChunk = 0,
		// When true, skips the (approximate, histogram-based) median. Useful when the caller does not
		// display the median, and used by tests to exercise the no-median path on small inputs.
		bool bInSkipMedian = false)
	{
		const int32 FramesNum = Frames.Num();
		if (FramesNum == 0)
		{
			return;
		}

		const double StartTime = Frames[0].StartTime;
		const double EndTime = Frames[FramesNum - 1].EndTime;

		// Gather a stable, ordered key set for all timers in the range. A single shared set guarantees that
		// the dense index below (and therefore every task) observes identical timers in identical order.
		// Timers seen only between frames are included here; they end up with zeroed stats.
		TAggregationResult<BucketKeyType, FAggregatedTimingStats> InitialTimerMap;
		for (const TimelineType* Timeline : Timelines)
		{
			if (CancellationToken.IsValid() && CancellationToken->ShouldCancel())
			{
				return;
			}
			GatherKeysFromTimeline(Timeline, BucketMapper, StartTime, EndTime, InitialTimerMap);
		}

		const int32 NumTimers = InitialTimerMap.GetMap().Num();
		if (NumTimers == 0)
		{
			return;
		}

		// Assign each timer a dense index following the stable map order, so per-frame inclusive/exclusive
		// sums can be accumulated into flat, index-addressed buffers and folded back in the same order.
		TArray<BucketKeyType> DenseKeys;
		DenseKeys.Reserve(NumTimers);
		TMap<BucketKeyType, int32> KeyToDenseIndex;
		KeyToDenseIndex.Reserve(NumTimers);
		for (const auto& KV : InitialTimerMap.GetMap())
		{
			KeyToDenseIndex.Add(KV.Key, DenseKeys.Num());
			DenseKeys.Add(KV.Key);
		}

		// For very large timer*frame counts, allocating per-frame value arrays for the whole range would
		// risk an out of memory, so the median is not computed in that case.
		constexpr int64 MaxSize = 5 * 100 * 1000 * 1000;
		const bool bComputeMedian = !bInSkipMedian && ((int64)NumTimers * (int64)FramesNum < MaxSize);

		// Final per-timer stats, indexed by dense index (default-inits Min to DBL_MAX, Max to -DBL_MAX).
		TArray<FAggregatedTimingStats> GlobalStats;
		GlobalStats.SetNum(NumTimers);

		// When computing the median, each timer owns per-frame inclusive/exclusive sample arrays (one value
		// per frame). These double as the accumulation buffer: each task writes its own disjoint frame slice
		// (so no locking is needed) and the values are read back to feed the median histogram.
		struct FPerTimerFrameSamples
		{
			TArray<double> Inclusive;
			TArray<double> Exclusive;
		};
		TArray<FPerTimerFrameSamples> FrameSamples;
		if (bComputeMedian)
		{
			FrameSamples.SetNum(NumTimers);
			for (FPerTimerFrameSamples& Samples : FrameSamples)
			{
				Samples.Inclusive.SetNumZeroed(FramesNum);
				Samples.Exclusive.SetNumZeroed(FramesNum);
			}
		}

		// Partition the frames into contiguous ranges, one async task each.
		int32 NumTasks = FMath::Max(1, (int32)((float)GThreadPool->GetNumThreads() * RatioOfThreadsToUse));
		NumTasks = FMath::Min(NumTasks, FramesNum);

		// median ON: each task accumulates directly into the global per-frame arrays (one "chunk" spanning
		// its whole frame range). median OFF: there are no global arrays, so each task accumulates into a
		// reused local buffer and processes its range in sub-chunks of FramesPerChunk frames, bounded so the
		// total scratch across all tasks stays within MaxFrameBufferBytes.
		constexpr int64 MaxFrameBufferBytes = 2048ll * 1024 * 1024;
		int32 FramesPerChunk = FramesNum;
		if (!bComputeMedian)
		{
			const int64 PerTaskDoubles = FMath::Max((int64)1, MaxFrameBufferBytes / (int64)NumTasks / (int64)(2 * sizeof(double)));
			FramesPerChunk = (int32)FMath::Clamp(PerTaskDoubles / (int64)NumTimers, (int64)1, (int64)FramesNum);
		}
		if (InMaxFramesPerChunk > 0)
		{
			// The override only caps the chunk smaller (more passes); it must not push the median-OFF
			// scratch past the MaxFrameBufferBytes budget computed above, so take the min.
			FramesPerChunk = FMath::Min(FramesPerChunk, FMath::Clamp(InMaxFramesPerChunk, 1, FramesNum));
		}

		const int32 FramesPerTask = FramesNum / NumTasks;
		int32 ExtraFrameTasks = FramesNum - NumTasks * FramesPerTask;

		TQueue<TSharedPtr<TArray<FAggregatedTimingStats>>, EQueueMode::Mpsc> TaskResultsQueue;

		int32 StartIndex = 0;
		int32 EndIndex = FramesPerTask + (ExtraFrameTasks > 0 ? 1 : 0);
		--ExtraFrameTasks;

		TArray<UE::Tasks::TTask<void>> AsyncTasks;
		for (int32 TaskIndex = 0; TaskIndex < NumTasks; ++TaskIndex)
		{
			AsyncTasks.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION,
				[StartIndex, EndIndex, NumTimers, FramesPerChunk, bComputeMedian, &Timelines, BucketMapper, &KeyToDenseIndex, &Frames, &FrameSamples, &TaskResultsQueue, CancellationToken]()
				{
					if (CancellationToken.IsValid() && CancellationToken->ShouldCancel())
					{
						return;
					}

					// Per-timer results for this task's frames.
					TSharedPtr<TArray<FAggregatedTimingStats>> TaskStatsPtr = MakeShared<TArray<FAggregatedTimingStats>>();
					TaskStatsPtr->SetNum(NumTimers);
					FAggregatedTimingStats* TaskStats = TaskStatsPtr->GetData();

					TArray<uint64> InstanceCounts;
					InstanceCounts.SetNumZeroed(NumTimers);

					// Row base pointer per timer into the per-frame buffer; slot 0 maps to the chunk's first frame.
					TArray<double*> RowInclusive;
					TArray<double*> RowExclusive;
					RowInclusive.SetNum(NumTimers);
					RowExclusive.SetNum(NumTimers);

					// median OFF only: reused local scratch buffer for one chunk of frames.
					TArray<double> ChunkInclusive;
					TArray<double> ChunkExclusive;
					if (!bComputeMedian)
					{
						// FramesPerChunk is bounded (above) so this stays within the MaxFrameBufferBytes
						// budget and the int32 TArray size; the guard documents that invariant.
						const int64 ScratchDoubles = (int64)NumTimers * (int64)FramesPerChunk;
						checkf(ScratchDoubles <= (int64)MAX_int32, TEXT("Frame scratch element count (%.0f) exceeds int32"), (double)ScratchDoubles);
						ChunkInclusive.SetNumZeroed((int32)ScratchDoubles);
						ChunkExclusive.SetNumZeroed((int32)ScratchDoubles);
						for (int32 Dense = 0; Dense < NumTimers; ++Dense)
						{
							RowInclusive[Dense] = ChunkInclusive.GetData() + (int64)Dense * (int64)FramesPerChunk;
							RowExclusive[Dense] = ChunkExclusive.GetData() + (int64)Dense * (int64)FramesPerChunk;
						}
					}

					for (int32 ChunkLo = StartIndex; ChunkLo < EndIndex; ChunkLo += FramesPerChunk)
					{
						if (CancellationToken.IsValid() && CancellationToken->ShouldCancel())
						{
							return;
						}

						const int32 ChunkHi = FMath::Min(ChunkLo + FramesPerChunk, EndIndex);
						const int32 ChunkLen = ChunkHi - ChunkLo;

						if (bComputeMedian)
						{
							// Accumulate straight into this task's disjoint slice of the global arrays.
							for (int32 Dense = 0; Dense < NumTimers; ++Dense)
							{
								RowInclusive[Dense] = FrameSamples[Dense].Inclusive.GetData() + ChunkLo;
								RowExclusive[Dense] = FrameSamples[Dense].Exclusive.GetData() + ChunkLo;
							}
						}
						else
						{
							// Reused scratch must be cleared before this chunk accumulates into it.
							FMemory::Memzero(ChunkInclusive.GetData(), (int64)NumTimers * (int64)FramesPerChunk * sizeof(double));
							FMemory::Memzero(ChunkExclusive.GetData(), (int64)NumTimers * (int64)FramesPerChunk * sizeof(double));
						}

						// One enumeration per timeline over the whole chunk (instead of one per frame).
						// Timelines accumulate into the same per-frame slots, so a timer hit on several
						// timelines in the same frame is summed before it becomes a Min/Max/Median sample.
						for (const TimelineType* Timeline : Timelines)
						{
							if (CancellationToken.IsValid() && CancellationToken->ShouldCancel())
							{
								return;
							}

							EnumerateTimelineBlockIntoFrameBuffer(
								Timeline, BucketMapper, KeyToDenseIndex, Frames, ChunkLo, ChunkHi,
								RowInclusive.GetData(), RowExclusive.GetData(), InstanceCounts.GetData(), CancellationToken);
						}

						// Fold the chunk's per-frame samples into the task totals. Every timer is sampled in
						// every frame: a timer absent from a frame contributes a 0 sample, so Min becomes 0 for
						// any timer not present in all frames.
						for (int32 Dense = 0; Dense < NumTimers; ++Dense)
						{
							if (CancellationToken.IsValid() && CancellationToken->ShouldCancel())
							{
								return;
							}

							const double* InclusiveRow = RowInclusive[Dense];
							const double* ExclusiveRow = RowExclusive[Dense];
							FAggregatedTimingStats& Stats = TaskStats[Dense];
							for (int32 LocalFrame = 0; LocalFrame < ChunkLen; ++LocalFrame)
							{
								const double SampleInclusive = InclusiveRow[LocalFrame];
								Stats.TotalInclusiveTime += SampleInclusive;
								Stats.MinInclusiveTime = FMath::Min(Stats.MinInclusiveTime, SampleInclusive);
								Stats.MaxInclusiveTime = FMath::Max(Stats.MaxInclusiveTime, SampleInclusive);

								const double SampleExclusive = ExclusiveRow[LocalFrame];
								Stats.TotalExclusiveTime += SampleExclusive;
								Stats.MinExclusiveTime = FMath::Min(Stats.MinExclusiveTime, SampleExclusive);
								Stats.MaxExclusiveTime = FMath::Max(Stats.MaxExclusiveTime, SampleExclusive);
							}
						}
					}

					for (int32 Dense = 0; Dense < NumTimers; ++Dense)
					{
						TaskStats[Dense].InstanceCount = InstanceCounts[Dense];
					}

					TaskResultsQueue.Enqueue(MoveTemp(TaskStatsPtr));
				}));

			StartIndex = EndIndex;
			EndIndex = StartIndex + FramesPerTask + (ExtraFrameTasks > 0 ? 1 : 0);
			--ExtraFrameTasks;
		}

		check(StartIndex == FramesNum);

		// All tasks have finished writing the global arrays before the median reads them below.
		UE::Tasks::Wait(AsyncTasks);

		if (CancellationToken.IsValid() && CancellationToken->ShouldCancel())
		{
			return;
		}

		int32 ProcessedResults = 0;
		TSharedPtr<TArray<FAggregatedTimingStats>> TaskStatsPtr;
		while (TaskResultsQueue.Dequeue(TaskStatsPtr))
		{
			++ProcessedResults;

			const FAggregatedTimingStats* TaskStats = TaskStatsPtr->GetData();
			for (int32 Dense = 0; Dense < NumTimers; ++Dense)
			{
				const FAggregatedTimingStats& Source = TaskStats[Dense];
				FAggregatedTimingStats& Destination = GlobalStats[Dense];

				Destination.InstanceCount += Source.InstanceCount;

				Destination.TotalInclusiveTime += Source.TotalInclusiveTime;
				Destination.MinInclusiveTime = FMath::Min(Destination.MinInclusiveTime, Source.MinInclusiveTime);
				Destination.MaxInclusiveTime = FMath::Max(Destination.MaxInclusiveTime, Source.MaxInclusiveTime);

				Destination.TotalExclusiveTime += Source.TotalExclusiveTime;
				Destination.MinExclusiveTime = FMath::Min(Destination.MinExclusiveTime, Source.MinExclusiveTime);
				Destination.MaxExclusiveTime = FMath::Max(Destination.MaxExclusiveTime, Source.MaxExclusiveTime);
			}
		}
		ensure(ProcessedResults == NumTasks);

		if (bComputeMedian)
		{
			FSlabAllocator HistogramAllocator(1 * 1024 * 1024);
			for (int32 Dense = 0; Dense < NumTimers; ++Dense)
			{
				if (CancellationToken.IsValid() && CancellationToken->ShouldCancel())
				{
					return;
				}

				if (GlobalStats[Dense].InstanceCount == 0)
				{
					// Timers found only between frames have no samples to take a median over.
					continue;
				}

				// Compute the median inclusive/exclusive time from the per-frame samples (including the
				// implicit 0 samples for frames the timer was absent from), using the same histogram as
				// the instance-mode aggregation. The temporary is fresh per timer so its histograms start null.
				FInternalAggregationEntry AggregationEntry;
				AggregationEntry.Stats = GlobalStats[Dense];
				InitHistogram(AggregationEntry, HistogramAllocator);

				const FPerTimerFrameSamples& Samples = FrameSamples[Dense];
				for (int32 FrameIndex = 0; FrameIndex < FramesNum; ++FrameIndex)
				{
					UpdateHistogram(AggregationEntry, Samples.Inclusive[FrameIndex], Samples.Exclusive[FrameIndex]);
				}

				ComputeMedianFromHistogram(AggregationEntry);
				GlobalStats[Dense].MedianInclusiveTime = AggregationEntry.Stats.MedianInclusiveTime;
				GlobalStats[Dense].MedianExclusiveTime = AggregationEntry.Stats.MedianExclusiveTime;
			}
		}

		for (int32 Dense = 0; Dense < NumTimers; ++Dense)
		{
			FAggregatedTimingStats& Stats = GlobalStats[Dense];

			Stats.AverageInclusiveTime = Stats.TotalInclusiveTime / FramesNum;
			Stats.AverageExclusiveTime = Stats.TotalExclusiveTime / FramesNum;
			Stats.AverageInstanceCount = static_cast<double>(Stats.InstanceCount) / FramesNum;

			Result.GetMap().Add(DenseKeys[Dense], Stats);
		}
	}

private:
	struct FInternalAggregationEntry
	{
		FInternalAggregationEntry() = default;
		~FInternalAggregationEntry();

		FAggregatedTimingStats Stats;

		// Histogram for computing median inclusive time.
		class FInternalHistogram* InclHistogram = nullptr;

		// Histogram for computing median exclusive time.
		class FInternalHistogram* ExclHistogram = nullptr;
	};

	template<
		typename TimelineType,
		typename BucketMappingFunc,
		typename BucketKeyType,
		typename CallbackType
	>
	static void ProcessTimeline(
		const TimelineType* Timeline,
		BucketMappingFunc BucketMapper,
		CallbackType Callback,
		double IntervalStart,
		double IntervalEnd,
		TAggregationResult<BucketKeyType, FInternalAggregationEntry>& InternalResult)
	{
		struct FStackEntry
		{
			double StartTime;
			double ExclusiveTime;
			BucketKeyType BucketKey;
		};

		TArray<FStackEntry> Stack;
		Stack.Reserve(1024);
		double LastTime = 0.0;
		Timeline->EnumerateEvents(IntervalStart, IntervalEnd,
			[BucketMapper, Callback, IntervalStart, IntervalEnd, &Stack, &LastTime, &InternalResult]
			(bool IsEnter, double Time, const typename TimelineType::EventType& Event)
			{
				Time = FMath::Clamp(Time, IntervalStart, IntervalEnd);
				BucketKeyType BucketKey = BucketMapper(Event);
				if (Stack.Num())
				{
					FStackEntry& StackEntry = Stack.Top();
					StackEntry.ExclusiveTime += Time - LastTime;
				}
				LastTime = Time;
				if (IsEnter)
				{
					FStackEntry& StackEntry = Stack.AddDefaulted_GetRef();
					StackEntry.StartTime = Time;
					StackEntry.ExclusiveTime = 0.0;
					StackEntry.BucketKey = BucketKey;
					InternalResult.GetMap().FindOrAdd(BucketKey);
				}
				else
				{
					check(Stack.Num() > 0);
					FStackEntry& StackEntry = Stack.Last();
					double EventInclusiveTime = Time - StackEntry.StartTime;
					check(EventInclusiveTime >= 0.0);
					double EventExclusiveTime = StackEntry.ExclusiveTime;
					check(EventExclusiveTime >= 0.0 && EventExclusiveTime <= EventInclusiveTime);
					Stack.Pop(EAllowShrinking::No);
					double EventNonRecursiveInclusiveTime = EventInclusiveTime;
					for (const FStackEntry& AncestorStackEntry : Stack)
					{
						if (AncestorStackEntry.BucketKey == BucketKey)
						{
							EventNonRecursiveInclusiveTime = 0.0;
						}
					}
					Callback(InternalResult.GetMap()[BucketKey], EventNonRecursiveInclusiveTime, EventExclusiveTime);
				}
				return EEventEnumerate::Continue;
			});
	}

	// Enumerates one timeline a single time over the absolute frame range [ChunkLo, ChunkHi) and
	// accumulates per-frame inclusive/exclusive time per timer, splitting each open scope at every frame
	// boundary so scopes are not bridged across frames. This mirrors FTimingProfilerProvider::
	// CreateButterflyInternal and reproduces the per-frame algorithm without re-enumerating per frame.
	//
	// RowInclusive[Dense] / RowExclusive[Dense] address that timer's per-frame slots, where slot 0 maps
	// to frame ChunkLo. The caller may point these at a shared per-frame array (one task per disjoint
	// frame slice) or at a reused scratch buffer. Values are added (+=), so the slots must be pre-zeroed.
	// InstanceCounts[Dense] is incremented once per scope instance observed in a frame, including each
	// frame a long scope crosses, matching the per-frame InstanceCount. Inclusive time is suppressed for
	// recursive re-entries of the same timer (an ancestor shares it); exclusive time and count always apply.
	template<
		typename TimelineType,
		typename BucketMappingFunc,
		typename BucketKeyType
	>
	static void EnumerateTimelineBlockIntoFrameBuffer(
		const TimelineType* Timeline,
		BucketMappingFunc BucketMapper,
		const TMap<BucketKeyType, int32>& KeyToDenseIndex,
		const TArray<FFrameData>& Frames,
		int32 ChunkLo,
		int32 ChunkHi,
		double* const* RowInclusive,
		double* const* RowExclusive,
		uint64* InstanceCounts,
		const TSharedPtr<FCancellationToken>& CancellationToken)
	{
		struct FStackEntry
		{
			double StartTime;
			double ExclusiveTime;
			int32 DenseIndex;
			bool bIsRecursive;
			bool bStartedInFrame; // true only for a genuine enter inside this task's range and not in a gap
		};

		TArray<FStackEntry> Stack;
		Stack.Reserve(1024);

		const double RangeStart = Frames[ChunkLo].StartTime;
		const double RangeEnd = Frames[ChunkHi - 1].EndTime;

		int32 FrameIndex = ChunkLo;
		double LastTime = RangeStart;
		uint64 EventCounter = 0;

		Timeline->EnumerateEvents(RangeStart, RangeEnd,
			[BucketMapper, &KeyToDenseIndex, &Frames, ChunkLo, ChunkHi, RowInclusive, RowExclusive, InstanceCounts, &Stack, &FrameIndex, &LastTime, &EventCounter, RangeStart, RangeEnd, &CancellationToken]
			(bool IsEnter, double Time, const typename TimelineType::EventType& Event)
			{
				// Periodically honour cancellation; the partial result is discarded by the caller.
				if (((++EventCounter) & 0xFFFFull) == 0 && CancellationToken.IsValid() && CancellationToken->ShouldCancel())
				{
					return EEventEnumerate::Stop;
				}

				// The timeline delivers a scope already open at RangeStart as an enter carrying its real
				// (pre-clamp) begin time < RangeStart. Keep the raw time so the enter handler can tell a
				// genuine in-range enter from such a carried-in scope (which is counted by an earlier task).
				const double RawTime = Time;
				Time = FMath::Clamp(Time, RangeStart, RangeEnd);

				// Advance the frame cursor to the current event, finalizing every open scope for the frame
				// being left and reopening it at the start of the next frame (split at frame boundaries).
				while (FrameIndex < ChunkHi - 1 && Time >= Frames[FrameIndex].EndTime)
				{
					const double Boundary = Frames[FrameIndex].EndTime;
					const double NextStart = Frames[FrameIndex + 1].StartTime;
					const int32 LocalFrame = FrameIndex - ChunkLo;

					if (Stack.Num())
					{
						Stack.Top().ExclusiveTime += Boundary - LastTime;
					}
					for (FStackEntry& StackEntry : Stack)
					{
						if (!StackEntry.bIsRecursive)
						{
							RowInclusive[StackEntry.DenseIndex][LocalFrame] += Boundary - StackEntry.StartTime;
						}
						RowExclusive[StackEntry.DenseIndex][LocalFrame] += StackEntry.ExclusiveTime;
						++InstanceCounts[StackEntry.DenseIndex];

						// Reopen the scope at the start of the next frame. The reopened start is not a genuine
						// enter (the scope was already counted in the frame it just left), so a later
						// zero-duration leave at this start must not be counted again.
						StackEntry.StartTime = NextStart;
						StackEntry.ExclusiveTime = 0.0;
						StackEntry.bStartedInFrame = false;
					}
					// Exclude the inter-frame gap from exclusive-time accounting.
					LastTime = NextStart;
					++FrameIndex;
				}

				// Frames are not guaranteed to be contiguous. An event whose (clamped) time precedes the
				// current frame's start lies in an inter-frame gap: the per-frame algorithm never enumerates
				// it, so it must not contribute count or time. We still clamp to the frame start so an
				// in-progress scope keeps non-negative inclusive/exclusive times (the gap is excluded).
				const bool bIsInFrameGap = Time < Frames[FrameIndex].StartTime;
				Time = FMath::Max(Time, Frames[FrameIndex].StartTime);

				if (Stack.Num())
				{
					Stack.Top().ExclusiveTime += Time - LastTime;
				}
				LastTime = Time;

				if (IsEnter)
				{
					const BucketKeyType BucketKey = BucketMapper(Event);
					const int32* FoundDenseIndex = KeyToDenseIndex.Find(BucketKey);
					check(FoundDenseIndex != nullptr); // the key set was gathered over the whole range
					const int32 DenseIndex = *FoundDenseIndex;

					FStackEntry& StackEntry = Stack.AddDefaulted_GetRef();
					StackEntry.StartTime = Time;
					StackEntry.ExclusiveTime = 0.0;
					StackEntry.DenseIndex = DenseIndex;
					StackEntry.bIsRecursive = false;
					// Genuine in-range enter (real begin at/after RangeStart) that lands inside a frame.
					// A carried-in scope (RawTime < RangeStart) or a begin in an inter-frame gap is not.
					StackEntry.bStartedInFrame = (RawTime >= RangeStart) && !bIsInFrameGap;
					for (int32 StackIndex = 0, StackEnd = Stack.Num() - 1; StackIndex < StackEnd; ++StackIndex)
					{
						if (Stack[StackIndex].DenseIndex == DenseIndex)
						{
							StackEntry.bIsRecursive = true;
							break;
						}
					}
				}
				else
				{
					check(Stack.Num() > 0);
					FStackEntry& StackEntry = Stack.Top();

					// Count this instance for the current frame only where it has real presence under
					// half-open frames [Start, End). A positive-duration leave always counts (it occupies
					// time in this frame). A zero-duration leave counts only when it is a genuine
					// instantaneous event the frame owns: the scope was entered in-range, in this frame
					// (bStartedInFrame), the leave is a real leave (RawTime <= RangeEnd, not a synthetic
					// leave clamped down from a scope that extends past the selection), and its instant lies
					// strictly before the frame end -- the global last frame additionally owns the
					// selection's end point. This drops the boundary phantoms a task's closed-interval
					// enumeration would otherwise double-count: a scope reopened at a boundary, one carried
					// into this task across its start, one beginning exactly on this task's trailing edge
					// (its instant belongs to the following frame), and one beginning at the selection end
					// but extending beyond it (no presence in the selection at all).
					const double EventInclusiveTime = Time - StackEntry.StartTime;
					check(EventInclusiveTime >= 0.0);
					const bool bZeroDurationOwnedHere = StackEntry.bStartedInFrame && RawTime <= RangeEnd
						&& (Time < Frames[FrameIndex].EndTime || FrameIndex == Frames.Num() - 1);
					if (!bIsInFrameGap && (EventInclusiveTime > 0.0 || bZeroDurationOwnedHere))
					{
						const int32 LocalFrame = FrameIndex - ChunkLo;
						check(StackEntry.ExclusiveTime >= 0.0 && StackEntry.ExclusiveTime <= EventInclusiveTime);
						if (!StackEntry.bIsRecursive)
						{
							RowInclusive[StackEntry.DenseIndex][LocalFrame] += EventInclusiveTime;
						}
						RowExclusive[StackEntry.DenseIndex][LocalFrame] += StackEntry.ExclusiveTime;
						++InstanceCounts[StackEntry.DenseIndex];
					}

					Stack.Pop(EAllowShrinking::No);
				}

				return EEventEnumerate::Continue;
			});
	}

	template<
		typename TimelineType,
		typename BucketMappingFunc,
		typename BucketKeyType
	>
	static void GatherKeysFromTimeline(
		const TimelineType* Timeline,
		BucketMappingFunc BucketMapper,
		double IntervalStart,
		double IntervalEnd,
		TAggregationResult<BucketKeyType, FAggregatedTimingStats>& InternalResult)
	{
		Timeline->EnumerateEvents(IntervalStart, IntervalEnd,
			[BucketMapper, IntervalStart, IntervalEnd, &InternalResult]
			(bool IsEnter, double Time, const typename TimelineType::EventType& Event)
			{
				BucketKeyType BucketKey = BucketMapper(Event);

				if (IsEnter)
				{
					InternalResult.GetMap().FindOrAdd(BucketKey);
				}

				return EEventEnumerate::Continue;
			});
	}

	static void UpdateTotalMinMaxTimerAggregationStats(FInternalAggregationEntry& AggregationEntry, double InclTime, double ExclTime);
	static void UpdateTotalMinMaxTimerStats(FAggregatedTimingStats& Stats, double InclTime, double ExclTime);
	static void InitHistogram(FInternalAggregationEntry& AggregationEntry, ILinearAllocator& Allocator);
	static void UpdateHistogram(FInternalAggregationEntry& AggregationEntry, double InclTime, double ExclTime);
	static void ComputeMedianFromHistogram(FInternalAggregationEntry& AggregationEntry);
	static void PostProcessTimerStats(FInternalAggregationEntry& AggregationEntry, bool bComputeMedian);
};

} // namespace TraceServices
