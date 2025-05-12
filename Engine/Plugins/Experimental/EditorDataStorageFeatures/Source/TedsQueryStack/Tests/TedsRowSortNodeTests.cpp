// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "Algo/StableSort.h"
#include "Elements/Common/EditorDataStorageFeatures.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Math/UnrealMathUtility.h"
#include "Sorting/SortTasks.h"
#include "Tests/TestHarnessAdapter.h"
#include "Templates/SharedPointer.h"

namespace UE::Editor::DataStorage::Testing
{
	class FSimpleColumnSorter : public FColumnSorterInterface
	{
	public:
		virtual ESortType GetSortType() const override
		{
			return ESortType::HybridSort;
		}

		virtual FText GetShortName() const override
		{
			return FText::GetEmpty();
		}

		virtual int32 Compare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const override
		{
			return Left < Right ? -1 : (Left > Right ? 1 : 0);

		}

		virtual FPrefixInfo CalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			return FPrefixInfo
			{
				.Prefix = Row,
				.bHasRemainingBytes = false
			};
		}
	};

	class FPrefixExpandedColumnSorter : public FSimpleColumnSorter
	{
	public:
		virtual FPrefixInfo CalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			return FPrefixInfo
			{
				.Prefix = static_cast<uint8>(Row >> (56 - ByteIndex)),
				.bHasRemainingBytes = (ByteIndex < 56)
			};
		}
	};

	class FPrefixVariableLengthColumnSorter : public FSimpleColumnSorter
	{
	public:
		virtual FPrefixInfo CalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			bool bHasRemainingBytes = ByteIndex < static_cast<uint8>(Row & 255);
			return FPrefixInfo
			{
				.Prefix = bHasRemainingBytes ? (Row >> 8) : 0,
				.bHasRemainingBytes = bHasRemainingBytes
			};
		}
	};

	class FStringCompareColumnSorter : public FSimpleColumnSorter
	{
	public:
		TArray<FString> Strings;

		virtual int32 Compare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const override
		{
			return Strings[static_cast<int32>(Left)].Compare(Strings[static_cast<int32>(Right)]);
		}
	};

	void RunTasks(UE::Editor::DataStorage::QueryStack::Sorting::FSortTasks& Tasks, bool bIterative)
	{
		if (bIterative)
		{
			uint64 StartTime = FPlatformTime::Cycles64();
			while (FTimespan(FPlatformTime::Cycles64() - StartTime) < FTimespan::FromSeconds(30) && Tasks.HasRemainingTasks())
			{
				Tasks.Update(FTimespan::FromMilliseconds(10));
			}
		}
		else
		{
			Tasks.Update(FTimespan::FromSeconds(30));
		}
		
		if (Tasks.HasRemainingTasks())
		{
			FString Message = TEXT("Tasks ran, but after 30 seconds there was still remaining work.\n");
			Tasks.PrintRemainingTaskList(Message);
			CHECK_MESSAGE(*Message, false);
		}
	}

	bool CompareRows(TConstArrayView<RowHandle> Source, TConstArrayView<RowHandle> Compare)
	{
		int32 Count = Source.Num();
		if (Count == Compare.Num())
		{
			const RowHandle* SourceIt = Source.GetData();
			const RowHandle* CompareIt = Compare.GetData();
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (*SourceIt++ != *CompareIt++)
				{
					return false;
				}
			}
			return true;
		}
		return false;
	}
}

