// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::Editor::DataStorage::Tests::Private
{
	bool Compare(const UE::Editor::DataStorage::FRowHandleArray& Array, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows)
	{
		using namespace UE::Editor::DataStorage;

		FRowHandleArrayView StoredRows = Array.GetRows();
		if (StoredRows.Num() == Rows.Num())
		{
			const RowHandle* StoredFront = StoredRows.GetData();
			const RowHandle* Front = Rows.GetData();
			int32 Count = Rows.Num();

			for (int32 Counter = 0; Counter < Count; ++Counter)
			{
				if (*StoredFront++ != *Front++)
				{
					return false;
				}
			}

			return true;
		}
		else
		{
			return false;
		}
	}

	static bool VerifyIsSorted(const UE::Editor::DataStorage::FRowHandleArray& Array)
	{
		using namespace UE::Editor::DataStorage;

		const RowHandle* Previous = Array.GetRows().GetData();
		const RowHandle* Front = Previous + 1;
		const RowHandle* End = Previous + Array.GetRows().Num();
		while (Front < End)
		{
			if (*Previous > *Front)
			{
				return false;
			}
			++Previous;
			++Front;
		}
		return true;
	}

	static bool VerifyIsUnique(const UE::Editor::DataStorage::FRowHandleArray& Array)
	{
		using namespace UE::Editor::DataStorage;

		const RowHandle* Begin = Array.GetRows().GetData();
		const RowHandle* Previous = Begin;
		const RowHandle* Front = Begin + 1;
		const RowHandle* End = Begin + Array.GetRows().Num();
		while (Front < End)
		{
			if (*Previous == *Front)
			{
				return false;
			}
			++Previous;
			++Front;
		}
		return true;
	}
}

