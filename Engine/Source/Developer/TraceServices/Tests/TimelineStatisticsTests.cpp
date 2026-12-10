// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Common/TimelineStatistics.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/NumericLimits.h"
#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"
#include "Model/MonotonicTimeline.h"
#include "Templates/SharedPointer.h"
#include "Tests/TestHarnessAdapter.h"
#include "Tests/TraceServicesTestCommon.h"
#include "Tests/TraceServicesTestNames.h"
#include "TraceServices/Containers/SlabAllocator.h"
#include "TraceServices/Model/TimingProfiler.h"

namespace UE::Insights::Tests
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FTimelineStatistics::CreateFrameStatsAggregation correctness
//
// These tests exercise the frame-based timer aggregation directly on hand-built timelines, comparing the
// single-pass implementation against an independent, straightforward "enumerate each frame separately"
// reference. The median is histogram-based (approximate) so it is only checked for lying within
// [Min, Max]; every other statistic is compared against the reference exactly (InstanceCount) or within a
// tight tolerance. Cases where events land exactly on frame boundaries are validated separately against a
// half-open instance-count oracle (see FFrameStatsAggregationBoundaryTest).
////////////////////////////////////////////////////////////////////////////////////////////////////

namespace FrameStatsAggregationTestHelpers
{
	using namespace TraceServices;

	using FEventTimeline = TMonotonicTimeline<FTimingProfilerEvent>;

	struct FSynthEvent
	{
		bool bEnter;
		double Time;
		uint32 TimerIndex; // ignored for leave events
	};

	static void BuildTimeline(FEventTimeline& Timeline, const TArray<FSynthEvent>& Events)
	{
		for (const FSynthEvent& Event : Events)
		{
			if (Event.bEnter)
			{
				FTimingProfilerEvent TimelineEvent;
				TimelineEvent.TimerIndex = Event.TimerIndex;
				Timeline.AppendBeginEvent(Event.Time, TimelineEvent);
			}
			else
			{
				Timeline.AppendEndEvent(Event.Time);
			}
		}
	}

	static void CheckEqual(const TCHAR* What, uint64 Actual, uint64 Expected)
	{
		if (Actual != Expected)
		{
			FAIL_CHECK(FString::Printf(TEXT("%s: %llu, expected %llu"), What, Actual, Expected));
		}
	}

	static void CheckNearlyEqual(const TCHAR* What, double Actual, double Expected)
	{
		if (!FMath::IsNearlyEqual(Actual, Expected, 1.e-9))
		{
			FAIL_CHECK(FString::Printf(TEXT("%s: %.12g, expected %.12g"), What, Actual, Expected));
		}
	}

	struct FReferenceStats
	{
		uint64 InstanceCount = 0;
		double TotalInclusiveTime = 0.0;
		double MinInclusiveTime = DBL_MAX;
		double MaxInclusiveTime = -DBL_MAX;
		double TotalExclusiveTime = 0.0;
		double MinExclusiveTime = DBL_MAX;
		double MaxExclusiveTime = -DBL_MAX;
	};

	// Accumulates one frame's per-timer inclusive/exclusive sums for one timeline, clamping events to the
	// frame and suppressing inclusive time for recursive re-entries of the same timer.
	static void ReferenceProcessFrame(
		const FEventTimeline& Timeline,
		double IntervalStart,
		double IntervalEnd,
		TMap<uint32, double>& InOutFrameInclusive,
		TMap<uint32, double>& InOutFrameExclusive,
		TMap<uint32, uint64>& InOutFrameCount)
	{
		struct FStackEntry
		{
			double StartTime;
			double ExclusiveTime;
			uint32 BucketKey;
		};

		TArray<FStackEntry> Stack;
		double LastTime = 0.0;
		Timeline.EnumerateEvents(IntervalStart, IntervalEnd,
			[IntervalStart, IntervalEnd, &Stack, &LastTime, &InOutFrameInclusive, &InOutFrameExclusive, &InOutFrameCount]
			(bool bIsEnter, double Time, const FTimingProfilerEvent& Event)
			{
				Time = FMath::Clamp(Time, IntervalStart, IntervalEnd);
				const uint32 BucketKey = Event.TimerIndex;
				if (Stack.Num())
				{
					Stack.Top().ExclusiveTime += Time - LastTime;
				}
				LastTime = Time;
				if (bIsEnter)
				{
					FStackEntry& StackEntry = Stack.AddDefaulted_GetRef();
					StackEntry.StartTime = Time;
					StackEntry.ExclusiveTime = 0.0;
					StackEntry.BucketKey = BucketKey;
				}
				else
				{
					FStackEntry& StackEntry = Stack.Last();
					const double InclusiveTime = Time - StackEntry.StartTime;
					const double ExclusiveTime = StackEntry.ExclusiveTime;
					Stack.Pop(EAllowShrinking::No);
					double NonRecursiveInclusiveTime = InclusiveTime;
					for (const FStackEntry& Ancestor : Stack)
					{
						if (Ancestor.BucketKey == BucketKey)
						{
							NonRecursiveInclusiveTime = 0.0;
						}
					}
					InOutFrameInclusive.FindOrAdd(BucketKey) += NonRecursiveInclusiveTime;
					InOutFrameExclusive.FindOrAdd(BucketKey) += ExclusiveTime;
					InOutFrameCount.FindOrAdd(BucketKey) += 1;
				}
				return EEventEnumerate::Continue;
			});
	}

