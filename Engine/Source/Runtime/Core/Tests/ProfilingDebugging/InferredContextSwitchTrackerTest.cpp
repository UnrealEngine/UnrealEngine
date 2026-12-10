// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS
#include "Containers/Array.h"
#include "ProfilingDebugging/InferredContextSwitchTracker.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::PlatformEvents::Tests
{

struct FInferredInterval
{
	uint64 Start;
	uint64 End;

	bool operator==(const FInferredInterval& Other) const
	{
		return Start == Other.Start && End == Other.End;
	}
};

struct FInferredTrackerHarness
{
	FInferredContextSwitchTracker Tracker;
	TArray<FInferredInterval> Emitted;

	FInferredTrackerHarness()
	{
		Tracker.GapThresholdTicks = 20;
		Tracker.MaxRunTicks = 2000;
	}

	FInferredContextSwitchTracker::EResult Event(uint64 Wall, uint64 Cpu)
	{
		return Tracker.OnEvent(Wall, Cpu, [this](uint64 Start, uint64 End)
		{
			Emitted.Add({ Start, End });
		});
	}

	void Close()
	{
		Tracker.Close([this](uint64 Start, uint64 End)
		{
			Emitted.Add({ Start, End });
		});
	}
};

} // namespace UE::PlatformEvents::Tests

