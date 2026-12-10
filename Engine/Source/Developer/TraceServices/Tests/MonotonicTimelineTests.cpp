// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"
#include "Model/MonotonicTimeline.h"
#include "Tests/TestHarnessAdapter.h"
#include "Tests/TraceServicesTestNames.h"
#include "TraceServices/Containers/SlabAllocator.h"
#include "TraceServices/Model/TimingProfiler.h"

namespace UE::Insights::Tests
{

TEST_CASE_NAMED(
	FMonotonicTimelinePageGapTest,
	TRACESERVICES_TEST_NAME("MonotonicTimelinePageGap"),
	"[EditorContext][ProgramContext][EngineFilter]")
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
	CHECK_MESSAGE(TEXT("An interval that starts between two pages reports the outer scope open at its start"), Across.Begins.FindRef(OuterTimer) == 1);
	CHECK_MESSAGE(TEXT("An interval that starts between two pages reports the middle scope open at its start"), Across.Begins.FindRef(MidTimer) == 1);
	CHECK_MESSAGE(TEXT("An interval that starts between two pages reports each scope that begins inside it"), Across.Begins.FindRef(WorkTimer) == 10);
	CHECK_MESSAGE(TEXT("An interval that starts between two pages ends what it begins"), Across.MinDepth >= 0 && Across.Depth == 0);

	const FReported Inside = Enumerate(InGap, InGap + 0.25 * (GapEnd - GapStart));
	CHECK_MESSAGE(TEXT("An interval inside the gap between two pages reports the scopes open across it"), Inside.Begins.FindRef(OuterTimer) + Inside.Begins.FindRef(MidTimer) == 2);
	CHECK_MESSAGE(TEXT("An interval inside the gap between two pages reports no scope that begins after it"), Inside.Begins.FindRef(WorkTimer) == 0);
	CHECK_MESSAGE(TEXT("An interval inside the gap between two pages ends what it begins"), Inside.MinDepth >= 0 && Inside.Depth == 0);
}

} // namespace UE::Insights::Tests

#endif // WITH_TESTS