TEST_CASE_NAMED(FRowHandleArray_Tests, "Editor::DataStorage::Row Handle Array (FRowHandleArray)", "[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Tests::Private;

	SECTION("Empty array")
	{
		FRowHandleArray Array;
		CHECK_MESSAGE(TEXT("Default for rows is not empty."), Array.GetRows().IsEmpty());
		CHECK_MESSAGE(TEXT("Empty arrays should be considered sorted."), Array.IsSorted());
	}

	SECTION("Add first row")
	{
		FRowHandleArray Array;
		Array.Add(1);
		CHECK_MESSAGE(TEXT("Array still empty after adding row."), !Array.GetRows().IsEmpty());
		CHECK_MESSAGE(TEXT("Arrays with one element should be considered sorted."), Array.IsSorted());
	}

	SECTION("Add second row with higher number")
	{
		FRowHandleArray Array;
		Array.Add(1);
		Array.Add(2);

		CHECK_MESSAGE(TEXT("Array still empty after adding row."), !Array.GetRows().IsEmpty());
		CHECK_MESSAGE(TEXT("Arrays should be sorted."), Array.IsSorted());
	}

	SECTION("Add second row with lower number")
	{
		FRowHandleArray Array;
		Array.Add(2);
		Array.Add(1);

		CHECK_MESSAGE(TEXT("Array still empty after adding row."), !Array.GetRows().IsEmpty());
		CHECK_MESSAGE(TEXT("Arrays should not be sorted."), !Array.IsSorted());
	}

	SECTION("Append sorted list with unique higher values")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 2, 3 }, 
			FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));

		FRowHandleArrayView NewValues({ 4, 5, 6 },
			FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique);

		Array.Append(NewValues);
		
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 3, 4, 5, 6 }));
		CHECK_MESSAGE(TEXT("Arrays should be sorted."), Array.IsSorted());
		CHECK_MESSAGE(TEXT("Arrays should be unique."), Array.IsUnique());
	}

	SECTION("Append sorted list with overlapping higher values")
	{
		using namespace UE::Editor::DataStorage::Tests::Private;

		FRowHandleArray Array(FRowHandleArrayView({ 1, 2, 3 },
			FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));

		FRowHandleArrayView NewValues({ 3, 4, 5 },
			FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique);

		Array.Append(NewValues);

		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 3, 3, 4, 5 }));
		CHECK_MESSAGE(TEXT("Arrays should be sorted."), Array.IsSorted());
		CHECK_MESSAGE(TEXT("Arrays should not be unique."), !Array.IsUnique());
	}

	SECTION("Append sorted list with unsorted higher values")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 2, 3 },
			FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));

		FRowHandleArrayView NewValues({ 5, 7, 6 }, FRowHandleArrayView::EFlags::IsUnique);

		Array.Append(NewValues);

		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 3, 5, 7, 6 }));
		CHECK_MESSAGE(TEXT("Arrays should not be sorted."), !Array.IsSorted());
		CHECK_MESSAGE(TEXT("Arrays should not be unique."), !Array.IsUnique());
	}

	SECTION("Sort array low bits")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 3, 1, 2 }, FRowHandleArrayView::EFlags::IsUnique));

		Array.Sort();

		CHECK_MESSAGE(TEXT("List incorrectly sorted."), Compare(Array, {1, 2, 3}));
	}

	SECTION("Sort array high bits")
	{
		FRowHandleArray Array(FRowHandleArrayView(
			{
				0xaabbccdd00112233,
				0xeeff998800112233,
				0x9988776600112233
			}, FRowHandleArrayView::EFlags::IsUnique));

		Array.Sort();

		CHECK_MESSAGE(TEXT("List incorrectly sorted."), Compare(Array, 
			{
				0x9988776600112233,
				0xaabbccdd00112233,
				0xeeff998800112233
			}));
	}

	SECTION("Sort array")
	{
		FRowHandleArray Array(FRowHandleArrayView(
			{
				0xaabbccdd00112233,
				0xeeff998800887766,
				0x9988776600443322
			}, FRowHandleArrayView::EFlags::IsUnique));

		Array.Sort();

		CHECK_MESSAGE(TEXT("List incorrectly sorted."), Compare(Array,
			{
				0x9988776600443322,
				0xaabbccdd00112233,
				0xeeff998800887766
			}));
	}

	SECTION("Make unique for empty array.")
	{
		FRowHandleArray Array;
		Array.MakeUnique();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
	}

	SECTION("Make unique for array with single value.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.MakeUnique();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 1 }));
	}

	SECTION("Make unique for array with single duplicated value.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 1 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeUnique();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 1 }));
	}

	SECTION("Make unique for array with no duplicates.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 2, 3 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.MakeUnique();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 1, 2, 3 }));
	}

	SECTION("Make unique for array with 1 duplicate.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 2, 2, 3 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeUnique();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 1, 2, 3 }));
	}

	SECTION("Make unique for array with multiple duplicates.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 1, 1, 2, 2, 3, 3, 3, 4, 5, 6, 6, 6 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeUnique();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 1, 2, 3, 4, 5, 6 }));
	}

	SECTION("Make unique for array with large random values.")
	{
		constexpr SIZE_T Count = 2000000;
		FRandomStream Rand(0x8762ebf2);
		FRowHandleArray Array;
		Array.Reserve(Count);
		for (SIZE_T Counter = 0; Counter < Count; ++Counter)
		{
			Array.Add(static_cast<RowHandle>(Rand.RandRange(0, 2048)) << 32 | Rand.RandRange(0, 2048));
		}

		Array.Sort();
		Array.MakeUnique();
		
		CHECK_MESSAGE(TEXT("Array expected to be sorted."), VerifyIsSorted(Array));
		CHECK_MESSAGE(TEXT("Array expected to be unique."), VerifyIsUnique(Array));
	}

	SECTION("Make intersection for empty array.")
	{
		FRowHandleArray Array;
		Array.MakeIntersection();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array is expected to be empty."), Array.IsEmpty());
	}

	SECTION("Make intersection for array with one value.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeIntersection();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array is expected to be empty."), Array.IsEmpty());
	}

	SECTION("Make intersection for array with one duplicate at the start.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 1, 2, 3 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeIntersection();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 1 }));
	}

	SECTION("Make intersection for array with one duplicate at the end value.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 2, 3, 3 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeIntersection();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 3 }));
	}

	SECTION("Make intersection for array with several double and unique values.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 2, 2, 3, 4, 4, 5 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeIntersection();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 2, 4 }));
	}


	SECTION("Make v for array with several double and unique values at the start and end.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 1, 2, 3, 3, 4, 5, 5 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeIntersection();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 1, 3, 5 }));
	}

	SECTION("Make intersection for array with the same value more than twice.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 2, 2, 2, 2, 3 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeIntersection();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 2 }));
	}

	SECTION("Make intersection for array with the same value more than twice at the start.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 1, 1, 1, 2, 3 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeIntersection();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 1 }));
	}

	SECTION("Make intersection for array with the same value more than twice at the end.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 2, 3, 3, 3, 3 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeIntersection();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 3 }));
	}

	SECTION("Make intersection for array with several values that appear more than twice at the start and end.")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 1, 1, 1, 2, 3, 3, 4, 5, 5, 5, 5, 5 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.MakeIntersection();
		CHECK_MESSAGE(TEXT("Array expected to be unique."), Array.IsUnique());
		CHECK_MESSAGE(TEXT("Unique array isn't matching expected results."), Compare(Array, { 1, 3, 5 }));
	}

	SECTION("Sorted merge, no duplicates, addition fully merged, without space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.Shrink();
		Array.SortedMerge(FRowHandleArrayView({ 1, 3, 5, 7 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 3, 4, 5, 6, 7 }));
	}

	SECTION("Sorted merge, no duplicates, addition fully merged, with space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 3, 5 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.Reserve(7);
		Array.SortedMerge(FRowHandleArrayView({ 2, 4, 6, 7 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 3, 4, 5, 6, 7 }));
	}
	
	SECTION("Sorted merge, no duplicates, addition remaining, without space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 1, 3, 5 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.Shrink();
		Array.SortedMerge(FRowHandleArrayView({ 2, 4, 6, 7 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 3, 4, 5, 6, 7 }));
	}

	SECTION("Sorted merge, no duplicates, addition remaining, with space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.Reserve(7);
		Array.SortedMerge(FRowHandleArrayView({ 1, 3, 5, 7 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 3, 4, 5, 6, 7 }));
	}

	SECTION("Sorted merge, with duplicate, without space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.Shrink();
		Array.SortedMerge(FRowHandleArrayView({ 1, 4, 5, 7 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 4, 4, 5, 6, 7 }));
	}

	SECTION("Sorted merge, with duplicate, with space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.Reserve(7);
		Array.SortedMerge(FRowHandleArrayView({ 1, 4, 5, 7 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 4, 4, 5, 6, 7 }));
	}

	SECTION("Sorted merge, with duplicates on source, without space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.Shrink();
		Array.SortedMerge(FRowHandleArrayView({ 1, 4, 5, 7 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 4, 4, 4, 5, 6, 7 }));
	}

	SECTION("Sorted merge, with duplicates in source, with space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.Reserve(7);
		Array.SortedMerge(FRowHandleArrayView({ 1, 4, 5, 7 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 4, 4, 4, 5, 6, 7 }));
	}

	SECTION("Sorted merge, with duplicates on merge, without space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.Shrink();
		Array.SortedMerge(FRowHandleArrayView({ 1, 4, 4, 5, 7 }, FRowHandleArrayView::EFlags::IsSorted));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 4, 4, 4, 5, 6, 7 }));
	}

	SECTION("Sorted merge, with duplicates in merge, with space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.Reserve(7);
		Array.SortedMerge(FRowHandleArrayView({ 1, 4, 4, 5, 7 }, FRowHandleArrayView::EFlags::IsSorted));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 4, 4, 4, 5, 6, 7 }));
	}

	SECTION("Sorted merge, with duplicates in both, without space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.Shrink();
		Array.SortedMerge(FRowHandleArrayView({ 1, 4, 4, 5, 7 }, FRowHandleArrayView::EFlags::IsSorted));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 4, 4, 4, 4, 5, 6, 7 }));
	}

	SECTION("Sorted merge, with duplicates in both, with space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted));
		Array.Reserve(7);
		Array.SortedMerge(FRowHandleArrayView({ 1, 4, 4, 5, 7 }, FRowHandleArrayView::EFlags::IsSorted));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 1, 2, 4, 4, 4, 4, 5, 6, 7 }));
	}

	SECTION("Sorted merge, all duplicates, without space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.Shrink();
		Array.SortedMerge(FRowHandleArrayView({ 2, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 2, 2, 4, 4, 6, 6 }));
	}

	SECTION("Sorted merge, all duplicates, with space")
	{
		FRowHandleArray Array(FRowHandleArrayView({ 2, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		Array.Reserve(6);
		Array.SortedMerge(FRowHandleArrayView({ 2, 4, 6 }, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, { 2, 2, 4, 4, 6, 6 }));
	}

	SECTION("Sorted merge, random range, without space")
	{
		constexpr SIZE_T Count = 128;
		FRandomStream Rand(0xdeadbeef);
		TArray<RowHandle> TestRange;
		TestRange.Reserve(Count);
		for (SIZE_T Counter = 0; Counter < Count; ++Counter)
		{
			TestRange.Add(Rand.GetUnsignedInt());
		}
		
		TConstArrayView<RowHandle> Source(TestRange.GetData(), 52);
		FRowHandleArray Array(FRowHandleArrayView(Source, FRowHandleArrayView::EFlags::None));
		Array.Sort();
		Array.Shrink();

		TConstArrayView<RowHandle> Merge(TestRange.GetData() + 52, Count - 52);
		FRowHandleArray MergeArray(FRowHandleArrayView(Merge, FRowHandleArrayView::EFlags::None));
		MergeArray.Sort();

		Array.SortedMerge(MergeArray);
		
		TestRange.Sort();
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, TestRange));
	}

	SECTION("Sorted merge, random range, with space")
	{
		constexpr SIZE_T Count = 128;
		FRandomStream Rand(0xdeadbeef);
		TArray<RowHandle> TestRange;
		TestRange.Reserve(Count);
		for (SIZE_T Counter = 0; Counter < Count; ++Counter)
		{
			TestRange.Add(Rand.GetUnsignedInt());
		}
		
		TConstArrayView<RowHandle> Source(TestRange.GetData(), 52);
		FRowHandleArray Array(FRowHandleArrayView(Source, FRowHandleArrayView::EFlags::None));
		Array.Sort();
		Array.Reserve(Count);

		TConstArrayView<RowHandle> Merge(TestRange.GetData() + 52, Count - 52);
		FRowHandleArray MergeArray(FRowHandleArrayView(Merge, FRowHandleArrayView::EFlags::None));
		MergeArray.Sort();
		
		Array.SortedMerge(MergeArray);
		
		TestRange.Sort();
		CHECK_MESSAGE(TEXT("Sorted merge not correct."), Compare(Array, TestRange));
	}
}

#endif // #if WITH_TESTS