	static TMap<uint32, FReferenceStats> ReferenceAggregate(
		const TArray<const FEventTimeline*>& Timelines,
		const TArray<FFrameData>& Frames)
	{
		TMap<uint32, FReferenceStats> Result;
		const int32 FramesNum = Frames.Num();
		if (FramesNum == 0)
		{
			return Result;
		}

		const double RangeStart = Frames[0].StartTime;
		const double RangeEnd = Frames[FramesNum - 1].EndTime;

		// Gather every timer seen anywhere in the range, matching the production key gathering.
		for (const FEventTimeline* Timeline : Timelines)
		{
			Timeline->EnumerateEvents(RangeStart, RangeEnd,
				[&Result](bool bIsEnter, double, const FTimingProfilerEvent& Event)
				{
					if (bIsEnter)
					{
						Result.FindOrAdd(Event.TimerIndex);
					}
					return EEventEnumerate::Continue;
				});
		}

		for (int32 FrameIndex = 0; FrameIndex < FramesNum; ++FrameIndex)
		{
			TMap<uint32, double> FrameInclusive;
			TMap<uint32, double> FrameExclusive;
			TMap<uint32, uint64> FrameCount;
			for (const FEventTimeline* Timeline : Timelines)
			{
				ReferenceProcessFrame(*Timeline, Frames[FrameIndex].StartTime, Frames[FrameIndex].EndTime, FrameInclusive, FrameExclusive, FrameCount);
			}

			// A timer absent from this frame folds a 0 sample (so Min becomes 0), matching production.
			for (auto& KV : Result)
			{
				const uint32 Key = KV.Key;
				FReferenceStats& Stats = KV.Value;
				const double Inclusive = FrameInclusive.FindRef(Key);
				const double Exclusive = FrameExclusive.FindRef(Key);
				Stats.TotalInclusiveTime += Inclusive;
				Stats.MinInclusiveTime = FMath::Min(Stats.MinInclusiveTime, Inclusive);
				Stats.MaxInclusiveTime = FMath::Max(Stats.MaxInclusiveTime, Inclusive);
				Stats.TotalExclusiveTime += Exclusive;
				Stats.MinExclusiveTime = FMath::Min(Stats.MinExclusiveTime, Exclusive);
				Stats.MaxExclusiveTime = FMath::Max(Stats.MaxExclusiveTime, Exclusive);
				Stats.InstanceCount += FrameCount.FindRef(Key);
			}
		}

		return Result;
	}