TEST_CASE_NAMED(FInferredContextSwitchTrackerTest, "System::Core::ProfilingDebugging::InferredContextSwitchTracker", "[ApplicationContextMask][SmokeFilter]")
{
	using UE::PlatformEvents::FCoreIntervalClipper;
	using UE::PlatformEvents::FCoreIntervalHead;
	using UE::PlatformEvents::FindFreshCoreCut;
	using UE::PlatformEvents::FStaleRemainderPlacement;
	using UE::PlatformEvents::PlaceStaleRemainder;
	using EPlacement = FStaleRemainderPlacement::EKind;
	using UE::PlatformEvents::Tests::FInferredInterval;
	using UE::PlatformEvents::Tests::FInferredTrackerHarness;
	using EResult = UE::PlatformEvents::FInferredContextSwitchTracker::EResult;

	SECTION("The first event only opens an interval")
	{
		FInferredTrackerHarness Harness;
		CHECK(Harness.Event(1000, 500) == EResult::Started);
		CHECK(Harness.Emitted.IsEmpty());
		CHECK(Harness.Tracker.RunStart == 1000);
	}

	SECTION("Without gaps nothing is emitted until the interval reaches the maximum run length")
	{
		FInferredTrackerHarness Harness;
		Harness.Event(1000, 500);
		CHECK(Harness.Event(1500, 1000) == EResult::None);
		CHECK(Harness.Event(2999, 2499) == EResult::None);
		CHECK(Harness.Emitted.IsEmpty());

		CHECK(Harness.Event(3000, 2500) == EResult::Split);
		REQUIRE(Harness.Emitted.Num() == 1);
		CHECK(Harness.Emitted[0] == FInferredInterval{ 1000, 3000 });
		CHECK(Harness.Tracker.RunStart == 3000);
	}

	SECTION("A gap closes the interval after the segment CPU time and opens one at the event")
	{
		FInferredTrackerHarness Harness;
		Harness.Event(1000, 500);
		CHECK(Harness.Event(1100, 550) == EResult::Gap);
		REQUIRE(Harness.Emitted.Num() == 1);
		CHECK(Harness.Emitted[0] == FInferredInterval{ 1000, 1050 });
		CHECK(Harness.Tracker.RunStart == 1100);

		// 15 ticks off the CPU is under the threshold.
		CHECK(Harness.Event(1200, 635) == EResult::None);
		CHECK(Harness.Emitted.Num() == 1);
	}

	SECTION("CPU time is clamped to wall time")
	{
		FInferredTrackerHarness Harness;
		Harness.Event(1000, 500);
		CHECK(Harness.Event(1100, 620) == EResult::None);
		CHECK(Harness.Tracker.PrevCpu == 620);

		CHECK(Harness.Event(1200, 650) == EResult::Gap);
		REQUIRE(Harness.Emitted.Num() == 1);
		CHECK(Harness.Emitted[0] == FInferredInterval{ 1000, 1130 });
	}

	SECTION("Successive gaps produce successive intervals")
	{
		FInferredTrackerHarness Harness;
		Harness.Event(1000, 0);
		CHECK(Harness.Event(1100, 30) == EResult::Gap);
		CHECK(Harness.Event(1200, 60) == EResult::Gap);
		CHECK(Harness.Event(1300, 160) == EResult::None);
		CHECK(Harness.Event(1400, 200) == EResult::Gap);
		REQUIRE(Harness.Emitted.Num() == 3);
		CHECK(Harness.Emitted[0] == FInferredInterval{ 1000, 1030 });
		CHECK(Harness.Emitted[1] == FInferredInterval{ 1100, 1130 });
		CHECK(Harness.Emitted[2] == FInferredInterval{ 1200, 1340 });
	}

	SECTION("Zero-length intervals are never emitted")
	{
		FInferredTrackerHarness Harness;
		Harness.Event(1000, 0);
		CHECK(Harness.Event(1100, 0) == EResult::Gap);
		CHECK(Harness.Emitted.IsEmpty());
		CHECK(Harness.Tracker.RunStart == 1100);
	}

	SECTION("Closing emits the open interval up to the last event, once")
	{
		FInferredTrackerHarness Harness;
		Harness.Close();
		CHECK(Harness.Emitted.IsEmpty());

		// Nothing has run yet after the first event.
		Harness.Event(1000, 500);
		Harness.Close();
		CHECK(Harness.Emitted.IsEmpty());

		CHECK(Harness.Event(1100, 600) == EResult::Started);
		CHECK(Harness.Event(1500, 1000) == EResult::None);
		Harness.Close();
		REQUIRE(Harness.Emitted.Num() == 1);
		CHECK(Harness.Emitted[0] == FInferredInterval{ 1100, 1500 });

		Harness.Close();
		CHECK(Harness.Emitted.Num() == 1);
		CHECK(Harness.Event(1600, 1100) == EResult::Started);
	}

	SECTION("Intervals are ordered, non-empty and never end after the event that closes them")
	{
		FInferredTrackerHarness Harness;
		uint32 Seed = 12345;
		auto Next = [&Seed](uint32 Range)
		{
			Seed = Seed * 1664525u + 1013904223u;
			return (Seed >> 8) % Range;
		};

		uint64 Wall = 1000;
		uint64 Cpu = 0;
		uint64 PrevEnd = 0;
		Harness.Event(Wall, Cpu);
		for (int32 Index = 0; Index < 10000; ++Index)
		{
			const uint32 WallDelta = 1 + Next(500);
			Wall += WallDelta;
			// Sometimes more CPU than wall time, as when the two clocks are read apart.
			Cpu += Next(4) == 0 ? WallDelta + Next(5) : Next(WallDelta + 1);
			const int32 NumBefore = Harness.Emitted.Num();
			Harness.Event(Wall, Cpu);
			for (int32 EmittedIndex = NumBefore; EmittedIndex < Harness.Emitted.Num(); ++EmittedIndex)
			{
				const FInferredInterval& Interval = Harness.Emitted[EmittedIndex];
				CHECK(Interval.Start < Interval.End);
				CHECK(Interval.End <= Wall);
				CHECK(Interval.Start >= PrevEnd);
				PrevEnd = Interval.End;
			}
		}
		CHECK(Harness.Emitted.Num() > 0);
	}

	SECTION("A fresh core read at a later interval start cuts the interval that still carries that core")
	{
		const FCoreIntervalHead Heads[] = { { 4, 150, 200, true }, { 3, 120, 130, true }, { 4, 90, 95, true }, { 4, 400, 450, true }, { 4, 100, 110, true } };
		CHECK(FindFreshCoreCut(4, 100, 300, Heads, UE_ARRAY_COUNT(Heads)) == 0);
		CHECK(FindFreshCoreCut(3, 100, 300, Heads, UE_ARRAY_COUNT(Heads)) == 1);
		CHECK(FindFreshCoreCut(2, 100, 300, Heads, UE_ARRAY_COUNT(Heads)) == INDEX_NONE);
		CHECK(FindFreshCoreCut(4, 100, 300, Heads, 0) == INDEX_NONE);
	}

	SECTION("The cut-off tail is placed from the thread's next interval")
	{
		// Interval on core 4 was [100, 300); a fresh interval [150, 200) on core 4 cut it, leaving a 150 tail.
		FStaleRemainderPlacement Placement = PlaceStaleRemainder(4, 150, 300, 200, true, false, 0, 0);
		CHECK(Placement.Kind == EPlacement::Dropped);

		Placement = PlaceStaleRemainder(4, 150, 300, 200, false, true, 320, 2);
		CHECK(Placement.Kind == EPlacement::OnNextCore);
		CHECK(Placement.Start == 150);
		CHECK(Placement.End == 300);
		CHECK(Placement.Core == 2);

		Placement = PlaceStaleRemainder(4, 150, 300, 200, true, true, 400, 4);
		CHECK(Placement.Kind == EPlacement::AfterPreempter);
		CHECK(Placement.Start == 200);
		CHECK(Placement.End == 350);
		CHECK(Placement.Core == 4);

		// Shifted tail clamped to the thread's next event.
		Placement = PlaceStaleRemainder(4, 150, 300, 200, true, true, 320, 4);
		CHECK(Placement.Kind == EPlacement::AfterPreempter);
		CHECK(Placement.End == 320);

		// The thread had an event while the preempter held the core: it ran somewhere unknown.
		Placement = PlaceStaleRemainder(4, 150, 300, 200, true, true, 200, 4);
		CHECK(Placement.Kind == EPlacement::Dropped);

		// A thread that cannot preempt it by priority did not: it left the core on its own.
		Placement = PlaceStaleRemainder(4, 150, 300, 200, false, true, 400, 4);
		CHECK(Placement.Kind == EPlacement::Dropped);
	}

	SECTION("Per-core clipping emits only the pieces of an interval the core has not already given away")
	{
		FCoreIntervalClipper Clipper;
		TArray<FInferredInterval> Pieces;
		auto Clip = [&Clipper, &Pieces](uint8 Core, uint64 Start, uint64 End)
		{
			Pieces.Reset();
			const uint32 Num = Clipper.Clip(Core, Start, End, [&Pieces](uint64 PieceStart, uint64 PieceEnd)
			{
				Pieces.Add({ PieceStart, PieceEnd });
			});
			return Num;
		};

		REQUIRE(Clip(0, 100, 200) == 1);
		CHECK(Pieces[0] == FInferredInterval{ 100, 200 });

		// Partial overlap with the previous emission is trimmed.
		REQUIRE(Clip(0, 150, 300) == 1);
		CHECK(Pieces[0] == FInferredInterval{ 200, 300 });

		// A late arrival inside emitted time is dropped.
		CHECK(Clip(0, 120, 250) == 0);

		// A late arrival spanning a free hole keeps the hole only.
		CHECK(Clip(0, 400, 500) == 1);
		REQUIRE(Clip(0, 250, 450) == 1);
		CHECK(Pieces[0] == FInferredInterval{ 300, 400 });

		// A late arrival covering several emissions yields one piece per free range.
		CHECK(Clip(0, 600, 650) == 1);
		REQUIRE(Clip(0, 50, 700) == 3);
		CHECK(Pieces[0] == FInferredInterval{ 50, 100 });
		CHECK(Pieces[1] == FInferredInterval{ 500, 600 });
		CHECK(Pieces[2] == FInferredInterval{ 650, 700 });

		// Pieces shorter than the minimum are slack between two emissions, not runs.
		Clipper.MinPieceTicks = 20;
		CHECK(Clip(0, 1000, 1100) == 1);
		CHECK(Clip(0, 1110, 1200) == 1);
		REQUIRE(Clip(0, 900, 1300) == 2);
		CHECK(Pieces[0] == FInferredInterval{ 900, 1000 });
		CHECK(Pieces[1] == FInferredInterval{ 1200, 1300 });
		// A short interval nothing trimmed is a run, not slack.
		REQUIRE(Clip(0, 2000, 2010) == 1);
		CHECK(Pieces[0] == FInferredInterval{ 2000, 2010 });
		Clipper.MinPieceTicks = 0;

		CHECK(Clip(0, 50, 50) == 0);

		// Other cores are independent.
		REQUIRE(Clip(1, 120, 250) == 1);
		CHECK(Pieces[0] == FInferredInterval{ 120, 250 });

		// Pieces come out in time order whatever the order of the history entries that cut them.
		CHECK(Clip(2, 300, 400) == 1);
		CHECK(Clip(2, 100, 200) == 1);
		REQUIRE(Clip(2, 0, 500) == 3);
		CHECK(Pieces[0] == FInferredInterval{ 0, 100 });
		CHECK(Pieces[1] == FInferredInterval{ 200, 300 });
		CHECK(Pieces[2] == FInferredInterval{ 400, 500 });

		CHECK(Clip(FCoreIntervalClipper::kMaxCores, 0, 10) == 0);

		Clipper.Reset();
		REQUIRE(Clip(0, 120, 250) == 1);
		CHECK(Pieces[0] == FInferredInterval{ 120, 250 });
	}

	SECTION("Per-core clipping drops the part of an interval older than the core's history")
	{
		FCoreIntervalClipper Clipper;
		TArray<FInferredInterval> Pieces;
		auto Clip = [&Clipper, &Pieces](uint8 Core, uint64 Start, uint64 End)
		{
			Pieces.Reset();
			return Clipper.Clip(Core, Start, End, [&Pieces](uint64 PieceStart, uint64 PieceEnd)
			{
				Pieces.Add({ PieceStart, PieceEnd });
			});
		};

		// Fills core 3's history; nothing is forgotten yet, so the time before the first entry is still known free.
		for (uint64 Index = 1; Index <= FCoreIntervalClipper::kHistory; ++Index)
		{
			REQUIRE(Clip(3, Index * 10, Index * 10 + 5) == 1);
		}
		// Emitting it evicts [10, 15), which is then forgotten.
		CHECK(Clip(3, 0, 8) == 1);
		CHECK(Clip(3, 0, 12) == 0);
		REQUIRE(Clip(3, 0, 2000) > 0);
		CHECK(Pieces[0] == FInferredInterval{ 15, 20 });
		for (const FInferredInterval& Piece : Pieces)
		{
			CHECK(Piece.Start >= 15);
		}
	}

	SECTION("Per-core clipping cuts at the latest forgotten end, not at the oldest remembered entry")
	{
		FCoreIntervalClipper Clipper;
		TArray<FInferredInterval> Pieces;
		auto Clip = [&Clipper, &Pieces](uint8 Core, uint64 Start, uint64 End)
		{
			Pieces.Reset();
			return Clipper.Clip(Core, Start, End, [&Pieces](uint64 PieceStart, uint64 PieceEnd)
			{
				Pieces.Add({ PieceStart, PieceEnd });
			});
		};

		for (uint64 Index = 1; Index <= FCoreIntervalClipper::kHistory; ++Index)
		{
			REQUIRE(Clip(4, Index * 100, Index * 100 + 50) == 1);
		}
		// A late interval in the gap after [100, 150) takes the oldest slot, then outlives every entry inserted before it.
		REQUIRE(Clip(4, 160, 180) == 1);
		for (uint64 Index = FCoreIntervalClipper::kHistory + 1; Index < 2 * FCoreIntervalClipper::kHistory; ++Index)
		{
			REQUIRE(Clip(4, Index * 100, Index * 100 + 50) == 1);
		}

		// [200, 250) was emitted and forgotten; the oldest remembered entry, [160, 180), starts before it.
		CHECK(Clip(4, 190, 260) == 0);
		const uint64 ForgottenEnd = FCoreIntervalClipper::kHistory * 100 + 50;
		REQUIRE(Clip(4, ForgottenEnd - 10, ForgottenEnd + 40) == 1);
		CHECK(Pieces[0] == FInferredInterval{ ForgottenEnd, ForgottenEnd + 40 });
	}
}

#endif // WITH_TESTS
