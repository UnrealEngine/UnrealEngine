// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "Common/PagedArray.h"
#include "Common/SymbolHelper.h"
#include "Common/TimelineStatistics.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "Model/MonotonicTimeline.h"

#include "TraceServices/Common/CancellationToken.h"
#include "TraceServices/Containers/SlabAllocator.h"
#include "TraceServices/Model/TimingProfiler.h"

namespace UE::Insights::Automation
{

FString GetTraceServicesUnitTestBaseName()
{
	return FString(TEXT("UnrealInsights.UnitTest.TraceServices."));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPagedArrayFilteringTest, GetTraceServicesUnitTestBaseName() + TEXT("PagedArrayFiltering"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool operator!=(const FInt32Interval& lhs, const FInt32Interval& rhs)
{
	return lhs.Min != rhs.Min || lhs.Max != rhs.Max;
}

bool FPagedArrayFilteringTest::RunTest(const FString& Parameters)
{
	using namespace TraceServices;

	TArray<int32> Integers{ 0,1,2,3,4,5,6,7,8,9,10 };
	TArray<int32> Integer{ 1 };

	//first element >= Value
	TestEqual(TEXT("First index of element found in range"), Algo::LowerBound(Integers, 4), 4);
	TestEqual(TEXT("First index of element not in range"), Algo::LowerBound(Integers, 100), 11);
	//first element > Value
	TestEqual(TEXT("Upper bound value found in range"), Algo::UpperBound(Integers, 4), 5);
	TestEqual(TEXT("Upper bound value not found in range"), Algo::UpperBound(Integers, 100), 11);

	TestEqual(TEXT("Upper bound value found in single-item range"), Algo::UpperBound(Integer, 10), 1);

	FSlabAllocator alloc(32 << 20);
	int32 PageSize = 4;

	struct FTimeRegion
	{
		double BeginTime;
		double EndTime;
	};

	TPagedArray<FTimeRegion> EmptyLane(alloc, PageSize);

	TPagedArray<FTimeRegion> OneItemLane(alloc, PageSize);
	OneItemLane.EmplaceBack(FTimeRegion{ 1.0, 2.0 });

	TPagedArray<FTimeRegion> TestLane(alloc, PageSize);
	TestLane.EmplaceBack(FTimeRegion{ 1.0, 2.0 });
	TestLane.EmplaceBack(FTimeRegion{ 3.0, 4.0 });
	TestLane.EmplaceBack(FTimeRegion{ 5.0, 6.0 });
	TestLane.EmplaceBack(FTimeRegion{ 7.0, 8.0 });
	TestLane.EmplaceBack(FTimeRegion{ 9.0, 10.0 });
	TestLane.EmplaceBack(FTimeRegion{ 11.0, 12.0 });
	TestLane.EmplaceBack(FTimeRegion{ 13.0, 14.0 });

	FInt32Interval Result;
	auto BeginProj = [](const FTimeRegion& r) { return r.BeginTime; };
	auto EndProj = [](const FTimeRegion& r) { return r.EndTime; };

	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(EmptyLane, -10.0, 0.0, BeginProj, EndProj);
	TestEqual(TEXT("No overlaps for empty range"), Result, FInt32Interval{ -1,-1 });

	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(OneItemLane, -10.0, 10.0, BeginProj, EndProj);
	TestEqual(TEXT("Overlap is interval is larger than element-range"), Result, { 0,0 });

	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(TestLane, -10.0, 0.0, BeginProj, EndProj);
	TestEqual(TEXT("No overlaps for interval before element-range"), Result, { -1,-1 });

	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(TestLane, 100.0, 200.0, BeginProj, EndProj);
	TestEqual(TEXT("No overlaps for interval after element-range"), Result, { -1,-1 });

	//partially overlapping begin
	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(TestLane, 0, 5, BeginProj, EndProj);
	TestEqual(TEXT("Overlaps for interval earlier to inside element-range"), Result, { 0,2 });

	// full inside
	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(TestLane, 4, 8, BeginProj, EndProj);
	TestEqual(TEXT("Overlaps for interval inside element-range"), Result, { 2,3 });

	//partially overlapping end
	Result = GetElementRangeOverlappingGivenRange<FTimeRegion>(TestLane, 11.3, 100, BeginProj, EndProj);
	TestEqual(TEXT("Overlaps for interval inside to after element-range"), Result, { 5,6 });

	return !HasAnyErrors();
}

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

	// The synthetic tests use the timer index directly as the aggregation bucket key.
	struct FTimerIndexBucketMapper
	{
		uint32 operator()(const FTimingProfilerEvent& Event) const { return Event.TimerIndex; }
	};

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
		FAutomationTestBase& Test,
		const TCHAR* Label,
		const TArray<const FEventTimeline*>& Timelines,
		const TArray<FFrameData>& Frames,
		int32 MaxFramesPerChunk,
		bool bSkipMedian)
	{
		const int32 FramesNum = Frames.Num();

		FTimerIndexBucketMapper BucketMapper;
		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> NewResult;
		FTimelineStatistics::CreateFrameStatsAggregation(
			Timelines, BucketMapper, Frames, TSharedPtr<FCancellationToken>(), NewResult, 0.75, MaxFramesPerChunk, bSkipMedian);

		const TMap<uint32, FReferenceStats> Reference = ReferenceAggregate(Timelines, Frames);

		auto CheckNearly = [&Test, Label](uint32 Key, const TCHAR* Field, double NewValue, double RefValue)
		{
			const double Tolerance = 1.e-6 * FMath::Max(1.0, FMath::Max(FMath::Abs(NewValue), FMath::Abs(RefValue)));
			if (FMath::Abs(NewValue - RefValue) > Tolerance)
			{
				Test.AddError(FString::Printf(TEXT("[%s] timer %u %s mismatch: new=%.12g ref=%.12g"), Label, Key, Field, NewValue, RefValue));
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
				Test.AddError(FString::Printf(TEXT("[%s] timer %u present in new result but not in reference"), Label, Key));
				continue;
			}

			if (Stats.InstanceCount != Ref->InstanceCount)
			{
				Test.AddError(FString::Printf(TEXT("[%s] timer %u InstanceCount mismatch: new=%llu ref=%llu"), Label, Key, Stats.InstanceCount, Ref->InstanceCount));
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
					Test.AddError(FString::Printf(TEXT("[%s] timer %u MedianInclusiveTime %.12g outside [%.12g, %.12g]"), Label, Key, Stats.MedianInclusiveTime, Stats.MinInclusiveTime, Stats.MaxInclusiveTime));
				}
			}
		}

		if (NewCount != Reference.Num())
		{
			Test.AddError(FString::Printf(TEXT("[%s] timer count mismatch: new=%d ref=%d"), Label, NewCount, Reference.Num()));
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
		FAutomationTestBase& Test,
		const TCHAR* Label,
		const TArray<const FEventTimeline*>& Timelines,
		const TArray<FFrameData>& Frames)
	{
		FTimerIndexBucketMapper BucketMapper;
		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> NewResult;
		FTimelineStatistics::CreateFrameStatsAggregation(
			Timelines, BucketMapper, Frames, TSharedPtr<FCancellationToken>(), NewResult, 0.75);

		const TMap<uint32, uint64> Expected = HalfOpenInstanceCounts(Timelines, Frames);
		for (const auto& KV : NewResult.GetMap())
		{
			const uint64 ExpectedCount = Expected.FindRef(KV.Key);
			if (KV.Value.InstanceCount != ExpectedCount)
			{
				Test.AddError(FString::Printf(TEXT("[%s] timer %u InstanceCount new=%llu expected(half-open)=%llu"),
					Label, KV.Key, KV.Value.InstanceCount, ExpectedCount));
			}
		}
	}
} // namespace FrameStatsAggregationTestHelpers

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFrameStatsAggregationTest, GetTraceServicesUnitTestBaseName() + TEXT("FrameStatsAggregation"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FFrameStatsAggregationTest::RunTest(const FString& Parameters)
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

		FTimerIndexBucketMapper BucketMapper;
		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
		FTimelineStatistics::CreateFrameStatsAggregation(Timelines, BucketMapper, Frames, TSharedPtr<FCancellationToken>(), Result, 0.75);

		const FAggregatedTimingStats* Outer = nullptr;
		const FAggregatedTimingStats* Inner = nullptr;
		for (const auto& KV : Result.GetMap())
		{
			if (KV.Key == 1) { Outer = &KV.Value; }
			else if (KV.Key == 2) { Inner = &KV.Value; }
		}

		TestNotNull(TEXT("Outer timer present"), Outer);
		if (Outer != nullptr)
		{
			// Inclusive per frame: F0=6, F1=6, F2=5 (30..35); counted once per frame it touches.
			TestEqual(TEXT("Outer InstanceCount"), Outer->InstanceCount, (uint64)3);
			TestEqual(TEXT("Outer TotalInclusiveTime"), Outer->TotalInclusiveTime, 17.0, 1.e-9);
			TestEqual(TEXT("Outer MinInclusiveTime"), Outer->MinInclusiveTime, 5.0, 1.e-9);
			TestEqual(TEXT("Outer MaxInclusiveTime"), Outer->MaxInclusiveTime, 6.0, 1.e-9);
			// Exclusive per frame: F0=4 (6-2 Inner), F1=6, F2=5.
			TestEqual(TEXT("Outer TotalExclusiveTime"), Outer->TotalExclusiveTime, 15.0, 1.e-9);
			TestEqual(TEXT("Outer MinExclusiveTime"), Outer->MinExclusiveTime, 4.0, 1.e-9);
			TestEqual(TEXT("Outer MaxExclusiveTime"), Outer->MaxExclusiveTime, 6.0, 1.e-9);
			TestEqual(TEXT("Outer AverageInclusiveTime"), Outer->AverageInclusiveTime, 17.0 / 3.0, 1.e-9);
		}

		TestNotNull(TEXT("Inner timer present"), Inner);
		if (Inner != nullptr)
		{
			// Inner appears only in F0; absent from F1 and F2, so Min over frames is 0.
			TestEqual(TEXT("Inner InstanceCount"), Inner->InstanceCount, (uint64)1);
			TestEqual(TEXT("Inner TotalInclusiveTime"), Inner->TotalInclusiveTime, 2.0, 1.e-9);
			TestEqual(TEXT("Inner MinInclusiveTime"), Inner->MinInclusiveTime, 0.0, 1.e-9);
			TestEqual(TEXT("Inner MaxInclusiveTime"), Inner->MaxInclusiveTime, 2.0, 1.e-9);
			TestEqual(TEXT("Inner AverageInstanceCount"), Inner->AverageInstanceCount, 1.0 / 3.0, 1.e-9);
		}

		RunAndCompare(*this, TEXT("Scenario1"), Timelines, Frames, 0, false);
		RunAndCompare(*this, TEXT("Scenario1:chunk1"), Timelines, Frames, 1, false); // one frame per chunk
		RunAndCompare(*this, TEXT("Scenario1:nomedian"), Timelines, Frames, 0, true);
	}