	static void RunAndCompare(
		const TCHAR* Label,
		const TArray<const FEventTimeline*>& Timelines,
		const TArray<FFrameData>& Frames,
		int32 MaxFramesPerChunk,
		bool bSkipMedian)
	{
		const int32 FramesNum = Frames.Num();

		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> NewResult;
		TestCommon::CreateFrameStatsAggregationByTimerIndex(Timelines, Frames, NewResult, MaxFramesPerChunk, bSkipMedian);

		const TMap<uint32, FReferenceStats> Reference = ReferenceAggregate(Timelines, Frames);

		auto CheckNearly = [Label](uint32 Key, const TCHAR* Field, double NewValue, double RefValue)
		{
			const double Tolerance = 1.e-6 * FMath::Max(1.0, FMath::Max(FMath::Abs(NewValue), FMath::Abs(RefValue)));
			if (FMath::Abs(NewValue - RefValue) > Tolerance)
			{
				FAIL_CHECK(FString::Printf(TEXT("[%s] timer %u %s mismatch: new=%.12g ref=%.12g"), Label, Key, Field, NewValue, RefValue));
			}
		};

		int32 NewCount = 0;
		for (const auto& KV : NewResult.GetMap())
		{
			++NewCount;
			const uint32 Key = KV.Key;
			const FAggregatedTimingStats& Stats = KV.Value;

			const FReferenceStats* Ref = Reference.Find(Key);
			if (!Ref)
			{
				FAIL_CHECK(FString::Printf(TEXT("[%s] timer %u present in new result but not in reference"), Label, Key));
				continue;
			}

			if (Stats.InstanceCount != Ref->InstanceCount)
			{
				FAIL_CHECK(FString::Printf(TEXT("[%s] timer %u InstanceCount mismatch: new=%llu ref=%llu"), Label, Key, Stats.InstanceCount, Ref->InstanceCount));
			}

			CheckNearly(Key, TEXT("TotalInclusiveTime"), Stats.TotalInclusiveTime, Ref->TotalInclusiveTime);
			CheckNearly(Key, TEXT("MinInclusiveTime"), Stats.MinInclusiveTime, Ref->MinInclusiveTime);
			CheckNearly(Key, TEXT("MaxInclusiveTime"), Stats.MaxInclusiveTime, Ref->MaxInclusiveTime);
			CheckNearly(Key, TEXT("TotalExclusiveTime"), Stats.TotalExclusiveTime, Ref->TotalExclusiveTime);
			CheckNearly(Key, TEXT("MinExclusiveTime"), Stats.MinExclusiveTime, Ref->MinExclusiveTime);
			CheckNearly(Key, TEXT("MaxExclusiveTime"), Stats.MaxExclusiveTime, Ref->MaxExclusiveTime);
			CheckNearly(Key, TEXT("AverageInclusiveTime"), Stats.AverageInclusiveTime, Ref->TotalInclusiveTime / FramesNum);
			CheckNearly(Key, TEXT("AverageExclusiveTime"), Stats.AverageExclusiveTime, Ref->TotalExclusiveTime / FramesNum);
			CheckNearly(Key, TEXT("AverageInstanceCount"), Stats.AverageInstanceCount, static_cast<double>(Ref->InstanceCount) / FramesNum);

			if (!bSkipMedian && Stats.InstanceCount > 0)
			{
				const double RangeTolerance = 1.e-6 * FMath::Max(1.0, FMath::Abs(Stats.MaxInclusiveTime));
				if (Stats.MedianInclusiveTime < Stats.MinInclusiveTime - RangeTolerance ||
					Stats.MedianInclusiveTime > Stats.MaxInclusiveTime + RangeTolerance)
				{
					FAIL_CHECK(FString::Printf(TEXT("[%s] timer %u MedianInclusiveTime %.12g outside [%.12g, %.12g]"), Label, Key, Stats.MedianInclusiveTime, Stats.MinInclusiveTime, Stats.MaxInclusiveTime));
				}
			}
		}

		if (NewCount != Reference.Num())
		{
			FAIL_CHECK(FString::Printf(TEXT("[%s] timer count mismatch: new=%d ref=%d"), Label, NewCount, Reference.Num()));
		}
	}

	// Independent instance-count oracle using the half-open rule: a scope instance is counted in a frame
	// iff it has real presence there -- positive overlap with [FrameStart, FrameEnd), the boundary instant
	// belonging to the following frame; the final frame additionally owns the selection's end point.
	static TMap<uint32, uint64> HalfOpenInstanceCounts(
		const TArray<const FEventTimeline*>& Timelines,
		const TArray<FFrameData>& Frames)
	{
		TMap<uint32, uint64> Counts;
		const int32 FramesNum = Frames.Num();
		if (FramesNum == 0)
		{
			return Counts;
		}
		const double RangeStart = Frames[0].StartTime;
		const double RangeEnd = Frames[FramesNum - 1].EndTime;
		for (const FEventTimeline* Timeline : Timelines)
		{
			Timeline->EnumerateEvents(RangeStart, RangeEnd,
				[&Counts, &Frames, FramesNum]
				(double Start, double End, uint32 /*Depth*/, const FTimingProfilerEvent& Event)
				{
					uint64& Count = Counts.FindOrAdd(Event.TimerIndex);
					for (int32 FrameIndex = 0; FrameIndex < FramesNum; ++FrameIndex)
					{
						const double S = Frames[FrameIndex].StartTime;
						const double E = Frames[FrameIndex].EndTime;
						const bool bLast = (FrameIndex == FramesNum - 1);
						if (Start == End)
						{
							if ((S <= Start && Start < E) || (bLast && Start == E))
							{
								++Count;
							}
						}
						else if (FMath::Max(Start, S) < FMath::Min(End, E))
						{
							++Count;
						}
					}
					return EEventEnumerate::Continue;
				});
		}
		return Counts;
	}

	// Asserts the single-pass InstanceCount matches the half-open oracle for every timer.
	static void RunHalfOpenCountCheck(
		const TCHAR* Label,
		const TArray<const FEventTimeline*>& Timelines,
		const TArray<FFrameData>& Frames)
	{
		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> NewResult;
		TestCommon::CreateFrameStatsAggregationByTimerIndex(Timelines, Frames, NewResult);

		const TMap<uint32, uint64> Expected = HalfOpenInstanceCounts(Timelines, Frames);
		for (const auto& KV : NewResult.GetMap())
		{
			const uint64 ExpectedCount = Expected.FindRef(KV.Key);
			if (KV.Value.InstanceCount != ExpectedCount)
			{
				FAIL_CHECK(FString::Printf(TEXT("[%s] timer %u InstanceCount new=%llu expected(half-open)=%llu"),
					Label, KV.Key, KV.Value.InstanceCount, ExpectedCount));
			}
		}
	}
} // namespace FrameStatsAggregationTestHelpers