TEST_CASE_NAMED(TEDS_QueryStack_RowSortNode_SortTasks_Tests, "Editor::DataStorage::QueryStack::FRowSortNode::FSortTasks", "[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Testing;
	using namespace UE::Editor::DataStorage::QueryStack::Sorting;
	
	TSharedPtr<FSimpleColumnSorter> SimpleSorter = MakeShared<FSimpleColumnSorter>();
	
	if (const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		SECTION("Radix sort")
		{
			TArray<RowHandle> Array = { 1, 3, 5, 2, 4, 6 };
			
			TArray<FPrefix> Prefixes;
			Prefixes.AddUninitialized(Array.Num());
			
			FSortTasks Tasks;
			Tasks.CollectPrefixes(Prefixes, Array, *Storage, SimpleSorter, 6);
			Tasks.AddBarrier();
			Tasks.RadixSortPrefixes(Prefixes);
			Tasks.AddBarrier();
			Tasks.CopyPrefixesToRowHandleArray(Array, Prefixes);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, { 1, 2, 3, 4, 5, 6 }));
		}

		SECTION("Comparative sort")
		{
			TSharedPtr<FStringCompareColumnSorter> StringSorter = MakeShared<FStringCompareColumnSorter>();
			StringSorter->Strings.Emplace(TEXT("AAB"));
			StringSorter->Strings.Emplace(TEXT("ABB"));
			StringSorter->Strings.Emplace(TEXT("CBBEE"));
			StringSorter->Strings.Emplace(TEXT("D"));
			StringSorter->Strings.Emplace(TEXT("BDE"));
			StringSorter->Strings.Emplace(TEXT("ABBA"));
			TArray<RowHandle> Array = { 0, 1, 2, 3, 4, 5 };

			FSortTasks Tasks;
			Tasks.ComparativeSortRowHandleRanges(Array, *Storage, StringSorter, 6);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, { 0, 1, 5, 4, 2, 3 }));
		}

		SECTION("Merge sort - Equal range")
		{
			TArray<RowHandle> Array = { 1, 3, 5, 2, 4, 6 };
			TArray<RowHandle> Scratch;
			Scratch.AddUninitialized(6);

			FSortTasks Tasks;
			Tasks.MergeSortedAdjacentRanges(Array, Scratch, *Storage, SimpleSorter, 3);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, { 1, 2, 3, 4, 5, 6 }));
		}

		SECTION("Merge sort - Right fits in single left slot")
		{
			TArray<RowHandle> Array = { 1, 7, 9, 2, 4, 6 };
			TArray<RowHandle> Scratch;
			Scratch.AddUninitialized(6);

			FSortTasks Tasks;
			Tasks.MergeSortedAdjacentRanges(Array, Scratch, *Storage, SimpleSorter, 3);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, { 1, 2, 4, 6, 7, 9 }));
		}

		SECTION("Merge sort - Uneven split")
		{
			TArray<RowHandle> Array = { 1, 3, 5, 7, 2, 4};
			TArray<RowHandle> Scratch;
			Scratch.AddUninitialized(6);

			FSortTasks Tasks;
			Tasks.MergeSortedAdjacentRanges(Array, Scratch, *Storage, SimpleSorter, 4);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, { 1, 2, 3, 4, 5, 7 }));
		}

		SECTION("Bucketize Range - Single prefix")
		{
			TArray<RowHandle> Array = 
			{ 
				0x0101, 
				0x0203, 
				0x0105, 
				0x0107, 
				0x0202, 
				0x0104
			};
			TArray<FPrefix> Prefixes;
			TArray<FPrefix> PrefixesShadow;
			Prefixes.AddUninitialized(Array.Num());
			PrefixesShadow.AddUninitialized(Array.Num());

			FSortTasks Tasks;
			Tasks.CollectPrefixes(Prefixes, Array, *Storage, SimpleSorter, 6);
			Tasks.AddBarrier();
			Tasks.BucketizeRange(Array, Prefixes, PrefixesShadow, SimpleSorter, *Storage, 6, 0);
			RunTasks(Tasks, true);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, 
				{ 
					0x0101,
					0x0104,
					0x0105,
					0x0107,
					0x0202,
					0x0203
				}));
		}

		SECTION("Bucketize Range - Multiple prefixes")
		{
			TArray<RowHandle> Array =
			{
				0x0101,
				0x0203,
				0x0105,
				0x0107,
				0x0202,
				0x0104
			};
			TArray<FPrefix> Prefixes;
			TArray<FPrefix> PrefixesShadow;
			Prefixes.AddUninitialized(Array.Num());
			PrefixesShadow.AddUninitialized(Array.Num());

			TSharedPtr<FPrefixExpandedColumnSorter> PrefixExpandedSorter = MakeShared<FPrefixExpandedColumnSorter>();
			FSortTasks Tasks;
			Tasks.CollectPrefixes(Prefixes, Array, *Storage, PrefixExpandedSorter, 6);
			Tasks.AddBarrier();
			Tasks.BucketizeRange(Array, Prefixes, PrefixesShadow, PrefixExpandedSorter, *Storage, 6, 0);
			RunTasks(Tasks, true);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array,
				{
					0x0101,
					0x0104,
					0x0105,
					0x0107,
					0x0202,
					0x0203
				}));
		}

		SECTION("Bucketize Range - Variable prefix length")
		{
			TArray<RowHandle> Array =
			{
				0x1108,
				0x2218,
				0x1118,
				0x1128,
				0x2210,
				0x1120
			};
			TArray<FPrefix> Prefixes;
			TArray<FPrefix> PrefixesShadow;
			Prefixes.AddUninitialized(Array.Num());
			PrefixesShadow.AddUninitialized(Array.Num());

			TSharedPtr<FPrefixVariableLengthColumnSorter> PrefixExpandedSorter = MakeShared<FPrefixVariableLengthColumnSorter>();
			FSortTasks Tasks;
			Tasks.CollectPrefixes(Prefixes, Array, *Storage, PrefixExpandedSorter, 6);
			Tasks.AddBarrier();
			Tasks.BucketizeRange(Array, Prefixes, PrefixesShadow, PrefixExpandedSorter, *Storage, 6, 0);
			RunTasks(Tasks, true);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array,
				{
					0x1108,
					0x1118,
					0x1120,
					0x1128,
					0x2210,
					0x2218
				}));
		}

		auto BucketizeRangeLargeNumber = [this, Storage](bool bWithComparisons)
			{
				constexpr int32 Count = 1000;

				TArray<RowHandle> Array;
				Array.Reserve(Count);

				for (int32 Random = 0; Random < Count; ++Random)
				{
					Array.Add(FMath::Rand32());
				}

				TArray<RowHandle> Compare = Array;
				Algo::StableSort(Compare);

				TArray<FPrefix> Prefixes;
				TArray<FPrefix> PrefixesShadow;
				Prefixes.AddUninitialized(Array.Num());
				PrefixesShadow.AddUninitialized(Array.Num());

				TSharedPtr<FPrefixExpandedColumnSorter> PrefixExpandedSorter = MakeShared<FPrefixExpandedColumnSorter>();
				FSortTasks Tasks;
				Tasks.CollectPrefixes(Prefixes, Array, *Storage, PrefixExpandedSorter, 50);
				Tasks.AddBarrier();
				Tasks.BucketizeRange(Array, Prefixes, PrefixesShadow, PrefixExpandedSorter, *Storage, 50, bWithComparisons ? 50 : 0);
				RunTasks(Tasks, true);

				for (int32 Index = 0; Index < Count; ++Index)
				{
					if (Array[Index] != Compare[Index])
					{
						CHECK_MESSAGE(
							*FString::Printf(TEXT("Sorted array didn't match expectation. First conflict at index %i."), Index), 
							false);
						break;
					}
				}
			};

		SECTION("Bucketize Range - Large number, no comparisons")
		{
			BucketizeRangeLargeNumber(false);
		}

		SECTION("Bucketize Range - Large number, with comparisons")
		{
			BucketizeRangeLargeNumber(true);
		}
	}
}

#endif // #if WITH_TESTS
