// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM.h"
#include "IntervalTestUtils.h"
#include "IntervalTree.h"

template <typename T> using TIntervalTree = AutoRTFM::TIntervalTree<T>;

struct FIntervalAndData
{
	FInterval Interval;
	int Data;
};

TEST_CASE("IntervalTree")
{
	AutoRTFM::UnreachableIfClosed();

	// Convenience lambda to convert a uintptr_t to a void*
	auto Ptr = [](uintptr_t Address) { return reinterpret_cast<void*>(Address); };

	auto Insert = [Ptr](TIntervalTree<int>& Tree, uintptr_t Address, uintptr_t Size, int Data)
	{
		Tree.Insert(Ptr(Address), Size, Data);
	};

	// Checks that the interval tree has all of the expected intervals, and that Get() returns
	// the correct value for various intervals.
	auto Validate = [&] AUTORTFM_DISABLE (TIntervalTree<int>& IntervalTree, std::vector<FIntervalAndData> Expected)
	{
		std::vector<FIntervalAndData> Got;
		for (auto Entry : IntervalTree)
		{
			Got.push_back(FIntervalAndData{Entry.Interval, Entry.Data});
		}

		REQUIRE(Expected.empty() == IntervalTree.IsEmpty());
		for (size_t I = 0, N = std::min(Expected.size(), Got.size()); I < N; I++)
		{
			REQUIRE(Expected[I].Interval.Start == Got[I].Interval.Start);
			REQUIRE(Expected[I].Interval.End == Got[I].Interval.End);
			REQUIRE(Expected[I].Data == Got[I].Data);
		}
		REQUIRE(Expected.size() == Got.size());
		for (size_t Index = 0; Index < Expected.size(); Index++)
		{
			const FIntervalAndData Entry = Expected[Index];
			const bool bTouchingPrev = Index > 0 && Expected[Index - 1].Interval.End == Entry.Interval.Start;
			const bool bTouchingNext = Index < (Expected.size() - 1) && Expected[Index + 1].Interval.Start == Entry.Interval.End;
			REQUIRE(nullptr != IntervalTree.Get(Ptr(Entry.Interval.Start), 1));
			REQUIRE(nullptr != IntervalTree.Get(Ptr(Entry.Interval.Start), Entry.Interval.Size()));
			REQUIRE(bTouchingPrev == (nullptr != IntervalTree.Get(Ptr(Entry.Interval.Start - 1), 1)));
			REQUIRE(bTouchingNext == (nullptr != IntervalTree.Get(Ptr(Entry.Interval.End), 1)));
		}
	};

	TIntervalTree<int> IntervalTree;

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
			TIntervalTree<int> IntervalTreeB;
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
			TIntervalTree<int> IntervalTreeB;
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
			TIntervalTree<int> IntervalTreeB;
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
				REQUIRE(nullptr == IntervalTree.Get(Ptr(FreeInterval.Start), FreeInterval.Size()));
				REQUIRE(nullptr == IntervalTree.Get(Ptr(FreeInterval.Start), 1));
				REQUIRE(nullptr == IntervalTree.Get(Ptr(FreeInterval.End - 1), 1));
			}
			for (const FInterval& UsedInterval : Intervals.Used)
			{
				REQUIRE(nullptr != IntervalTree.Get(Ptr(UsedInterval.Start), UsedInterval.Size()));
				REQUIRE(nullptr != IntervalTree.Get(Ptr(UsedInterval.Start), 1));
				REQUIRE(nullptr != IntervalTree.Get(Ptr(UsedInterval.End - 1), 1));
			}
		}
	}

	IntervalTree.Reset();
	Validate(IntervalTree, {});
}