TEST_CASE_NAMED(
	FFrameStatsAggregationTest,
	TRACESERVICES_TEST_NAME("FrameStatsAggregation"),
	"[EditorContext][ProgramContext][EngineFilter]")
{
	using namespace TraceServices;
	using namespace FrameStatsAggregationTestHelpers;

	// Scenario 1: a scope spanning an inter-frame gap, plus a timer absent from some frames (Min must be 0).
	{
		FSlabAllocator Allocator(2 << 20);
		FEventTimeline Timeline(Allocator);
		BuildTimeline(Timeline, {
			{ true,  2.0, 1 }, { true,  4.0, 2 }, { false,  6.0, 0 }, { false,  8.0, 0 }, // F0: Outer[2,8] with Inner[4,6]
			{ true, 12.0, 1 }, { false, 18.0, 0 },                                         // F1: Outer[12,18]
			{ true, 22.0, 1 }, { false, 35.0, 0 } });                                      // starts in the gap, ends in F2

		const TArray<const FEventTimeline*> Timelines = { &Timeline };
		const TArray<FFrameData> Frames = { { 0.0, 10.0 }, { 10.0, 20.0 }, { 30.0, 40.0 } }; // gap is [20, 30]

		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
		TestCommon::CreateFrameStatsAggregationByTimerIndex(Timelines, Frames, Result);

		const FAggregatedTimingStats* Outer = nullptr;
		const FAggregatedTimingStats* Inner = nullptr;
		for (const auto& KV : Result.GetMap())
		{
			if (KV.Key == 1) { Outer = &KV.Value; }
			else if (KV.Key == 2) { Inner = &KV.Value; }
		}

		CHECK_MESSAGE(TEXT("Outer timer present"), Outer != nullptr);
		if (Outer != nullptr)
		{
			// Inclusive per frame: F0=6, F1=6, F2=5 (30..35); counted once per frame it touches.
			CheckEqual(TEXT("Outer InstanceCount"), Outer->InstanceCount, 3);
			CheckNearlyEqual(TEXT("Outer TotalInclusiveTime"), Outer->TotalInclusiveTime, 17.0);
			CheckNearlyEqual(TEXT("Outer MinInclusiveTime"), Outer->MinInclusiveTime, 5.0);
			CheckNearlyEqual(TEXT("Outer MaxInclusiveTime"), Outer->MaxInclusiveTime, 6.0);
			// Exclusive per frame: F0=4 (6-2 Inner), F1=6, F2=5.
			CheckNearlyEqual(TEXT("Outer TotalExclusiveTime"), Outer->TotalExclusiveTime, 15.0);
			CheckNearlyEqual(TEXT("Outer MinExclusiveTime"), Outer->MinExclusiveTime, 4.0);
			CheckNearlyEqual(TEXT("Outer MaxExclusiveTime"), Outer->MaxExclusiveTime, 6.0);
			CheckNearlyEqual(TEXT("Outer AverageInclusiveTime"), Outer->AverageInclusiveTime, 17.0 / 3.0);
		}

		CHECK_MESSAGE(TEXT("Inner timer present"), Inner != nullptr);
		if (Inner != nullptr)
		{
			// Inner appears only in F0; absent from F1 and F2, so Min over frames is 0.
			CheckEqual(TEXT("Inner InstanceCount"), Inner->InstanceCount, 1);
			CheckNearlyEqual(TEXT("Inner TotalInclusiveTime"), Inner->TotalInclusiveTime, 2.0);
			CheckNearlyEqual(TEXT("Inner MinInclusiveTime"), Inner->MinInclusiveTime, 0.0);
			CheckNearlyEqual(TEXT("Inner MaxInclusiveTime"), Inner->MaxInclusiveTime, 2.0);
			CheckNearlyEqual(TEXT("Inner AverageInstanceCount"), Inner->AverageInstanceCount, 1.0 / 3.0);
		}

		RunAndCompare(TEXT("Scenario1"), Timelines, Frames, 0, false);
		RunAndCompare(TEXT("Scenario1:chunk1"), Timelines, Frames, 1, false); // one frame per chunk
		RunAndCompare(TEXT("Scenario1:nomedian"), Timelines, Frames, 0, true);
	}

	// Scenario 2: recursion (the same timer nested) within a single frame.
	{
		FSlabAllocator Allocator(2 << 20);
		FEventTimeline Timeline(Allocator);
		BuildTimeline(Timeline, {
			{ true, 10.0, 5 }, { true, 20.0, 5 }, { false, 30.0, 0 }, { false, 40.0, 0 } }); // Rec[10,40] with nested Rec[20,30]

		const TArray<const FEventTimeline*> Timelines = { &Timeline };
		const TArray<FFrameData> Frames = { { 0.0, 100.0 } };

		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
		TestCommon::CreateFrameStatsAggregationByTimerIndex(Timelines, Frames, Result);

		const FAggregatedTimingStats* Rec = nullptr;
		for (const auto& KV : Result.GetMap())
		{
			if (KV.Key == 5) { Rec = &KV.Value; }
		}
		CHECK_MESSAGE(TEXT("Recursive timer present"), Rec != nullptr);
		if (Rec != nullptr)
		{
			// Non-recursive inclusive = outer span [10,40] = 30 (inner suppressed). All 30 is self time. Count = 2.
			CheckEqual(TEXT("Rec InstanceCount"), Rec->InstanceCount, 2);
			CheckNearlyEqual(TEXT("Rec TotalInclusiveTime"), Rec->TotalInclusiveTime, 30.0);
			CheckNearlyEqual(TEXT("Rec TotalExclusiveTime"), Rec->TotalExclusiveTime, 30.0);
		}

		RunAndCompare(TEXT("Scenario2"), Timelines, Frames, 0, false);
	}

	// Scenario 3: the same timer on two timelines in the same frame must be summed before sampling.
	{
		FSlabAllocator AllocatorA(2 << 20);
		FSlabAllocator AllocatorB(2 << 20);
		FEventTimeline TimelineA(AllocatorA);
		FEventTimeline TimelineB(AllocatorB);
		BuildTimeline(TimelineA, { { true, 1.0, 7 }, { false, 4.0, 0 } }); // inclusive 3
		BuildTimeline(TimelineB, { { true, 2.0, 7 }, { false, 9.0, 0 } }); // inclusive 7

		const TArray<const FEventTimeline*> Timelines = { &TimelineA, &TimelineB };
		const TArray<FFrameData> Frames = { { 0.0, 10.0 } };

		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
		TestCommon::CreateFrameStatsAggregationByTimerIndex(Timelines, Frames, Result);

		const FAggregatedTimingStats* Shared = nullptr;
		for (const auto& KV : Result.GetMap())
		{
			if (KV.Key == 7) { Shared = &KV.Value; }
		}
		CHECK_MESSAGE(TEXT("Shared timer present"), Shared != nullptr);
		if (Shared != nullptr)
		{
			// Combined inclusive for the frame = 3 + 7 = 10; counted on each timeline -> 2.
			CheckEqual(TEXT("Shared InstanceCount"), Shared->InstanceCount, 2);
			CheckNearlyEqual(TEXT("Shared TotalInclusiveTime"), Shared->TotalInclusiveTime, 10.0);
			CheckNearlyEqual(TEXT("Shared MinInclusiveTime"), Shared->MinInclusiveTime, 10.0);
			CheckNearlyEqual(TEXT("Shared MaxInclusiveTime"), Shared->MaxInclusiveTime, 10.0);
		}

		RunAndCompare(TEXT("Scenario3"), Timelines, Frames, 0, false);
	}

	// Scenario 4: a single scope spanning several contiguous frames (including an empty middle frame, and
	// outlasting the final frame) must be counted once per frame it touches, with its time split at each
	// boundary. This pins the boundary-split semantics independently of the reference algorithm.
	{
		FSlabAllocator Allocator(2 << 20);
		FEventTimeline Timeline(Allocator);
		BuildTimeline(Timeline, { { true, 5.0, 9 }, { false, 55.0, 0 } }); // Span[5,55], no inner events

		const TArray<const FEventTimeline*> Timelines = { &Timeline };
		const TArray<FFrameData> Frames = { { 0.0, 10.0 }, { 10.0, 20.0 }, { 20.0, 30.0 } }; // contiguous; F1 empty; scope outlasts F2

		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
		TestCommon::CreateFrameStatsAggregationByTimerIndex(Timelines, Frames, Result);

		const FAggregatedTimingStats* Span = nullptr;
		for (const auto& KV : Result.GetMap())
		{
			if (KV.Key == 9) { Span = &KV.Value; }
		}
		CHECK_MESSAGE(TEXT("Span timer present"), Span != nullptr);
		if (Span != nullptr)
		{
			// One scope touched by 3 frames -> counted 3 times. Inclusive per frame: F0=5 (5..10),
			// F1=10 (full, no events of its own), F2=10 (20..30, leave clamped to the range end).
			CheckEqual(TEXT("Span InstanceCount"), Span->InstanceCount, 3);
			CheckNearlyEqual(TEXT("Span TotalInclusiveTime"), Span->TotalInclusiveTime, 25.0);
			CheckNearlyEqual(TEXT("Span MinInclusiveTime"), Span->MinInclusiveTime, 5.0);
			CheckNearlyEqual(TEXT("Span MaxInclusiveTime"), Span->MaxInclusiveTime, 10.0);
			CheckNearlyEqual(TEXT("Span TotalExclusiveTime"), Span->TotalExclusiveTime, 25.0);
			CheckNearlyEqual(TEXT("Span MinExclusiveTime"), Span->MinExclusiveTime, 5.0);
			CheckNearlyEqual(TEXT("Span MaxExclusiveTime"), Span->MaxExclusiveTime, 10.0);
		}

		RunAndCompare(TEXT("Scenario4"), Timelines, Frames, 0, false);
		RunAndCompare(TEXT("Scenario4:chunk1"), Timelines, Frames, 1, false); // splits the span across single-frame chunks
		RunAndCompare(TEXT("Scenario4:nomedian"), Timelines, Frames, 0, true);
	}

	// Scenario 5: degenerate inputs must not crash and must produce an empty result.
	{
		// No frames.
		{
			FSlabAllocator Allocator(2 << 20);
			FEventTimeline Timeline(Allocator);
			BuildTimeline(Timeline, { { true, 1.0, 1 }, { false, 2.0, 0 } });
			const TArray<const FEventTimeline*> Timelines = { &Timeline };
			const TArray<FFrameData> Frames;
			FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
			TestCommon::CreateFrameStatsAggregationByTimerIndex(Timelines, Frames, Result);
			CHECK_MESSAGE(TEXT("No frames -> empty result"), Result.GetMap().Num() == 0);
		}

		// A timeline with no events.
		{
			FSlabAllocator Allocator(2 << 20);
			FEventTimeline Timeline(Allocator);
			const TArray<const FEventTimeline*> Timelines = { &Timeline };
			const TArray<FFrameData> Frames = { { 0.0, 10.0 } };
			FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
			TestCommon::CreateFrameStatsAggregationByTimerIndex(Timelines, Frames, Result);
			CHECK_MESSAGE(TEXT("Empty timeline -> empty result"), Result.GetMap().Num() == 0);
		}

		// No timelines at all.
		{
			const TArray<const FEventTimeline*> Timelines;
			const TArray<FFrameData> Frames = { { 0.0, 10.0 } };
			FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
			TestCommon::CreateFrameStatsAggregationByTimerIndex(Timelines, Frames, Result);
			CHECK_MESSAGE(TEXT("No timelines -> empty result"), Result.GetMap().Num() == 0);
		}
	}
}

