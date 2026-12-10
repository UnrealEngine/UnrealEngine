// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "IntervalTestUtils.h"
#include "MemoryStats.h"
#include "MemoryTracker.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <random>

using FMemoryTracker = AutoRTFM::FMemoryTracker;

namespace
{

void AppendCoalesced(std::vector<FInterval>& Intervals, FInterval Entry)
{
	if (!Intervals.empty() && Intervals.back().End == Entry.Start)
	{
		Intervals.back().End = Entry.End;
	}
	else
	{
		Intervals.push_back(Entry);
	}
}

}  // namespace

TEST_CASE("MemoryTracker")
{
	// Convenience lambda to convert a uintptr_t to a void*
	auto Ptr = [](uintptr_t Address) { return reinterpret_cast<void*>(Address); };

	auto Insert = [Ptr](FMemoryTracker& Tree, uintptr_t Address, uintptr_t Size)
	{
		Tree.Insert(Ptr(Address), Size);
	};

	// Checks that the tracker has all of the expected intervals, and that Contains() returns
	// the correct value for various addresses.
	auto Validate = [&](FMemoryTracker& Tracker, std::vector<FInterval> Entries)
	{
		std::vector<FInterval> Got;
		std::vector<FInterval> Expected;
		for (FInterval Entry : Tracker)
		{
			AppendCoalesced(Got, Entry);
		}
		for (FInterval Entry : Entries)
		{
			AppendCoalesced(Expected, Entry);
		}

		REQUIRE(Tracker.IsStructureValid());
		REQUIRE(Expected.empty() == Tracker.IsEmpty());
		for (size_t I = 0, N = std::min(Expected.size(), Got.size()); I < N; I++)
		{
			REQUIRE(Expected[I].Start == Got[I].Start);
			REQUIRE(Expected[I].End == Got[I].End);
		}
		REQUIRE(Expected.size() == Got.size());
		for (size_t Index = 0; Index < Expected.size(); Index++)
		{
			const FInterval Entry = Expected[Index];
			const bool bTouchingPrev = Index > 0 && Expected[Index - 1].End == Entry.Start;
			const bool bTouchingNext = Index < (Expected.size() - 1) && Expected[Index + 1].Start == Entry.End;
			REQUIRE(true == Tracker.Contains(Ptr(Entry.Start), 1));
			REQUIRE(true == Tracker.Contains(Ptr(Entry.Start), Entry.Size()));
			REQUIRE(bTouchingPrev == Tracker.Contains(Ptr(Entry.Start - 1), 1));
			REQUIRE(bTouchingNext == Tracker.Contains(Ptr(Entry.End), 1));
		}
	};

	FMemoryTracker Tracker;

	Validate(Tracker, {});

	SECTION("Insert")
	{
		Tracker.Reset();
		Validate(Tracker, {});

		// New intervals
		Insert(Tracker, 40, 10);
		Validate(Tracker, {{40, 50}});

		Insert(Tracker, 20, 10);
		Validate(Tracker, {{20, 30}, {40, 50}});

		Insert(Tracker, 60, 10);
		Validate(Tracker, {{20, 30}, {40, 50}, {60, 70}});

		Insert(Tracker, 80, 10);
		Validate(Tracker, {{20, 30}, {40, 50}, {60, 70}, {80, 90}});

		// Re-inserted intervals
		Insert(Tracker, 20, 10);
		Validate(Tracker, {{20, 30}, {40, 50}, {60, 70}, {80, 90}});

		Insert(Tracker, 40, 10);
		Validate(Tracker, {{20, 30}, {40, 50}, {60, 70}, {80, 90}});

		Insert(Tracker, 60, 10);
		Validate(Tracker, {{20, 30}, {40, 50}, {60, 70}, {80, 90}});

		Insert(Tracker, 80, 10);
		Validate(Tracker, {{20, 30}, {40, 50}, {60, 70}, {80, 90}});

		// Expanding intervals without overlap
		Insert(Tracker, 15, 5);
		Validate(Tracker, {{15, 30}, {40, 50}, {60, 70}, {80, 90}});

		Insert(Tracker, 30, 5);
		Validate(Tracker, {{15, 35}, {40, 50}, {60, 70}, {80, 90}});

		Insert(Tracker, 55, 5);
		Validate(Tracker, {{15, 35}, {40, 50}, {55, 70}, {80, 90}});

		Insert(Tracker, 70, 5);
		Validate(Tracker, {{15, 35}, {40, 50}, {55, 75}, {80, 90}});

		// Expanding intervals with overlap
		Insert(Tracker, 35, 5);
		Validate(Tracker, {{15, 35}, {35, 50}, {55, 75}, {80, 90}});

		Insert(Tracker, 50, 5);
		Validate(Tracker, {{15, 35}, {35, 55}, {55, 75}, {80, 90}});

		Insert(Tracker, 75, 5);
		Validate(Tracker, {{15, 35}, {35, 55}, {55, 80}, {80, 90}});
	}

	SECTION("Merge")
	{
		Insert(Tracker, 20, 10);
		Insert(Tracker, 40, 10);
		Insert(Tracker, 60, 10);
		Insert(Tracker, 80, 10);
		Validate(Tracker, {{20, 30}, {40, 50}, {60, 70}, {80, 90}});

		SECTION("Intertwined")
		{
			FMemoryTracker TrackerB;
			Insert(TrackerB, 10, 5);
			Insert(TrackerB, 33, 6);
			Insert(TrackerB, 54, 2);
			Insert(TrackerB, 73, 3);
			Insert(TrackerB, 95, 2);
			Validate(TrackerB, {{10, 15}, {33, 39}, {54, 56}, {73, 76}, {95, 97}});

			Tracker.Merge(TrackerB);
			Validate(Tracker, {{10, 15}, {20, 30}, {33, 39}, {40, 50}, {54, 56}, {60, 70}, {73, 76}, {80, 90}, {95, 97}});
		}

		SECTION("Expand")
		{
			FMemoryTracker TrackerB;
			Insert(TrackerB, 15, 5);
			Insert(TrackerB, 30, 3);
			Insert(TrackerB, 37, 3);
			Insert(TrackerB, 50, 2);
			Insert(TrackerB, 55, 5);
			Insert(TrackerB, 70, 4);
			Insert(TrackerB, 78, 2);
			Insert(TrackerB, 90, 3);
			Validate(TrackerB, {{15, 20}, {30, 33}, {37, 40}, {50, 52}, {55, 60}, {70, 74}, {78, 80}, {90, 93}});

			Tracker.Merge(TrackerB);
			Validate(Tracker, {{15, 33}, {37, 52}, {55, 74}, {78, 93}});
		}

		SECTION("Overlap")
		{
			FMemoryTracker TrackerB;
			Insert(TrackerB, 30, 10);
			Insert(TrackerB, 50, 10);
			Insert(TrackerB, 70, 10);
			Validate(TrackerB, {{30, 40}, {50, 60}, {70, 80}});

			Tracker.Merge(TrackerB);
			Validate(Tracker, {{20, 30}, {30, 60}, {60, 80}, {80, 90}});
		}
	}

	SECTION("Soak")
	{
		for (int Pass = 0; Pass < 32; Pass++)
		{
			Tracker.Reset();
			Validate(Tracker, {});

			FTreeIntervals Intervals = BuildIntervals(/* Seed */ Pass, /* MaxUsed */ 1000);

			for (FInterval Interval : Intervals.Used)
			{
				Insert(Tracker, Interval.Start, Interval.Size());
			}

			Intervals.SortAndValidate();
			REQUIRE(Tracker.IsStructureValid());

			for (const FInterval& FreeInterval : Intervals.Free)
			{
				REQUIRE(!Tracker.Contains(Ptr(FreeInterval.Start), FreeInterval.Size()));
				REQUIRE(!Tracker.Contains(Ptr(FreeInterval.Start), 1));
				REQUIRE(!Tracker.Contains(Ptr(FreeInterval.End - 1), 1));
			}
			for (const FInterval& UsedInterval : Intervals.Used)
			{
				REQUIRE(Tracker.Contains(Ptr(UsedInterval.Start), UsedInterval.Size()));
				REQUIRE(Tracker.Contains(Ptr(UsedInterval.Start), 1));
				REQUIRE(Tracker.Contains(Ptr(UsedInterval.End - 1), 1));
			}
		}
	}

	Tracker.Reset();
	Validate(Tracker, {});
}

