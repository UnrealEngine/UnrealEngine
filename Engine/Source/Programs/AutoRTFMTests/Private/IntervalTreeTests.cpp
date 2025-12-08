// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM.h"
#include "IntervalTree.h"
#include "Catch2Includes.h"
#include <cstdint>
#include <limits>
#include <random>
#include <type_traits>

using FInterval = AutoRTFM::FInterval;

static constexpr FInterval MaxInterval{static_cast<uintptr_t>(0), std::numeric_limits<uintptr_t>::max()};

struct FTreeIntervals
{
	// Intervals that are not in the tree
	std::vector<FInterval> Free;
	// Intervals that are in the tree
	std::vector<FInterval> Used;
	
	// Sorts the Free and Used intervals into ascending order, and checks that
	// each interval in the vector has a non-zero size and does not overlap any
	// other interval in the same vector.
	void SortAndValidate()
	{
		auto SortAndValidateIntervals = [](std::vector<FInterval>& Intervals)
		{
			std::sort(Intervals.begin(), Intervals.end());
			uintptr_t End = 0;
			for (FInterval& Interval : Intervals)
			{
				REQUIRE(Interval.Size() > 0);
				REQUIRE(End <= Interval.Start);
				End = Interval.End;
			}
		};
		SortAndValidateIntervals(Free);
		SortAndValidateIntervals(Used);
	}
};

// Populates Tree with at most MaxUsed random intervals across the entire uintptr_t interval range.
static FTreeIntervals BuildIntervals(int Seed, size_t MaxUsed)
{
	Catch::SimplePcg32 Rand(Seed);
	std::vector<FInterval> Free{MaxInterval};
	std::vector<FInterval> Used;

	while (!Free.empty() && Used.size() < MaxUsed)
	{
		// Pop a random free interval
		std::swap(Free[Rand() % Free.size()], Free.back());
		const FInterval FreeInterval = Free.back();
		Free.pop_back();

		// Steal the part of the interval
		static constexpr size_t MaxIntervalSize = 0x100000;
		const uintptr_t Size = FreeInterval.Size() > 1 ? (1 + Rand() % std::min(MaxIntervalSize, FreeInterval.Size() - 1)) : 1;
		uintptr_t Offset = FreeInterval.Size() > Size ? (Rand() % (FreeInterval.Size() - Size)) : 0;
		if (Rand() % 100 < 5) // 5% of the intervals are aligned to the start or end of another interval
		{
			Offset = (Rand() & 1) ? 0 : FreeInterval.Size() - Size;
		}
		
		REQUIRE(Offset + Size <= FreeInterval.Size());

		const FInterval UsedInterval{FreeInterval.Start + Offset, FreeInterval.Start + Offset + Size};
		
		if (FreeInterval.Start != UsedInterval.Start)
		{
			Free.push_back(FInterval{FreeInterval.Start, UsedInterval.Start});
		}
		if (UsedInterval.End != FreeInterval.End)
		{
			Free.push_back(FInterval{UsedInterval.End, FreeInterval.End});
		}

		Used.push_back(UsedInterval);
	}

	return FTreeIntervals{Free, Used};
}