	// Scenario 2: recursion (the same timer nested) within a single frame.
	{
		FSlabAllocator Allocator(2 << 20);
		FEventTimeline Timeline(Allocator);
		BuildTimeline(Timeline, {
			{ true, 10.0, 5 }, { true, 20.0, 5 }, { false, 30.0, 0 }, { false, 40.0, 0 } }); // Rec[10,40] with nested Rec[20,30]

		const TArray<const FEventTimeline*> Timelines = { &Timeline };
		const TArray<FFrameData> Frames = { { 0.0, 100.0 } };

		FTimerIndexBucketMapper BucketMapper;
		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
		FTimelineStatistics::CreateFrameStatsAggregation(Timelines, BucketMapper, Frames, TSharedPtr<FCancellationToken>(), Result, 0.75);

		const FAggregatedTimingStats* Rec = nullptr;
		for (const auto& KV : Result.GetMap())
		{
			if (KV.Key == 5) { Rec = &KV.Value; }
		}
		TestNotNull(TEXT("Recursive timer present"), Rec);
		if (Rec != nullptr)
		{
			// Non-recursive inclusive = outer span [10,40] = 30 (inner suppressed). All 30 is self time. Count = 2.
			TestEqual(TEXT("Rec InstanceCount"), Rec->InstanceCount, (uint64)2);
			TestEqual(TEXT("Rec TotalInclusiveTime"), Rec->TotalInclusiveTime, 30.0, 1.e-9);
			TestEqual(TEXT("Rec TotalExclusiveTime"), Rec->TotalExclusiveTime, 30.0, 1.e-9);
		}

		RunAndCompare(*this, TEXT("Scenario2"), Timelines, Frames, 0, false);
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

		FTimerIndexBucketMapper BucketMapper;
		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
		FTimelineStatistics::CreateFrameStatsAggregation(Timelines, BucketMapper, Frames, TSharedPtr<FCancellationToken>(), Result, 0.75);

		const FAggregatedTimingStats* Shared = nullptr;
		for (const auto& KV : Result.GetMap())
		{
			if (KV.Key == 7) { Shared = &KV.Value; }
		}
		TestNotNull(TEXT("Shared timer present"), Shared);
		if (Shared != nullptr)
		{
			// Combined inclusive for the frame = 3 + 7 = 10; counted on each timeline -> 2.
			TestEqual(TEXT("Shared InstanceCount"), Shared->InstanceCount, (uint64)2);
			TestEqual(TEXT("Shared TotalInclusiveTime"), Shared->TotalInclusiveTime, 10.0, 1.e-9);
			TestEqual(TEXT("Shared MinInclusiveTime"), Shared->MinInclusiveTime, 10.0, 1.e-9);
			TestEqual(TEXT("Shared MaxInclusiveTime"), Shared->MaxInclusiveTime, 10.0, 1.e-9);
		}

		RunAndCompare(*this, TEXT("Scenario3"), Timelines, Frames, 0, false);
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

		FTimerIndexBucketMapper BucketMapper;
		FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
		FTimelineStatistics::CreateFrameStatsAggregation(Timelines, BucketMapper, Frames, TSharedPtr<FCancellationToken>(), Result, 0.75);

		const FAggregatedTimingStats* Span = nullptr;
		for (const auto& KV : Result.GetMap())
		{
			if (KV.Key == 9) { Span = &KV.Value; }
		}
		TestNotNull(TEXT("Span timer present"), Span);
		if (Span != nullptr)
		{
			// One scope touched by 3 frames -> counted 3 times. Inclusive per frame: F0=5 (5..10),
			// F1=10 (full, no events of its own), F2=10 (20..30, leave clamped to the range end).
			TestEqual(TEXT("Span InstanceCount"), Span->InstanceCount, (uint64)3);
			TestEqual(TEXT("Span TotalInclusiveTime"), Span->TotalInclusiveTime, 25.0, 1.e-9);
			TestEqual(TEXT("Span MinInclusiveTime"), Span->MinInclusiveTime, 5.0, 1.e-9);
			TestEqual(TEXT("Span MaxInclusiveTime"), Span->MaxInclusiveTime, 10.0, 1.e-9);
			TestEqual(TEXT("Span TotalExclusiveTime"), Span->TotalExclusiveTime, 25.0, 1.e-9);
			TestEqual(TEXT("Span MinExclusiveTime"), Span->MinExclusiveTime, 5.0, 1.e-9);
			TestEqual(TEXT("Span MaxExclusiveTime"), Span->MaxExclusiveTime, 10.0, 1.e-9);
		}

		RunAndCompare(*this, TEXT("Scenario4"), Timelines, Frames, 0, false);
		RunAndCompare(*this, TEXT("Scenario4:chunk1"), Timelines, Frames, 1, false); // splits the span across single-frame chunks
		RunAndCompare(*this, TEXT("Scenario4:nomedian"), Timelines, Frames, 0, true);
	}