TEST_CASE_NAMED(
	FFrameStatsAggregationFuzzTest,
	TRACESERVICES_TEST_NAME("FrameStatsAggregationFuzz"),
	"[EditorContext][ProgramContext][EngineFilter]")
{
	using namespace TraceServices;
	using namespace FrameStatsAggregationTestHelpers;

	// Appends a random, well-nested sequence of begin/leave events at strictly increasing times.
	auto AppendRandomEvents = [](FRandomStream& Rng, FEventTimeline& Timeline, double& InOutTime, int32 NumBegins, uint32 NumTimers, int32 MaxDepth)
	{
		int32 BeginsLeft = NumBegins;
		int32 Depth = 0;
		while (BeginsLeft > 0 || Depth > 0)
		{
			InOutTime += 0.1 + Rng.GetFraction() * 1.0;

			bool bDoBegin;
			if (Depth == 0)
			{
				bDoBegin = true;
			}
			else if (BeginsLeft == 0 || Depth >= MaxDepth)
			{
				bDoBegin = false;
			}
			else
			{
				bDoBegin = Rng.GetFraction() < 0.5;
			}

			if (bDoBegin)
			{
				FTimingProfilerEvent Event;
				Event.TimerIndex = (uint32)Rng.RandRange(1, (int32)NumTimers);
				Timeline.AppendBeginEvent(InOutTime, Event);
				++Depth;
				--BeginsLeft;
			}
			else
			{
				Timeline.AppendEndEvent(InOutTime);
				--Depth;
			}
		}
	};

	for (int32 Seed = 1; Seed <= 8; ++Seed)
	{
		FRandomStream Rng(Seed);
		const uint32 NumTimers = (uint32)Rng.RandRange(2, 6); // small range => recursion (same timer nested) occurs
		const int32 NumTimelines = Rng.RandRange(1, 3);       // multiple timelines => cross-timeline combination

		TArray<TSharedPtr<FSlabAllocator>> Allocators;
		TArray<TSharedPtr<FEventTimeline>> OwnedTimelines;
		TArray<const FEventTimeline*> Timelines;
		double MaxTime = 0.0;
		for (int32 TimelineIndex = 0; TimelineIndex < NumTimelines; ++TimelineIndex)
		{
			TSharedPtr<FSlabAllocator> Allocator = MakeShared<FSlabAllocator>(2 << 20);
			TSharedPtr<FEventTimeline> Timeline = MakeShared<FEventTimeline>(*Allocator);
			double Time = 0.0;
			AppendRandomEvents(Rng, *Timeline, Time, Rng.RandRange(20, 120), NumTimers, 6);
			MaxTime = FMath::Max(MaxTime, Time);
			Allocators.Add(Allocator);
			OwnedTimelines.Add(Timeline);
			Timelines.Add(Timeline.Get());
		}

		// Build frames over [0, MaxTime] with occasional gaps between them.
		TArray<FFrameData> Frames;
		double FrameStart = 0.0;
		while (FrameStart < MaxTime && Frames.Num() < 30)
		{
			const double Length = 0.5 + Rng.GetFraction() * 3.0;
			const double FrameEnd = FMath::Min(FrameStart + Length, MaxTime);
			if (FrameEnd <= FrameStart)
			{
				break;
			}
			Frames.Add({ FrameStart, FrameEnd });
			const double Gap = (Rng.GetFraction() < 0.3) ? Rng.GetFraction() * 1.5 : 0.0;
			FrameStart = FrameEnd + Gap;
		}
		if (Frames.Num() == 0)
		{
			continue;
		}

		const FString Base = FString::Printf(TEXT("Seed%d"), Seed);
		RunAndCompare(*(Base + TEXT(":default")),     Timelines, Frames, 0, false); // median ON, single chunk
		RunAndCompare(*(Base + TEXT(":chunked")),     Timelines, Frames, 2, false); // median ON, forced multi-chunk
		RunAndCompare(*(Base + TEXT(":nomedian")),    Timelines, Frames, 0, true);  // no-median buffer path
		RunAndCompare(*(Base + TEXT(":nomedchunk")),  Timelines, Frames, 2, true);  // no-median + multi-chunk (buffer reuse)
	}
}