TEMPLATE_TEST_CASE("IntervalTree", "", void, int)
{
	AutoRTFM::UnreachableIfClosed();

	using IntervalTreeType = AutoRTFM::TIntervalTree<TestType>;
	struct FIntervalAndData
	{
		FInterval Interval;
		int Data;
	};
	static constexpr bool bHasData = !std::is_same_v<TestType, void>;

	// Convenience lambda to convert a uintptr_t to a void*
	auto Ptr = [](uintptr_t Address) { return reinterpret_cast<void*>(Address); };

	using EntryType = std::conditional_t<bHasData, typename IntervalTreeType::FIntervalAndData, FInterval>;
	auto IntervalOf = [] AUTORTFM_DISABLE (EntryType Entry)
	{
		if constexpr (bHasData)
		{
			return Entry.Interval;
		}
		else
		{
			return Entry;
		}
	};
	auto MakeEntry = [] AUTORTFM_DISABLE (uintptr_t Address, uintptr_t Size, int Data)
	{
		if constexpr (bHasData)
		{
			return EntryType{FInterval{Address, Size}, Data};
		}
		else
		{
			return FInterval{Address, Size};
		}
	};
	auto Insert = [Ptr] AUTORTFM_DISABLE (IntervalTreeType& Tree, uintptr_t Address, uintptr_t Size, int Data)
	{
		if constexpr (bHasData)
		{
			Tree.Insert(Ptr(Address), Size, Data);
		}
		else
		{
			Tree.Insert(Ptr(Address), Size);
		}
	};
	
	// Checks that the interval tree has all of the expected intervals, and that Contains() returns
	// the correct value for various intervals.
	auto Validate = [&] AUTORTFM_DISABLE (IntervalTreeType& IntervalTree, std::vector<FIntervalAndData> Expected)
	{
		std::vector<FIntervalAndData> Got;
		for (auto Entry : IntervalTree)
		{
			if constexpr (bHasData)
			{
				Got.push_back(FIntervalAndData{Entry.Interval, Entry.Data});
			}
			else
			{
				Got.push_back(FIntervalAndData{Entry, {}});
			}
		}

		REQUIRE(Expected.empty() == IntervalTree.IsEmpty());
		for (size_t I = 0, N = std::min(Expected.size(), Got.size()); I < N; I++)
		{
			REQUIRE(Expected[I].Interval.Start == Got[I].Interval.Start);
			REQUIRE(Expected[I].Interval.End == Got[I].Interval.End);
			if constexpr (bHasData)
			{
				REQUIRE(Expected[I].Data == Got[I].Data);
			}
		}
		REQUIRE(Expected.size() == Got.size());
		for (size_t Index = 0; Index < Expected.size(); Index++)
		{
			const FIntervalAndData Entry = Expected[Index];
			const bool bTouchingPrev = Index > 0 && Expected[Index - 1].Interval.End == Entry.Interval.Start;
			const bool bTouchingNext = Index < (Expected.size() - 1) && Expected[Index + 1].Interval.Start == Entry.Interval.End;
			REQUIRE(true == IntervalTree.Contains(Ptr(Entry.Interval.Start), 1));
			REQUIRE(true == IntervalTree.Contains(Ptr(Entry.Interval.Start), Entry.Interval.Size()));
			REQUIRE(bTouchingPrev == IntervalTree.Contains(Ptr(Entry.Interval.Start - 1), 1));
			REQUIRE(bTouchingNext == IntervalTree.Contains(Ptr(Entry.Interval.End), 1));
		}
	};

	IntervalTreeType IntervalTree;

	Validate(IntervalTree, {});

	SECTION("Insert")
	{
		IntervalTree.Reset();
		Validate(IntervalTree, {});

		// New intervals
		Insert(IntervalTree, 40, 10, 1);
		Validate(IntervalTree, {{{40, 50}, 1}});

		Insert(IntervalTree, 20, 10, 2);
		Validate(IntervalTree, {{{20, 30}, 2}, {{40, 50}, 1}});

		Insert(IntervalTree, 60, 10, 3);
		Validate(IntervalTree, {{{20, 30}, 2}, {{40, 50}, 1}, {{60, 70}, 3}});

		Insert(IntervalTree, 80, 10, 4);
		Validate(IntervalTree, {{{20, 30}, 2}, {{40, 50}, 1}, {{60, 70}, 3}, {{80, 90}, 4}});

		// Re-inserted intervals
		// TODO(SOL-8824): This is incorrect for intervals with data.
		// The existing interval should be updated with the new data.
		Insert(IntervalTree, 20, 10, 5);
		Validate(IntervalTree, {{{20, 30}, 2}, {{40, 50}, 1}, {{60, 70}, 3}, {{80, 90}, 4}});

		Insert(IntervalTree, 40, 10, 6);
		Validate(IntervalTree, {{{20, 30}, 2}, {{40, 50}, 1}, {{60, 70}, 3}, {{80, 90}, 4}});
		
		Insert(IntervalTree, 60, 10, 7);
		Validate(IntervalTree, {{{20, 30}, 2}, {{40, 50}, 1}, {{60, 70}, 3}, {{80, 90}, 4}});
		
		Insert(IntervalTree, 80, 10, 8);
		Validate(IntervalTree, {{{20, 30}, 2}, {{40, 50}, 1}, {{60, 70}, 3}, {{80, 90}, 4}});

		// Expanding intervals without overlap
		// TODO(SOL-8824): This is incorrect for intervals with data.
		// The existing interval should be reduced to no-overlaps, and the new
		// interval should be inserted.
		Insert(IntervalTree, 15, 5, 9);
		Validate(IntervalTree, {{{15, 30}, 2}, {{40, 50}, 1}, {{60, 70}, 3}, {{80, 90}, 4}});

		Insert(IntervalTree, 30, 5, 10);
		Validate(IntervalTree, {{{15, 35}, 2}, {{40, 50}, 1}, {{60, 70}, 3}, {{80, 90}, 4}});

		Insert(IntervalTree, 55, 5, 11);
		Validate(IntervalTree, {{{15, 35}, 2}, {{40, 50}, 1}, {{55, 70}, 3}, {{80, 90}, 4}});

		Insert(IntervalTree, 70, 5, 12);
		Validate(IntervalTree, {{{15, 35}, 2}, {{40, 50}, 1}, {{55, 75}, 3}, {{80, 90}, 4}});

		// Expanding intervals with overlap
		// TODO(SOL-8824): This is incorrect for intervals with data.
		// The existing interval should be reduced to no-overlaps, and the new
		// interval should be inserted.
		Insert(IntervalTree, 35, 5, 13);
		Validate(IntervalTree, {{{15, 35}, 2}, {{35, 50}, 1}, {{55, 75}, 3}, {{80, 90}, 4}});

		Insert(IntervalTree, 50, 5, 14);
		Validate(IntervalTree, {{{15, 35}, 2}, {{35, 55}, 1}, {{55, 75}, 3}, {{80, 90}, 4}});

		Insert(IntervalTree, 75, 5, 15);
		Validate(IntervalTree, {{{15, 35}, 2}, {{35, 55}, 1}, {{55, 80}, 3}, {{80, 90}, 4}});
	}

	SECTION("Merge")
	{
		Insert(IntervalTree, 20, 10, 1);
		Insert(IntervalTree, 40, 10, 2);
		Insert(IntervalTree, 60, 10, 3);
		Insert(IntervalTree, 80, 10, 4);
		Validate(IntervalTree, {{{20, 30}, 1}, {{40, 50}, 2}, {{60, 70}, 3}, {{80, 90}, 4}});

		SECTION("Intertwined")
		{
			IntervalTreeType IntervalTreeB;
			Insert(IntervalTreeB, 10, 5, 10);
			Insert(IntervalTreeB, 33, 6, 11);
			Insert(IntervalTreeB, 54, 2, 12);
			Insert(IntervalTreeB, 73, 3, 13);
			Insert(IntervalTreeB, 95, 2, 14);
			Validate(IntervalTreeB, {{{10, 15}, 10}, {{33, 39}, 11}, {{54, 56}, 12}, {{73, 76}, 13}, {{95, 97}, 14}});
			
			IntervalTree.Merge(IntervalTreeB);
			Validate(IntervalTree, {{{10, 15}, 10}, {{20, 30}, 1}, {{33, 39}, 11}, {{40, 50}, 2}, {{54, 56}, 12}, {{60, 70}, 3}, {{73, 76}, 13}, {{80, 90}, 4}, {{95, 97}, 14}});
		}

		SECTION("Expand")
		{
			IntervalTreeType IntervalTreeB;
			Insert(IntervalTreeB, 15, 5, 10);
			Insert(IntervalTreeB, 30, 3, 11);
			Insert(IntervalTreeB, 37, 3, 12);
			Insert(IntervalTreeB, 50, 2, 13);
			Insert(IntervalTreeB, 55, 5, 14);
			Insert(IntervalTreeB, 70, 4, 15);
			Insert(IntervalTreeB, 78, 2, 16);
			Insert(IntervalTreeB, 90, 3, 17);
			Validate(IntervalTreeB, {{{15, 20}, 10}, {{30, 33}, 11}, {{37, 40}, 12}, {{50, 52}, 13}, {{55, 60}, 14}, {{70, 74}, 15}, {{78, 80}, 16}, {{90, 93}, 17}});
			
			// TODO(SOL-8824): This is incorrect for intervals with data.
			// The existing interval should be reduced to no-overlaps, and the new
			// interval should be inserted.
			IntervalTree.Merge(IntervalTreeB);
			Validate(IntervalTree, {{{15, 33}, 1}, {{37, 52}, 2}, {{55, 74}, 3}, {{78, 93}, 4}});
		}

		SECTION("Overlap")
		{
			IntervalTreeType IntervalTreeB;
			Insert(IntervalTreeB, 30, 10, 10);
			Insert(IntervalTreeB, 50, 10, 11);
			Insert(IntervalTreeB, 70, 10, 12);
			Validate(IntervalTreeB, {{{30, 40}, 10}, {{50, 60}, 11}, {{70, 80}, 12}});

			// TODO(SOL-8824): This is incorrect for intervals with data.
			// The existing interval should be reduced to no-overlaps, and the new
			// interval should be inserted.
			IntervalTree.Merge(IntervalTreeB);
			Validate(IntervalTree, {{{20, 30}, 1}, {{30, 60}, 2}, {{60, 80}, 3}, {{80, 90}, 4}});
		}
	}

	SECTION("Soak")
	{
		for (int Pass = 0; Pass < 32; Pass++)
		{
			IntervalTree.Reset();
			Validate(IntervalTree, {});

			FTreeIntervals Intervals = BuildIntervals(/* Seed */ Pass, /* MaxUsed */ 1000);

			for (FInterval Interval : Intervals.Used)
			{
				Insert(IntervalTree, Interval.Start, Interval.Size(), 0);
			}

			Intervals.SortAndValidate();

			for (const FInterval& FreeInterval : Intervals.Free)
			{
				REQUIRE(!IntervalTree.Contains(Ptr(FreeInterval.Start), FreeInterval.Size()));
				REQUIRE(!IntervalTree.Contains(Ptr(FreeInterval.Start), 1));
				REQUIRE(!IntervalTree.Contains(Ptr(FreeInterval.End - 1), 1));
			}
			for (const FInterval& UsedInterval : Intervals.Used)
			{
				REQUIRE(IntervalTree.Contains(Ptr(UsedInterval.Start), UsedInterval.Size()));
				REQUIRE(IntervalTree.Contains(Ptr(UsedInterval.Start), 1));
				REQUIRE(IntervalTree.Contains(Ptr(UsedInterval.End - 1), 1));
			}
		}
	}

	IntervalTree.Reset();
	Validate(IntervalTree, {});
}