TEST_CASE("MemoryTracker.Benchmarks")
{
	// Convenience lambda to convert a uintptr_t to a void*
	auto Ptr = [](uintptr_t Address) { return reinterpret_cast<void*>(Address); };

	FMemoryTracker Tracker;

	// Populates Tracker with a random set of intervals.
	// Returns the FTreeIntervals used to populate the tracker.
	auto PopulateTracker = [&]() -> FTreeIntervals
	{
		const FTreeIntervals Intervals = BuildIntervals(/* Seed */ 1234, /* MaxUsed */ 10'000);
		for (FInterval Interval : Intervals.Used)
		{
			Tracker.Insert(Ptr(Interval.Start), Interval.Size());
		}
		return Intervals;
	};

	BENCHMARK_ADVANCED("Insert")(Catch::Benchmark::Chronometer Meter)
	{
		const std::vector<FInterval> Intervals = PopulateTracker().Used;
		Meter.measure([&]
		{
			for (FInterval Interval : Intervals)
			{
				Tracker.Insert(Ptr(Interval.Start), Interval.Size());
			}
		});
	};

	// Populates Tracker with a random set of intervals.
	// If bUsed is true, returns a random set of addresses in those intervals,
	// otherwise a random set of addresses outside of those intervals.
	auto PopulateTrackerAndPickAddresses = [&](bool bUsed) -> std::vector<void*>
	{
		std::mt19937 Rand(/* Seed */ 4242);

		const std::vector<FInterval> Intervals = bUsed ? PopulateTracker().Used : PopulateTracker().Free;

		constexpr size_t NumAddresses = 10'000;
		std::vector<void*> Addresses(NumAddresses);
		for (size_t I = 0; I < NumAddresses; I++)
		{
			FInterval Interval = Intervals[Rand() % Intervals.size()];
			Addresses[I] = Ptr(Interval.Start + (Rand() % Interval.Size()));
		}
		return Addresses;
	};

	BENCHMARK_ADVANCED("Contains.Used")(Catch::Benchmark::Chronometer Meter)
	{
		std::vector<void*> Addresses = PopulateTrackerAndPickAddresses(/* bUsed */ true);
		Meter.measure([&]
		{
			// Accumulate and return the results so the optimizer cannot eliminate
			// the calls - Catch2 formally consumes the returned value.
			size_t NumContained = 0;
			for (void* Address : Addresses)
			{
				NumContained += Tracker.Contains(Address, 4) ? 1 : 0;
			}
			return NumContained;
		});
	};

	BENCHMARK_ADVANCED("Contains.Free")(Catch::Benchmark::Chronometer Meter)
	{
		std::vector<void*> Addresses = PopulateTrackerAndPickAddresses(/* bUsed */ false);
		Meter.measure([&]
		{
			// Accumulate and return the results so the optimizer cannot eliminate
			// the calls - Catch2 formally consumes the returned value.
			size_t NumContained = 0;
			for (void* Address : Addresses)
			{
				NumContained += Tracker.Contains(Address, 4) ? 1 : 0;
			}
			return NumContained;
		});
	};

	BENCHMARK_ADVANCED("Merge")(Catch::Benchmark::Chronometer Meter)
	{
		PopulateTracker();
		FMemoryTracker OtherTracker;
		{
			const FTreeIntervals Intervals = BuildIntervals(/* Seed */ 1234, /* MaxUsed */ 10'000);
			for (FInterval Interval : Intervals.Used)
			{
				OtherTracker.Insert(Ptr(Interval.Start), Interval.Size());
			}
		}

		Meter.measure([&]
		{
			Tracker.Merge(OtherTracker);
		});
	};
}

TEST_CASE("MemoryTracker.Reset")
{
	auto Ptr = [](uintptr_t Address) { return reinterpret_cast<void*>(Address); };

	const size_t InitialBytes = AutoRTFM::FMemoryStats::GetTotalBytesAllocated();

	auto CheckEmpty = [&](const FMemoryTracker& Tracker, uintptr_t OldAddress)
	{
		REQUIRE(Tracker.IsEmpty());
		REQUIRE(Tracker.IsStructureValid());
		REQUIRE(!Tracker.Contains(Ptr(OldAddress), 1));
	};
	auto Reuse = [&](FMemoryTracker& Tracker, uintptr_t OldAddress)
	{
		REQUIRE(Tracker.Insert(Ptr(OldAddress - 0x100), 16));
		REQUIRE(Tracker.Insert(Ptr(OldAddress + 0x100), 16));
		// The old address is now inside the bounds but not in any stored interval.
		REQUIRE(!Tracker.Contains(Ptr(OldAddress), 1));
		REQUIRE(Tracker.Contains(Ptr(OldAddress - 0x100), 1));
		REQUIRE(Tracker.Contains(Ptr(OldAddress + 0x100), 1));
		REQUIRE(Tracker.IsStructureValid());
	};

	SECTION("Never used")
	{
		FMemoryTracker Tracker;
		REQUIRE(AutoRTFM::FMemoryStats::GetTotalBytesAllocated() == InitialBytes);
		CheckEmpty(Tracker, 0x1000);
		Tracker.Reset();
		CheckEmpty(Tracker, 0x1000);
		REQUIRE(Tracker.Insert(Ptr(0x1000), 0));
		Tracker.Reset();
		CheckEmpty(Tracker, 0x1000);
		REQUIRE(AutoRTFM::FMemoryStats::GetTotalBytesAllocated() == InitialBytes);
	}

	SECTION("Initial capacity is retained across Reset and freed at destruction")
	{
		size_t UsedBytes = 0;
		{
			FMemoryTracker Tracker;
			REQUIRE(Tracker.Insert(Ptr(0x1000), 16));
			REQUIRE(Tracker.Contains(Ptr(0x1000), 1));
			REQUIRE(!Tracker.Insert(Ptr(0x1008), 16));
			REQUIRE(Tracker.IsStructureValid());
			UsedBytes = AutoRTFM::FMemoryStats::GetTotalBytesAllocated();
			REQUIRE(UsedBytes > InitialBytes);

			for (int Iteration = 0; Iteration < 2; Iteration++)
			{
				Tracker.Reset();
				CheckEmpty(Tracker, 0x1000);
				REQUIRE(AutoRTFM::FMemoryStats::GetTotalBytesAllocated() == UsedBytes);
			}
			Reuse(Tracker, 0x1000);
			REQUIRE(AutoRTFM::FMemoryStats::GetTotalBytesAllocated() == UsedBytes);
		}
		REQUIRE(AutoRTFM::FMemoryStats::GetTotalBytesAllocated() == InitialBytes);
	}

	SECTION("Capacity beyond the initial capacity is freed by Reset")
	{
		FMemoryTracker Tracker;
		for (uintptr_t I = 0; I < 1000; I++)
		{
			// Not adjacent, so each takes its own interval slot.
			REQUIRE(Tracker.Insert(Ptr(0x10000 + I * 0x100), 16));
		}
		REQUIRE(Tracker.Contains(Ptr(0x10000), 1));
		REQUIRE(Tracker.IsStructureValid());
		REQUIRE(AutoRTFM::FMemoryStats::GetTotalBytesAllocated() > InitialBytes);
		Tracker.Reset();
		CheckEmpty(Tracker, 0x10000);
		Tracker.Reset();
		CheckEmpty(Tracker, 0x10000);
		REQUIRE(AutoRTFM::FMemoryStats::GetTotalBytesAllocated() == InitialBytes);
		Reuse(Tracker, 0x10000);
	}

	SECTION("MergeAndReset followed by reuse of both trackers")
	{
		constexpr uintptr_t ParentAddress = 0x2000;
		constexpr uintptr_t ChildAddress = 0x4000;
		FMemoryTracker Parent;
		FMemoryTracker Child;
		auto Seed = [&](FMemoryTracker& Tracker, uintptr_t Address, unsigned Count)
		{
			for (unsigned I = 0; I < Count; ++I)
			{
				REQUIRE(Tracker.Insert(Ptr(Address + I * 32), 16));
			}
			REQUIRE(Tracker.Contains(Ptr(Address), 1));
			REQUIRE(Tracker.IsStructureValid());
		};

		SECTION("Retained source chunk without swapping")
		{
			Seed(Parent, ParentAddress, 1);
			Seed(Child, ChildAddress, 1);
		}
		SECTION("Swap transfers the empty retained chunk")
		{
			Seed(Parent, ParentAddress, 1);
			Parent.Reset();
			CheckEmpty(Parent, ParentAddress);
			Seed(Child, ChildAddress, 1);
		}
		SECTION("Rebuild with multi-chunk inputs")
		{
			Seed(Parent, ParentAddress, 100);
			Seed(Child, ChildAddress, 100);
		}

		Parent.MergeAndReset(Child);
		REQUIRE(Parent.Contains(Ptr(ChildAddress), 1));
		REQUIRE(Parent.IsStructureValid());
		CheckEmpty(Child, ChildAddress);
		CheckEmpty(Child, ParentAddress);
		Child.Reset();
		CheckEmpty(Child, ChildAddress);
		REQUIRE(Child.Insert(Ptr(ParentAddress - 0x100), 16));
		REQUIRE(Child.Insert(Ptr(ChildAddress + 0x100), 16));
		REQUIRE(!Child.Contains(Ptr(ParentAddress), 1));
		REQUIRE(!Child.Contains(Ptr(ChildAddress), 1));
		REQUIRE(Child.IsStructureValid());

		Parent.Reset();
		CheckEmpty(Parent, ChildAddress);
		Reuse(Parent, ChildAddress);
	}
}

// Inserts many intervals in ascending, descending, random and interleaved orders, so
// that leaves and inner nodes split at every position, and checks the tracker against
// a reference model and its structural invariants as it grows.
TEST_CASE("MemoryTracker.Growth")
{
	auto Ptr = [](uintptr_t Address) { return reinterpret_cast<void*>(Address); };

	for (int Pattern = 0; Pattern < 4; Pattern++)
	{
		std::mt19937 Rand(Pattern);
		constexpr uintptr_t NumSlots = 20000;
		std::vector<uintptr_t> Order(NumSlots);
		for (uintptr_t I = 0; I < NumSlots; I++)
		{
			Order[I] = I;
		}
		switch (Pattern)
		{
			case 0:  // Ascending.
				break;
			case 1:  // Descending.
				std::reverse(Order.begin(), Order.end());
				break;
			case 2:  // Random.
				std::shuffle(Order.begin(), Order.end(), Rand);
				break;
			case 3:  // Eight interleaved ascending streams.
				for (uintptr_t I = 0; I < NumSlots; I++)
				{
					Order[I] = (I % 8) * (NumSlots / 8) + I / 8;
				}
				break;
		}

		FMemoryTracker Tracker;
		std::map<uintptr_t, uintptr_t> Ref;
		for (uintptr_t I = 0; I < NumSlots; I++)
		{
			// Slots are 64 bytes apart; every third one is filled completely, so it
			// touches its neighbours.
			const uintptr_t Slot = Order[I];
			const uintptr_t Start = 0x10000 + Slot * 64;
			const uintptr_t Size = (Slot % 3 == 0) ? 64 : 16 + (Slot % 5) * 8;
			REQUIRE(Tracker.Insert(Ptr(Start), Size));
			Ref[Start] = Start + Size;

			if ((I & (I + 1)) == 0 || I + 1 == NumSlots)
			{
				REQUIRE(Tracker.IsStructureValid());
				std::vector<FInterval> Got;
				for (FInterval Entry : Tracker)
				{
					AppendCoalesced(Got, Entry);
				}
				std::vector<FInterval> Want;
				for (auto [A, B] : Ref)
				{
					AppendCoalesced(Want, {A, B});
				}
				REQUIRE(Got.size() == Want.size());
				for (size_t J = 0; J < Want.size(); J++)
				{
					REQUIRE(Got[J].Start == Want[J].Start);
					REQUIRE(Got[J].End == Want[J].End);
				}
			}
		}

		for (auto [Start, End] : Ref)
		{
			REQUIRE(Tracker.Contains(Ptr(Start), 1));
			REQUIRE(Tracker.Contains(Ptr(End - 1), 1));
			REQUIRE(!Tracker.Insert(Ptr(Start + 1), 1));
			if (Ref.find(End) == Ref.end())
			{
				REQUIRE(!Tracker.Contains(Ptr(End), 1));
			}
		}
	}
}

// Exercises FMemoryTracker::MergeAndReset() across the size ratios that select each
// merge path, including inserting the smaller tracker into the larger one, swapping
// first when the source is larger, and rebuilding when sizes are similar. Intervals
// from the two trackers interleave and touch, matching parent and child transaction
// allocations, and each merged tracker is checked for contents, structure, and cache
// consistency across subsequent inserts and queries.
TEST_CASE("MemoryTracker.MergeAndReset")
{
	auto Ptr = [](uintptr_t Address) { return reinterpret_cast<void*>(Address); };

	using FRef = std::map<uintptr_t, uintptr_t>;

	auto Check = [&](FMemoryTracker& Tracker, const FRef& RefIn)
	{
		// Coalesce the reference, then compare with the coalesced tracker contents.
		std::vector<FInterval> Want;
		for (auto [Start, End] : RefIn)
		{
			AppendCoalesced(Want, {Start, End});
		}
		std::vector<FInterval> Got;
		for (FInterval Entry : Tracker)
		{
			AppendCoalesced(Got, Entry);
		}
		REQUIRE(Tracker.IsStructureValid());
		REQUIRE(Got.size() == Want.size());
		for (size_t I = 0; I < Want.size(); I++)
		{
			REQUIRE(Got[I].Start == Want[I].Start);
			REQUIRE(Got[I].End == Want[I].End);
			REQUIRE(Tracker.Contains(Ptr(Want[I].Start), 1));
			REQUIRE(Tracker.Contains(Ptr(Want[I].End - 1), 1));
			REQUIRE(!Tracker.Contains(Ptr(Want[I].End), 1));
			REQUIRE(!Tracker.Contains(Ptr(Want[I].Start - 1), 1));
		}
		REQUIRE(Want.empty() == Tracker.IsEmpty());
	};

	// Test child sizes relative to the parent's across both sides of every threshold.
	const unsigned ParentSizes[] = {0, 1, 3, 31, 32, 100, 400};
	const unsigned ChildSizes[] = {0, 1, 2, 31, 32, 33, 99, 100, 101, 400, 1600};

	for (int Seed = 0; Seed < 4; Seed++)
	{
		for (unsigned ParentSize : ParentSizes)
		{
			for (unsigned ChildSize : ChildSizes)
			{
				std::mt19937 Rand(Seed * 1000 + ParentSize * 7 + ChildSize);
				FMemoryTracker Parent;
				FMemoryTracker Child;
				FRef ParentRef;
				FRef UnionRef;

				// Slots of 32 bytes in a few streams. Each slot goes to the parent or the
				// child (or nobody); a chunk covers a run of consecutive slots, so chunks
				// of the two trackers touch at slot boundaries.
				constexpr int NumStreams = 3;
				uintptr_t Next[NumStreams];
				for (int S = 0; S < NumStreams; S++)
				{
					Next[S] = 0x1000'0000 + static_cast<uintptr_t>(S) * 0x100'0000;
				}
				unsigned ParentLeft = ParentSize;
				unsigned ChildLeft = ChildSize;
				while (ParentLeft + ChildLeft > 0)
				{
					const int S = Rand() % NumStreams;
					const uintptr_t Size = 32 * (1 + Rand() % 3);
					const uintptr_t Start = Next[S] + ((Rand() % 4 == 0) ? 32 : 0);
					Next[S] = Start + Size;
					const bool bToParent = ChildLeft == 0 || (ParentLeft > 0 && Rand() % (ParentLeft + ChildLeft) < ParentLeft);
					if (bToParent)
					{
						REQUIRE(Parent.Insert(Ptr(Start), Size));
						ParentRef[Start] = Start + Size;
						ParentLeft--;
					}
					else
					{
						REQUIRE(Child.Insert(Ptr(Start), Size));
						ChildLeft--;
					}
					UnionRef[Start] = Start + Size;
				}
				Check(Parent, ParentRef);

				Parent.MergeAndReset(Child);
				Check(Parent, UnionRef);
				REQUIRE(Child.IsEmpty());
				REQUIRE(Child.IsStructureValid());
				REQUIRE(!Child.Contains(Ptr(0x1000'0000), 0x300'0000));

				// Keep using both trackers: inserts after a rebuild or swap must see
				// consistent caches.
				for (int S = 0; S < NumStreams; S++)
				{
					REQUIRE(Parent.Insert(Ptr(Next[S]), 16));
					UnionRef[Next[S]] = Next[S] + 16;
					REQUIRE(!Parent.Insert(Ptr(Next[S] + 8), 8));
				}
				if (!UnionRef.empty())
				{
					auto It = UnionRef.begin();
					std::advance(It, Rand() % UnionRef.size());
					// Probe strictly inside the interval because a boundary-touching insert extends the interval.
					REQUIRE(!Parent.Insert(Ptr(It->first + 1), 1));
				}
				Check(Parent, UnionRef);
				REQUIRE(Child.Insert(Ptr(0x10), 0x10));
				REQUIRE(Child.Contains(Ptr(0x18), 1));
			}
		}
	}

	// Exercise a chain of nested merges as a deep transaction nest commits level by level.
	{
		std::mt19937 Rand(1234);
		constexpr int Depth = 6;
		FMemoryTracker Levels[Depth];
		FRef Ref;
		uintptr_t Next = 0x2000'0000;
		for (int Round = 0; Round < 20; Round++)
		{
			for (int L = 0; L < Depth; L++)
			{
				const unsigned Count = Rand() % 300;
				for (unsigned I = 0; I < Count; I++)
				{
					const uintptr_t Size = 16 * (1 + Rand() % 4);
					const uintptr_t Start = Next + ((Rand() % 3 == 0) ? 16 : 0);
					Next = Start + Size;
					REQUIRE(Levels[L].Insert(Ptr(Start), Size));
					Ref[Start] = Start + Size;
				}
			}
			for (int L = Depth - 1; L > 0; L--)
			{
				Levels[L - 1].MergeAndReset(Levels[L]);
				REQUIRE(Levels[L].IsEmpty());
			}
			Check(Levels[0], Ref);
		}
	}
}

TEST_CASE("MemoryTracker.Differential")
{
	using FModel = std::map<uintptr_t, uintptr_t>;
	auto Ptr = [](uintptr_t Address) { return reinterpret_cast<void*>(Address); };
	auto Overlaps = [](const FModel& Model, uintptr_t Start, uintptr_t End)
	{
		const auto Next = Model.lower_bound(Start);
		return (Next != Model.end() && Next->first < End) ||
			(Next != Model.begin() && std::prev(Next)->second > Start);
	};
	auto Check = [](const FMemoryTracker& Tracker, const FModel& Model)
	{
		std::vector<FInterval> Got;
		std::vector<FInterval> Want;
		for (FInterval Entry : Tracker)
		{
			AppendCoalesced(Got, Entry);
		}
		for (auto [Start, End] : Model)
		{
			AppendCoalesced(Want, {Start, End});
		}
		REQUIRE(Tracker.IsStructureValid());
		REQUIRE(Tracker.IsEmpty() == Model.empty());
		REQUIRE(Got.size() == Want.size());
		for (size_t I = 0; I < Want.size(); ++I)
		{
			REQUIRE(Got[I].Start == Want[I].Start);
			REQUIRE(Got[I].End == Want[I].End);
		}
	};

	constexpr uintptr_t Base = 0x10000;
	FMemoryTracker Trackers[2];
	FModel Models[2];
	for (uint32_t Seed = 0; Seed < 8; ++Seed)
	{
		CATCH_CAPTURE(Seed);
		std::mt19937 Rand(Seed);
		for (int Round = 0; Round < 12; ++Round)
		{
			CATCH_CAPTURE(Round);
			for (int Dest = 0; Dest < 2; ++Dest)
			{
				Trackers[Dest].Reset();
				Models[Dest].clear();
				Check(Trackers[Dest], Models[Dest]);
				REQUIRE(!Trackers[Dest].Contains(Ptr(Base), 1024));
			}

			// The middle insertion touches both neighbours. These queries cross the
			// remaining boundary, enter from a gap, exit into a gap, or stay in a gap.
			for (uintptr_t Offset : {0, 16, 8})
			{
				REQUIRE(Trackers[0].Insert(Ptr(Base + Offset), 8));
				Models[0].emplace(Base + Offset, Base + Offset + 8);
			}
			REQUIRE(Trackers[0].Contains(Ptr(Base + 15), 2));
			REQUIRE(Trackers[0].Contains(Ptr(Base - 4), 5));
			REQUIRE(Trackers[0].Contains(Ptr(Base + 23), 5));
			REQUIRE(!Trackers[0].Contains(Ptr(Base + 24), 5));
			REQUIRE(!Trackers[0].Contains(Ptr(Base + 1), 0));
			REQUIRE(!Trackers[0].Insert(Ptr(Base - 1), 2));

			for (int Step = 0; Step < 512; ++Step)
			{
				const int Dest = Rand() % 2;
				const int Source = 1 - Dest;
				const uintptr_t Start = Base + Rand() % 4096;
				const uintptr_t Size = 1 + Rand() % 24;
				if (Step % 128 == 127)
				{
					if ((Round + Step / 128) % 2)
					{
						Trackers[Dest].MergeAndReset(Trackers[Source]);
					}
					else
					{
						Trackers[Dest].Merge(Trackers[Source]);
						Check(Trackers[Source], Models[Source]);
						Trackers[Source].Reset();
					}
					Models[Dest].insert(Models[Source].begin(), Models[Source].end());
					Models[Source].clear();
					Check(Trackers[Dest], Models[Dest]);
					Check(Trackers[Source], Models[Source]);
					REQUIRE(!Trackers[Source].Contains(Ptr(Base), 4120));
				}
				else if (Rand() % 3 && !Overlaps(Models[Source], Start, Start + Size))
				{
					const bool bInserted = !Overlaps(Models[Dest], Start, Start + Size);
					REQUIRE(Trackers[Dest].Insert(Ptr(Start), Size) == bInserted);
					if (bInserted)
					{
						Models[Dest].emplace(Start, Start + Size);
					}
				}
				REQUIRE(Trackers[Dest].Contains(Ptr(Start), Size) == Overlaps(Models[Dest], Start, Start + Size));
			}
		}
	}
}

TEST_CASE("MemoryTracker.MergeAndResetRejectsOverlapLikeMerge")
{
	const bool bRebuild = GENERATE(false, true);
	FMemoryTracker Parent;
	FMemoryTracker Child;
	auto Ptr = [](uintptr_t Address) { return reinterpret_cast<void*>(Address); };

	REQUIRE(Parent.Insert(Ptr(0x100), 16));
	REQUIRE(Child.Insert(Ptr(0x108), 16));
	// Exercise both the pre-swap overlap check and the rebuild fallback.
	for (uintptr_t I = 0; I < 40; ++I)
	{
		REQUIRE(Child.Insert(Ptr(0x1000 + I * 64), 16));
		if (bRebuild)
		{
			REQUIRE(Parent.Insert(Ptr(0x1000 + I * 64 + 32), 16));
		}
	}
	REQUIRE(Parent.Contains(Ptr(0x100), 1));
	REQUIRE(Child.Contains(Ptr(0x117), 1));
	Parent.MergeAndReset(Child);
	REQUIRE(Parent.IsStructureValid());
	REQUIRE(Child.IsStructureValid());
	REQUIRE(Child.IsEmpty());
	REQUIRE(Parent.Contains(Ptr(0x100), 16));
	REQUIRE(!Parent.Contains(Ptr(0x110), 16));
	REQUIRE(!Child.Contains(Ptr(0x108), 16));
	for (uintptr_t I = 0; I < 40; ++I)
	{
		REQUIRE(Parent.Contains(Ptr(0x1000 + I * 64), 16));
	}

	// Aliasing must have the same effect as Merge followed by Reset.
	FMemoryTracker& Alias = Parent;
	Parent.Merge(Alias);
	REQUIRE(Parent.Contains(Ptr(0x100), 16));
	Parent.MergeAndReset(Alias);
	REQUIRE(Parent.IsEmpty());
	REQUIRE(Parent.IsStructureValid());
}