TEST_CASE_NAMED(
	FFrameStatsAggregationBoundaryTest,
	TRACESERVICES_TEST_NAME("FrameStatsAggregationBoundary"),
	"[EditorContext][ProgramContext][EngineFilter]")
{
	using namespace TraceServices;
	using namespace FrameStatsAggregationTestHelpers;

	auto CountOf = [](const FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats>& Result, uint32 Key) -> uint64
	{
		for (const auto& KV : Result.GetMap())
		{
			if (KV.Key == Key)
			{
				return KV.Value.InstanceCount;
			}
		}
		return TNumericLimits<uint64>::Max();
	};
	auto Run = [](const TArray<const FEventTimeline*>& Timelines, const TArray<FFrameData>& Frames, FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats>& Out)
	{
		TestCommon::CreateFrameStatsAggregationByTimerIndex(Timelines, Frames, Out);
	};

	const TArray<FFrameData> TwoFrames = { { 0.0, 10.0 }, { 10.0, 20.0 } }; // boundary at 10

	// A scope is counted once per frame where it has real presence; a boundary instant belongs to the
	// following frame. Each case is also validated against the independent half-open oracle.
	struct FBoundaryCase
	{
		const TCHAR* Name;
		TArray<FSynthEvent> Events;
		uint32 Timer;
		uint64 ExpectedCount;
	};
	const FBoundaryCase Cases[] =
	{
		{ TEXT("enter-on-boundary [10,15] -> frame 1 only"),    { { true, 10.0, 1 }, { false, 15.0, 0 } }, 1, 1 },
		{ TEXT("leave-on-boundary [5,10] -> frame 0 only"),     { { true,  5.0, 1 }, { false, 10.0, 0 } }, 1, 1 },
		{ TEXT("zero-duration on boundary [10,10] -> frame 1"), { { true, 10.0, 1 }, { false, 10.0, 0 } }, 1, 1 },
		{ TEXT("spanning [5,15] -> both frames"),               { { true,  5.0, 1 }, { false, 15.0, 0 } }, 1, 2 },
	};
	for (const FBoundaryCase& Case : Cases)
	{
		FSlabAllocator Allocator(2 << 20);
		FEventTimeline Timeline(Allocator);
		BuildTimeline(Timeline, Case.Events);
		const TArray<const FEventTimeline*> Timelines = { &Timeline };
		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
		Run(Timelines, TwoFrames, Result);
		CheckEqual(Case.Name, CountOf(Result, Case.Timer), Case.ExpectedCount);
		RunHalfOpenCountCheck(Case.Name, Timelines, TwoFrames);
	}

	// Frame-aligned sequence: timer 1 fills frame 0 and leaves on the boundary (frame 0 only); timer 2
	// enters on the boundary and fills frame 1 (frame 1 only). Each counts once -- no boundary phantom.
	{
		FSlabAllocator Allocator(2 << 20);
		FEventTimeline Timeline(Allocator);
		// (Times start at 1, not 0: a scope beginning at exactly 0.0 hits a -0.0 sign-bit edge in the
		// timeline enumerator -- unrelated to aggregation. Frame boundaries may still be 0.)
		BuildTimeline(Timeline, { { true, 1.0, 1 }, { false, 10.0, 0 }, { true, 10.0, 2 }, { false, 20.0, 0 } });
		const TArray<const FEventTimeline*> Timelines = { &Timeline };
		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
		Run(Timelines, TwoFrames, Result);
		CheckEqual(TEXT("frame-aligned timer 1 -> 1"), CountOf(Result, 1), 1);
		CheckEqual(TEXT("frame-aligned timer 2 -> 1"), CountOf(Result, 2), 1);
		RunHalfOpenCountCheck(TEXT("frame-aligned"), Timelines, TwoFrames);
	}

	// A scope that exactly fills an inter-frame gap (and leaves on the next frame's start) has no presence
	// in any frame, so it is counted zero times.
	{
		FSlabAllocator Allocator(2 << 20);
		FEventTimeline Timeline(Allocator);
		BuildTimeline(Timeline, { { true, 3.0, 1 }, { false, 4.0, 0 } });
		const TArray<const FEventTimeline*> Timelines = { &Timeline };
		const TArray<FFrameData> GapFrames = { { 0.0, 1.0 }, { 1.0, 3.0 }, { 4.0, 8.0 } }; // gap is [3,4]
		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
		Run(Timelines, GapFrames, Result);
		CheckEqual(TEXT("gap-filling scope -> 0"), CountOf(Result, 1), 0);
		RunHalfOpenCountCheck(TEXT("gap-filling"), Timelines, GapFrames);
	}

	// Boundary fuzz: integer event times and integer frame boundaries make events land exactly on frame
	// boundaries frequently; the single pass must match the half-open oracle for every timer.
	{
		auto AppendIntEvents = [](FRandomStream& Rng, FEventTimeline& Timeline, double& InOutTime, int32 NumBegins, uint32 NumTimers, int32 MaxDepth)
		{
			int32 BeginsLeft = NumBegins;
			int32 Depth = 0;
			while (BeginsLeft > 0 || Depth > 0)
			{
				InOutTime += (double)Rng.RandRange(0, 2); // integer (incl. 0 => simultaneous) steps
				bool bDoBegin;
				if (Depth == 0)
				{
					bDoBegin = true;
				}
				else if (BeginsLeft == 0 || Depth >= MaxDepth)
				{
					bDoBegin = false;
				}
				else
				{
					bDoBegin = Rng.GetFraction() < 0.5;
				}
				if (bDoBegin)
				{
					FTimingProfilerEvent Event;
					Event.TimerIndex = (uint32)Rng.RandRange(1, (int32)NumTimers);
					Timeline.AppendBeginEvent(InOutTime, Event);
					++Depth;
					--BeginsLeft;
				}
				else
				{
					Timeline.AppendEndEvent(InOutTime);
					--Depth;
				}
			}
		};

		for (int32 Seed = 1; Seed <= 16; ++Seed)
		{
			FRandomStream Rng(Seed);
			const uint32 NumTimers = (uint32)Rng.RandRange(2, 5);
			const int32 NumTimelines = Rng.RandRange(1, 2);

			TArray<TSharedPtr<FSlabAllocator>> Allocators;
			TArray<TSharedPtr<FEventTimeline>> OwnedTimelines;
			TArray<const FEventTimeline*> Timelines;
			double MaxTime = 0.0;
			for (int32 TimelineIndex = 0; TimelineIndex < NumTimelines; ++TimelineIndex)
			{
				TSharedPtr<FSlabAllocator> Allocator = MakeShared<FSlabAllocator>(2 << 20);
				TSharedPtr<FEventTimeline> Timeline = MakeShared<FEventTimeline>(*Allocator);
				double Time = 1.0; // start > 0: a scope beginning at exactly 0.0 hits a -0.0 sign-bit edge in the enumerator
				AppendIntEvents(Rng, *Timeline, Time, Rng.RandRange(10, 60), NumTimers, 5);
				MaxTime = FMath::Max(MaxTime, Time);
				Allocators.Add(Allocator);
				OwnedTimelines.Add(Timeline);
				Timelines.Add(Timeline.Get());
			}

			TArray<FFrameData> Frames;
			double FrameStart = 0.0;
			while (FrameStart < MaxTime && Frames.Num() < 40)
			{
				const double FrameEnd = FMath::Min(FrameStart + (double)Rng.RandRange(1, 3), MaxTime);
				if (FrameEnd <= FrameStart)
				{
					break;
				}
				Frames.Add({ FrameStart, FrameEnd });
				FrameStart = FrameEnd + (Rng.GetFraction() < 0.25 ? (double)Rng.RandRange(1, 2) : 0.0);
			}
			if (Frames.Num() == 0)
			{
				continue;
			}
			RunHalfOpenCountCheck(*FString::Printf(TEXT("BoundaryFuzzSeed%d"), Seed), Timelines, Frames);
		}
	}
}

} // namespace UE::Insights::Tests

#endif // WITH_TESTS