	// Scenario 5: degenerate inputs must not crash and must produce an empty result.
	{
		FTimerIndexBucketMapper BucketMapper;

		// No frames.
		{
			FSlabAllocator Allocator(2 << 20);
			FEventTimeline Timeline(Allocator);
			BuildTimeline(Timeline, { { true, 1.0, 1 }, { false, 2.0, 0 } });
			const TArray<const FEventTimeline*> Timelines = { &Timeline };
			const TArray<FFrameData> Frames;
			FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
			FTimelineStatistics::CreateFrameStatsAggregation(Timelines, BucketMapper, Frames, TSharedPtr<FCancellationToken>(), Result, 0.75);
			TestTrue(TEXT("No frames -> empty result"), Result.GetMap().Num() == 0);
		}

		// A timeline with no events.
		{
			FSlabAllocator Allocator(2 << 20);
			FEventTimeline Timeline(Allocator);
			const TArray<const FEventTimeline*> Timelines = { &Timeline };
			const TArray<FFrameData> Frames = { { 0.0, 10.0 } };
			FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
			FTimelineStatistics::CreateFrameStatsAggregation(Timelines, BucketMapper, Frames, TSharedPtr<FCancellationToken>(), Result, 0.75);
			TestTrue(TEXT("Empty timeline -> empty result"), Result.GetMap().Num() == 0);
		}

		// No timelines at all.
		{
			const TArray<const FEventTimeline*> Timelines;
			const TArray<FFrameData> Frames = { { 0.0, 10.0 } };
			FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats> Result;
			FTimelineStatistics::CreateFrameStatsAggregation(Timelines, BucketMapper, Frames, TSharedPtr<FCancellationToken>(), Result, 0.75);
			TestTrue(TEXT("No timelines -> empty result"), Result.GetMap().Num() == 0);
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFrameStatsAggregationFuzzTest, GetTraceServicesUnitTestBaseName() + TEXT("FrameStatsAggregationFuzz"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FFrameStatsAggregationFuzzTest::RunTest(const FString& Parameters)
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
		RunAndCompare(*this, *(Base + TEXT(":default")),     Timelines, Frames, 0, false); // median ON, single chunk
		RunAndCompare(*this, *(Base + TEXT(":chunked")),     Timelines, Frames, 2, false); // median ON, forced multi-chunk
		RunAndCompare(*this, *(Base + TEXT(":nomedian")),    Timelines, Frames, 0, true);  // no-median buffer path
		RunAndCompare(*this, *(Base + TEXT(":nomedchunk")),  Timelines, Frames, 2, true);  // no-median + multi-chunk (buffer reuse)
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFrameStatsAggregationBoundaryTest, GetTraceServicesUnitTestBaseName() + TEXT("FrameStatsAggregationBoundary"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FFrameStatsAggregationBoundaryTest::RunTest(const FString& Parameters)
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
		FTimerIndexBucketMapper BucketMapper;
		FTimelineStatistics::CreateFrameStatsAggregation(Timelines, BucketMapper, Frames, TSharedPtr<FCancellationToken>(), Out, 0.75);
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
		TestEqual(Case.Name, CountOf(Result, Case.Timer), Case.ExpectedCount);
		RunHalfOpenCountCheck(*this, Case.Name, Timelines, TwoFrames);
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
		TestEqual(TEXT("frame-aligned timer 1 -> 1"), CountOf(Result, 1), (uint64)1);
		TestEqual(TEXT("frame-aligned timer 2 -> 1"), CountOf(Result, 2), (uint64)1);
		RunHalfOpenCountCheck(*this, TEXT("frame-aligned"), Timelines, TwoFrames);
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
		TestEqual(TEXT("gap-filling scope -> 0"), CountOf(Result, 1), (uint64)0);
		RunHalfOpenCountCheck(*this, TEXT("gap-filling"), Timelines, GapFrames);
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
			RunHalfOpenCountCheck(*this, *FString::Printf(TEXT("BoundaryFuzzSeed%d"), Seed), Timelines, Frames);
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSymbolBuildIdMatchTest, GetTraceServicesUnitTestBaseName() + TEXT("SymbolBuildIdMatch"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FSymbolBuildIdMatchTest::RunTest(const FString& Parameters)
{
	using namespace TraceServices;

	TArray<uint8> BuildId20;
	TArray<uint8> OtherBuildId20;
	TArray<uint8> BuildId32;
	for (uint8 Index = 0; Index < 32; ++Index)
	{
		BuildId32.Add(static_cast<uint8>(Index + 1));
	}
	BuildId20.Append(BuildId32.GetData(), 20);
	OtherBuildId20 = BuildId20;
	OtherBuildId20[19] ^= 0xFF;

	TArray<uint8> BuildId16(BuildId20.GetData(), 16);
	TArray<uint8> OtherBuildId16(OtherBuildId20.GetData(), 16);
	OtherBuildId16[0] ^= 0xFF;

	TArray<uint8> PaddedImageId16 = BuildId16;
	PaddedImageId16.AddZeroed(4);
	TArray<uint8> NotPaddedImageId16 = BuildId16;
	NotPaddedImageId16.Append({ 1, 0, 0, 0 });

	TestTrue(TEXT("Same 20 byte build id matches"), FSymbolHelper::MatchBuildId(BuildId20, BuildId20));
	TestFalse(TEXT("Different 20 byte build id does not match"), FSymbolHelper::MatchBuildId(BuildId20, OtherBuildId20));
	TestTrue(TEXT("Same 16 byte build id matches"), FSymbolHelper::MatchBuildId(BuildId16, BuildId16));
	TestFalse(TEXT("Different 16 byte build id does not match"), FSymbolHelper::MatchBuildId(BuildId16, OtherBuildId16));
	TestTrue(TEXT("16 byte build id matches a zero padded 20 byte image id"), FSymbolHelper::MatchBuildId(PaddedImageId16, BuildId16));
	TestFalse(TEXT("Different 16 byte build id does not match a zero padded 20 byte image id"), FSymbolHelper::MatchBuildId(PaddedImageId16, OtherBuildId16));
	TestFalse(TEXT("16 byte build id does not match a 20 byte image id with a non zero tail"), FSymbolHelper::MatchBuildId(NotPaddedImageId16, BuildId16));
	TestTrue(TEXT("32 byte build id matches the 20 byte image id it was truncated to"), FSymbolHelper::MatchBuildId(BuildId20, BuildId32));
	TestFalse(TEXT("32 byte build id does not match a different 20 byte image id"), FSymbolHelper::MatchBuildId(OtherBuildId20, BuildId32));
	TestTrue(TEXT("Missing build id is accepted"), FSymbolHelper::MatchBuildId(BuildId20, TConstArrayView<uint8>()));

	TArray<uint8> ZeroImageId20;
	ZeroImageId20.AddZeroed(20);
	TestTrue(TEXT("Unknown all zero image id is accepted"), FSymbolHelper::MatchBuildId(ZeroImageId20, BuildId20));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonotonicTimelinePageGapTest, GetTraceServicesUnitTestBaseName() + TEXT("MonotonicTimelinePageGap"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FMonotonicTimelinePageGapTest::RunTest(const FString& Parameters)
{
	using namespace TraceServices;
	using FEventTimeline = TMonotonicTimeline<FTimingProfilerEvent>;

	constexpr uint32 OuterTimer = 1;
	constexpr uint32 MidTimer = 2;
	constexpr uint32 WorkTimer = 3;
	constexpr int32 FirstWorkOnSecondPage = FMonotonicTimelineDefaultSettings::ScopeEntriesPageSize / 2 - 1;
	constexpr int32 NumWork = FirstWorkOnSecondPage + 100;
	const auto WorkStart = [](int32 InIndex) { return 1.0 + InIndex * 0.001; };

	FSlabAllocator Allocator(32 << 20);
	FEventTimeline Timeline(Allocator);
	FTimingProfilerEvent Event;
	Event.TimerIndex = OuterTimer;
	Timeline.AppendBeginEvent(0.0001, Event);
	Event.TimerIndex = MidTimer;
	Timeline.AppendBeginEvent(0.0002, Event);
	Event.TimerIndex = WorkTimer;
	for (int32 Index = 0; Index < NumWork; ++Index)
	{
		Timeline.AppendBeginEvent(WorkStart(Index), Event);
		Timeline.AppendEndEvent(WorkStart(Index) + 0.0005);
	}
	Timeline.AppendEndEvent(WorkStart(NumWork));
	Timeline.AppendEndEvent(WorkStart(NumWork) + 0.001);

	const double GapStart = WorkStart(FirstWorkOnSecondPage - 1) + 0.0005;
	const double GapEnd = WorkStart(FirstWorkOnSecondPage);
	const double InGap = 0.5 * (GapStart + GapEnd);

	struct FReported
	{
		TMap<uint32, int32> Begins;
		int32 Depth = 0;
		int32 MinDepth = 0;
	};
	const auto Enumerate = [&Timeline](double InStart, double InEnd)
	{
		FReported Reported;
		Timeline.EnumerateEvents(InStart, InEnd, [&Reported](bool bInBegin, double, const FTimingProfilerEvent& InEvent)
		{
			if (bInBegin)
			{
				++Reported.Begins.FindOrAdd(InEvent.TimerIndex);
				++Reported.Depth;
			}
			else
			{
				--Reported.Depth;
				Reported.MinDepth = FMath::Min(Reported.MinDepth, Reported.Depth);
			}
			return EEventEnumerate::Continue;
		});
		return Reported;
	};

	const FReported Across = Enumerate(InGap, WorkStart(FirstWorkOnSecondPage + 9) + 0.0001);
	TestEqual(TEXT("An interval that starts between two pages reports the outer scope open at its start"), Across.Begins.FindRef(OuterTimer), 1);
	TestEqual(TEXT("An interval that starts between two pages reports the middle scope open at its start"), Across.Begins.FindRef(MidTimer), 1);
	TestEqual(TEXT("An interval that starts between two pages reports each scope that begins inside it"), Across.Begins.FindRef(WorkTimer), 10);
	TestTrue(TEXT("An interval that starts between two pages ends what it begins"), Across.MinDepth >= 0 && Across.Depth == 0);

	const FReported Inside = Enumerate(InGap, InGap + 0.25 * (GapEnd - GapStart));
	TestEqual(TEXT("An interval inside the gap between two pages reports the scopes open across it"), Inside.Begins.FindRef(OuterTimer) + Inside.Begins.FindRef(MidTimer), 2);
	TestEqual(TEXT("An interval inside the gap between two pages reports no scope that begins after it"), Inside.Begins.FindRef(WorkTimer), 0);
	TestTrue(TEXT("An interval inside the gap between two pages ends what it begins"), Inside.MinDepth >= 0 && Inside.Depth == 0);

	return !HasAnyErrors();
}

} // namespace UE::Insights::Automation