TEST_CASE("IntervalTree.Benchmarks")
{
	// Convenience lambda to convert a uintptr_t to a void*
	auto Ptr = [](uintptr_t Address) { return reinterpret_cast<void*>(Address); };

	AutoRTFM::FIntervalTree IntervalTree;

	// Populates IntervalTree with a random set of intervals.
	// Returns the FTreeIntervals used to populate the IntervalTree.
	auto PopulateIntervalTree = [&]() -> FTreeIntervals
	{
		const FTreeIntervals Intervals = BuildIntervals(/* Seed */ 1234, /* MaxUsed */ 10'000);
		for (FInterval Interval : Intervals.Used)
		{
			IntervalTree.Insert(Ptr(Interval.Start), Interval.Size());
		}
		return Intervals;
	};

	BENCHMARK_ADVANCED("Insert")(Catch::Benchmark::Chronometer Meter)
	{
		const std::vector<FInterval> Intervals = PopulateIntervalTree().Used;
		Meter.measure([&]
		{
			for (FInterval Interval : Intervals)
			{
				IntervalTree.Insert(Ptr(Interval.Start), Interval.Size());
			}
		});
	};

	// Populates IntervalTree with a random set of intervals.
	// If bUsed is true, returns a random set of addresses in those intervals,
	// otherwise a random set of addresses outside of those intervals.
	auto PopulateIntervalTreeAndPickAddresses = [&](bool bUsed) -> std::vector<void*>
	{
		std::mt19937 Rand(/* Seed */ 4242);
		
		const std::vector<FInterval> Intervals = bUsed ? PopulateIntervalTree().Used : PopulateIntervalTree().Free;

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
		std::vector<void*> Addresses = PopulateIntervalTreeAndPickAddresses(/* bUsed */ true);
		Meter.measure([&]
		{
			for (void* Address : Addresses)
			{
				IntervalTree.Contains(Address, 4);
			}
		});
	};

	BENCHMARK_ADVANCED("Contains.Free")(Catch::Benchmark::Chronometer Meter)
	{
		std::vector<void*> Addresses = PopulateIntervalTreeAndPickAddresses(/* bUsed */ false);
		Meter.measure([&]
		{
			for (void* Address : Addresses)
			{
				IntervalTree.Contains(Address, 4);
			}
		});
	};

	BENCHMARK_ADVANCED("Merge")(Catch::Benchmark::Chronometer Meter)
	{
		PopulateIntervalTree();
		AutoRTFM::FIntervalTree OtherIntervalTree;
		{
			const FTreeIntervals Intervals = BuildIntervals(/* Seed */ 1234, /* MaxUsed */ 10'000);
			for (FInterval Interval : Intervals.Used)
			{
				OtherIntervalTree.Insert(Ptr(Interval.Start), Interval.Size());
			}
		}

		Meter.measure([&]
		{
			IntervalTree.Merge(OtherIntervalTree);
		});
	};
}
