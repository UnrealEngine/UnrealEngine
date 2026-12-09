// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include <atomic>
#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "Containers/Set.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/PlatformProcess.h"
#include "Math/UnrealMathUtility.h"
#include "SortScratchTestTypes.h"
#include "Sorting/ScratchStructArray.h"
#include "Sorting/SortTasks.h"
#include "TedsRowArrayNode.h"
#include "TedsRowCopyNode.h"
#include "TedsRowSortNode.h"
#include "TedsQueryStackExecutor.h"
#include "Tests/TestHarnessAdapter.h"
#include "Templates/SharedPointer.h"

namespace UE::Editor::DataStorage::Testing
{
	/** Base for the doubles below, so it stays open for derivation where every leaf is final. */
	class FSimpleColumnSorter : public TColumnSorterInterface<FColumnSorterInterface::ESortType::HybridSort>
	{
	public:
		virtual FText GetShortName() const override { return FText::FromString(TEXT("Row handle")); }
		virtual FName GetIdentifier() const override { return "Test.RowHandle"; }

	protected:
		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const override
		{
			return Left < Right ? -1 : (Left > Right ? 1 : 0);
		}

		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			return FPrefixInfo
			{
				.Prefix = Row.AsNumber(),
				.bHasRemainingBytes = false
			};
		}
	};

	class FPrefixExpandedColumnSorter final : public FSimpleColumnSorter
	{
	public:
		virtual FText GetShortName() const override { return FText::FromString(TEXT("Row handle per byte")); }
		virtual FName GetIdentifier() const override { return "Test.RowHandlePerByte"; }

	protected:
		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			return FPrefixInfo
			{
				.Prefix = static_cast<uint8>(Row.AsNumber() >> (56 - ByteIndex)),
				.bHasRemainingBytes = (ByteIndex < 56)
			};
		}
	};

	class FPrefixVariableLengthColumnSorter final : public FSimpleColumnSorter
	{
	public:
		virtual FText GetShortName() const override { return FText::FromString(TEXT("Row handle variable length")); }
		virtual FName GetIdentifier() const override { return "Test.RowHandleVariableLength"; }

	protected:
		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			bool bHasRemainingBytes = ByteIndex < static_cast<uint8>(Row.AsNumber() & 255);
			return FPrefixInfo
			{
				.Prefix = bHasRemainingBytes ? (Row.AsNumber() >> 8) : 0,
				.bHasRemainingBytes = bHasRemainingBytes
			};
		}
	};

	class FStringCompareColumnSorter final : public FSimpleColumnSorter
	{
	public:
		TArray<FString> Strings;

		virtual FText GetShortName() const override { return FText::FromString(TEXT("String")); }
		virtual FName GetIdentifier() const override { return "Test.String"; }

	protected:
		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const override
		{
			return Strings[static_cast<int32>(Left.AsNumber())].Compare(Strings[static_cast<int32>(Right.AsNumber())]);
		}

		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			return CreateSortPrefix(ByteIndex, TSortStringView(FSortCaseInsensitive{}, Strings[static_cast<int32>(Row.AsNumber())]));
		}
	};

	template<typename SortByType>
	class FNameCompareColumnSorter final : public FSimpleColumnSorter
	{
	public:
		TArray<FName> Names;

		virtual FText GetShortName() const override { return FText::FromString(TEXT("Name")); }
		virtual FName GetIdentifier() const override { return "Test.Name"; }

	protected:
		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const override
		{
			return TSortNameView(SortByType{}, Names[static_cast<int32>(Left.AsNumber())]).Compare(Names[static_cast<int32>(Right.AsNumber())]);
		}

		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			return CreateSortPrefix(ByteIndex, TSortNameView(SortByType{}, Names[static_cast<int32>(Row.AsNumber())]));
		}
	};

	/**
	 * Everything the caching test doubles record about the calls the framework made into them. A sorter is const and its hooks
	 * run on worker threads over disjoint ranges, so these are mutable and atomic.
	 */
	struct FScratchObservations
	{
		/** Handed out by the caching pass, starting at one so a zeroed instance stays distinguishable from a cached one. */
		std::atomic<int32> NextSequence{ 1 };
		std::atomic<int32> CacheCalls{ 0 };
		std::atomic<int32> Comparisons{ 0 };
		std::atomic<bool> bUncachedScratch{ false };
		std::atomic<bool> bMismatchedRow{ false };
		std::atomic<bool> bObservedBeforeCachingFinished{ false };
	};

	/**
	 * The key a row sorts by. Zero padded and leading, so lexicographic order matches numeric order, expectations read as the
	 * row handles in order, and the first prefix pass already separates the rows rather than finding them all equal. The suffix
	 * pushes the key past the eight bytes one pass covers, so the refresh pass has a second round to do.
	 */
	FString MakeSortKey(UE::Editor::DataStorage::RowHandle Row)
	{
		return FString::Printf(TEXT("%03i_Key"), static_cast<int32>(Row.AsNumber()));
	}

	void CacheTestScratch(FScratchObservations& Observations, UE::Editor::DataStorage::RowHandle Row,
		FSortNodeTestScratch& OutScratch)
	{
		OutScratch.CachedRow = Row;
		OutScratch.Sequence = Observations.NextSequence.fetch_add(1, std::memory_order_relaxed);
		OutScratch.SortKey = MakeSortKey(Row);
		Observations.CacheCalls.fetch_add(1, std::memory_order_relaxed);
	}

	/**
	 * Checks a scratch instance against the row it arrived with. A sort that pairs the wrong slot with a row still produces an
	 * ordering, just a wrong one, so the mix-up has to be caught here rather than inferred from the result.
	 */
	void ValidateCachedScratch(FScratchObservations& Observations, int32 ExpectedRowCount,
		UE::Editor::DataStorage::RowHandle Row, const FSortNodeTestScratch& Scratch)
	{
		// Zero is what InitializeStruct leaves behind, so an instance the caching pass never reached reads as zero here.
		if (Scratch.Sequence == 0)
		{
			Observations.bUncachedScratch.store(true, std::memory_order_relaxed);
		}
		if (Scratch.CachedRow != Row)
		{
			Observations.bMismatchedRow.store(true, std::memory_order_relaxed);
		}
		// A work barrier sits between the caching pass and everything that reads it, so every row is cached before this runs.
		if (Observations.CacheCalls.load(std::memory_order_relaxed) < ExpectedRowCount)
		{
			Observations.bObservedBeforeCachingFinished.store(true, std::memory_order_relaxed);
		}
	}

	/**
	 * Hybrid caching double with no columns, so it runs against synthetic row handles that were never added to storage. Its
	 * key is long enough to span more than one prefix pass, which is what puts the refresh pass on the cached path too.
	 */
	class FCachingTestSorter final
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::HybridSort, FSortNodeTestScratch>
	{
	public:
		int32 ExpectedRowCount = 0;
		mutable FScratchObservations Observations;

		virtual FText GetShortName() const override { return FText::FromString(TEXT("Cached key")); }
		virtual FName GetIdentifier() const override { return "Test.CachedKey"; }

	protected:
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row, FSortNodeTestScratch& OutScratch) const override
		{
			CacheTestScratch(Observations, Row, OutScratch);
		}

		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, const FSortNodeTestScratch& Scratch,
			uint32 ByteIndex) const override
		{
			ValidateCachedScratch(Observations, ExpectedRowCount, Row, Scratch);
			return CreateSortPrefix(ByteIndex, TSortStringView(FSortCaseInsensitive{}, Scratch.SortKey));
		}

		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, const FSortNodeTestScratch& LeftScratch,
			RowHandle Right, const FSortNodeTestScratch& RightScratch) const override
		{
			Observations.Comparisons.fetch_add(1, std::memory_order_relaxed);
			ValidateCachedScratch(Observations, ExpectedRowCount, Left, LeftScratch);
			ValidateCachedScratch(Observations, ExpectedRowCount, Right, RightScratch);
			return LeftScratch.SortKey.Compare(RightScratch.SortKey, ESearchCase::IgnoreCase);
		}
	};

	/**
	 * Caching double whose scratch counts its own destruction, which is the only way to tell a cancelled sort cleaned up from
	 * one that abandoned its storage.
	 */
	class FLifetimeScratchTestSorter final
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::HybridSort, FScratchArrayTestLifetime>
	{
	public:
		virtual FText GetShortName() const override { return FText::FromString(TEXT("Counted scratch")); }
		virtual FName GetIdentifier() const override { return "Test.CountedScratch"; }

	protected:
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row,
			FScratchArrayTestLifetime& OutScratch) const override
		{
			OutScratch.Value = static_cast<int32>(Row.AsNumber());
		}

		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row,
			const FScratchArrayTestLifetime& Scratch, uint32 ByteIndex) const override
		{
			return CreateSortPrefix(ByteIndex, Scratch.Value);
		}

		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, const FScratchArrayTestLifetime& LeftScratch,
			RowHandle Right, const FScratchArrayTestLifetime& RightScratch) const override
		{
			return LeftScratch.Value < RightScratch.Value ? -1 : (LeftScratch.Value > RightScratch.Value ? 1 : 0);
		}
	};

	/**
	 * Checks that a sorter declaring no scratch type is driven through the hooks that take none. Counting the calls is all that
	 * is needed: the framework picks which pair to call once at setup from GetScratchType, so a sorter routed to the cached pair
	 * instead would leave this at zero. The cached pair can't be watched directly from here, since every specialization seals it
	 * and answers it with an assert, and this counter is what fails first and without taking the test process down.
	 */
	class FScratchUseProbeSorter final : public TColumnSorterInterface<FColumnSorterInterface::ESortType::HybridSort>
	{
	public:
		mutable std::atomic<int32> HookCalls{ 0 };

		virtual FText GetShortName() const override { return FText::FromString(TEXT("Scratch use probe")); }
		virtual FName GetIdentifier() const override { return "Test.ScratchUseProbe"; }

	protected:
		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const override
		{
			HookCalls.fetch_add(1, std::memory_order_relaxed);
			return Left < Right ? -1 : (Left > Right ? 1 : 0);
		}

		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			HookCalls.fetch_add(1, std::memory_order_relaxed);
			return FPrefixInfo
			{
				.Prefix = Row.AsNumber(),
				.bHasRemainingBytes = false
			};
		}
	};

	/**
	 * Fixed size only double with no columns. Hands out one byte of the row handle per pass, the same shape as
	 * FPrefixExpandedColumnSorter, so the bucketize path has several rounds of refreshing to do rather than resolving
	 * everything in the first. Nothing in the tree returns this sort type, so SetupFixedSizeOnly runs from here alone.
	 */
	class FFixedSizeOnlyTestSorter final : public TColumnSorterInterface<FColumnSorterInterface::ESortType::FixedSizeOnly>
	{
	public:
		virtual FText GetShortName() const override { return FText::FromString(TEXT("Fixed size only key")); }
		virtual FName GetIdentifier() const override { return "Test.FixedSizeOnlyKey"; }

	protected:
		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			return FPrefixInfo
			{
				.Prefix = static_cast<uint64>(static_cast<uint8>(Row.AsNumber() >> (56 - ByteIndex))),
				.bHasRemainingBytes = ByteIndex < 56
			};
		}
	};

	/**
	 * Packs the whole row handle into one prefix, which is what a fixed size 64 sorter is: a key that needs no second byte and so
	 * never asks for a refresh. The node sorts these either with a single radix task or, when there are too many rows for one task
	 * to fit a budget, through the bucketize pipeline, and both have to produce the same order.
	 */
	class FFixedSize64TestSorter final : public TColumnSorterInterface<FColumnSorterInterface::ESortType::FixedSize64>
	{
	public:
		virtual FText GetShortName() const override { return FText::FromString(TEXT("Fixed size 64 key")); }
		virtual FName GetIdentifier() const override { return "Test.FixedSize64Key"; }

	protected:
		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			return FPrefixInfo
			{
				.Prefix = Row.AsNumber(),
				.bHasRemainingBytes = false
			};
		}
	};

	/** The same, reading its byte out of the scratch, which is the combination SetupFixedSizeOnly's caching branch takes. */
	class FCachingFixedSizeOnlyTestSorter final
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::FixedSizeOnly, FSortNodeTestScratch>
	{
	public:
		int32 ExpectedRowCount = 0;
		mutable FScratchObservations Observations;

		virtual FText GetShortName() const override { return FText::FromString(TEXT("Cached fixed size only key")); }
		virtual FName GetIdentifier() const override { return "Test.CachedFixedSizeOnlyKey"; }

	protected:
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row, FSortNodeTestScratch& OutScratch) const override
		{
			CacheTestScratch(Observations, Row, OutScratch);
		}

		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, const FSortNodeTestScratch& Scratch,
			uint32 ByteIndex) const override
		{
			ValidateCachedScratch(Observations, ExpectedRowCount, Row, Scratch);
			return FPrefixInfo
			{
				.Prefix = static_cast<uint64>(static_cast<uint8>(Scratch.CachedRow.AsNumber() >> (56 - ByteIndex))),
				.bHasRemainingBytes = ByteIndex < 56
			};
		}
	};

	/**
	 * Comparative double with no columns. Nothing in the tree returns ESortType::ComparativeSort, so SetupComparativeSort and
	 * the merge behind it run from here and nowhere else.
	 */
	class FComparativeTestSorter final : public TColumnSorterInterface<FColumnSorterInterface::ESortType::ComparativeSort>
	{
	public:
		virtual FText GetShortName() const override { return FText::FromString(TEXT("Comparative key")); }
		virtual FName GetIdentifier() const override { return "Test.ComparativeKey"; }

	protected:
		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const override
		{
			return MakeSortKey(Left).Compare(MakeSortKey(Right), ESearchCase::IgnoreCase);
		}
	};

	/** Caching comparative double, the only route to the FSortRow instantiations of the comparative sort and merge tasks. */
	class FCachingComparativeTestSorter final
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::ComparativeSort, FSortNodeTestScratch>
	{
	public:
		int32 ExpectedRowCount = 0;
		mutable FScratchObservations Observations;

		virtual FText GetShortName() const override { return FText::FromString(TEXT("Cached comparative key")); }
		virtual FName GetIdentifier() const override { return "Test.CachedComparativeKey"; }

	protected:
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row, FSortNodeTestScratch& OutScratch) const override
		{
			CacheTestScratch(Observations, Row, OutScratch);
		}

		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, const FSortNodeTestScratch& LeftScratch,
			RowHandle Right, const FSortNodeTestScratch& RightScratch) const override
		{
			Observations.Comparisons.fetch_add(1, std::memory_order_relaxed);
			ValidateCachedScratch(Observations, ExpectedRowCount, Left, LeftScratch);
			ValidateCachedScratch(Observations, ExpectedRowCount, Right, RightScratch);
			return LeftScratch.SortKey.Compare(RightScratch.SortKey, ESearchCase::IgnoreCase);
		}
	};

	void RunTasks(UE::Editor::DataStorage::QueryStack::Sorting::FSortTasks& Tasks, bool bIterative)
	{
		// Normally this function should return in milliseconds, but if there are bugs it could lead to tasks with infinite
		// regression. To prevent users and/or the build machine from being stuck forever or until some large time out, this
		// test fails if it hasn't been completed in 30 seconds.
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
		CHECK_MESSAGE(TEXT("Not all tasks completed in time"), !Tasks.HasRemainingTasks());
	}

	void UpdateNode(
		UE::Editor::DataStorage::ICoreProvider& DataStorage, const TSharedPtr<UE::Editor::DataStorage::QueryStack::FRowSortNode>& Node)
	{
		using namespace UE::Editor::DataStorage::QueryStack;
		FExplicitCooperativeExecutor Executor("RowSortNodeTestExecutor", Node);
		
		uint64 StartTime = FPlatformTime::Cycles64();
		do
		{
			Executor.Update(FTimespan::FromMilliseconds(10));
		} while (FTimespan(FPlatformTime::Cycles64() - StartTime) < FTimespan::FromSeconds(5) && Node->IsSorting());
		CHECK_MESSAGE(TEXT("Sorting didn't complete in time"), !Node->IsSorting());
	}

	/**
	 * Drops what earlier sorts measured for a double, so a node built with it calibrates from nothing. Metrics are keyed on the
	 * sorter's identifier and live for the process, so a section that ran before would otherwise size this one's tasks.
	 */
	void ResetSorterMetrics(const TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>& Sorter)
	{
		UE::Editor::DataStorage::QueryStack::Sorting::FSorterMetrics::FindOrAdd(Sorter->GetIdentifier())->Reset();
	}

	/**
	 * Makes an operation of one kind read as ruinously expensive, so the batch size the node solves for it comes out at its lower
	 * bound and the work is cut into as many tasks as it can be. A measured cost is the only input a batch size has, so seeding one
	 * is how a test asks for small batches. What a sort measures for itself replaces this, so a second sort wanting the same has to
	 * be seeded again.
	 */
	void SeedSmallestBatchSize(const TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>& Sorter,
		UE::Editor::DataStorage::QueryStack::Sorting::EBatchKind Kind)
	{
		// A millisecond an operation, against budgets that are a few milliseconds in total, so a single operation already outlasts
		// the share one task may take however much time the test happens to run with.
		constexpr double NanosecondsPerOperation = 1000000.0;
		UE::Editor::DataStorage::QueryStack::Sorting::FSorterMetrics::FindOrAdd(Sorter->GetIdentifier())
			->SetOperationCost(Kind, NanosecondsPerOperation);
	}

	/**
	 * Row handles in a deliberately unsorted order. Stepping by a stride coprime with Count visits every value exactly once,
	 * so the result is a permutation without needing a random source and a failure reproduces on the next run.
	 */
	TArray<RowHandle> MakeShuffledRows(int32 Count)
	{
		constexpr int32 Stride = 7;
		checkf(Count % Stride != 0, TEXT("A row count that's a multiple of %i wouldn't produce a permutation."), Stride);

		TArray<RowHandle> Rows;
		Rows.Reserve(Count);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Rows.Add(static_cast<RowHandle>((Index * Stride + 3) % Count));
		}
		return Rows;
	}

	/** The doubles all key off the row handle, so a correctly sorted result is the handles in ascending order. */
	bool AreRowsAscending(TConstArrayView<RowHandle> Rows)
	{
		for (int32 Index = 1; Index < Rows.Num(); ++Index)
		{
			if (Rows[Index - 1] >= Rows[Index])
			{
				return false;
			}
		}
		return true;
	}

	void CheckScratchObservations(const FScratchObservations& Observations, int32 ExpectedRowCount)
	{
		CHECK_MESSAGE(TEXT("The caching pass didn't run for every row."),
			Observations.CacheCalls.load(std::memory_order_relaxed) == ExpectedRowCount);
		CHECK_MESSAGE(TEXT("A comparison or prefix call was handed a scratch instance the caching pass never filled."),
			!Observations.bUncachedScratch.load(std::memory_order_relaxed));
		CHECK_MESSAGE(TEXT("A scratch instance was paired with a row it wasn't cached for."),
			!Observations.bMismatchedRow.load(std::memory_order_relaxed));
		CHECK_MESSAGE(TEXT("The scratch was read before the caching pass had covered every row."),
			!Observations.bObservedBeforeCachingFinished.load(std::memory_order_relaxed));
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

TEST_CASE_NAMED(TEDS_QueryStack_RowSortNode_Calibration_Tests,
	"Editor::DataStorage::QueryStack::FSorterMetrics::Calibration", "[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage::QueryStack::Sorting;

	// Both inputs are supplied rather than measured, so what a batch size solves to doesn't depend on the machine running this.
	const FTimespan Budget = FTimespan::FromMilliseconds(2.0);
	// The share of a budget one task may take, which is what a batch size is solved against.
	const double TargetNanoseconds = Budget.GetTotalMilliseconds() * 1000000.0 / TaskLengthsPerBudget;

	SECTION("An unmeasured kind has no batch size to offer")
	{
		TSharedRef<FSorterMetrics> Metrics = FSorterMetrics::FindOrAdd("Test.Calibration.Unmeasured");
		Metrics->Reset();

		CHECK(Metrics->GetBatchSize(EBatchKind::Collect, Budget) == 0);
		CHECK(Metrics->GetBatchSize(EBatchKind::ComparativeSort, Budget) == 0);
	}

	SECTION("A kind that visits each row once gets the rows that fit the budget")
	{
		TSharedRef<FSorterMetrics> Metrics = FSorterMetrics::FindOrAdd("Test.Calibration.Linear");
		Metrics->Reset();

		constexpr double CostPerRow = 100.0;
		Metrics->SetOperationCost(EBatchKind::Collect, CostPerRow);
		const int32 RowCount = Metrics->GetBatchSize(EBatchKind::Collect, Budget);
		const double AffordableOperations = TargetNanoseconds / CostPerRow;

		// One operation per row, so the rows that fit are the operations that fit, and one more row doesn't.
		CHECK(FSorterMetrics::GetOperationCount(EBatchKind::Collect, RowCount) <= AffordableOperations);
		CHECK(FSorterMetrics::GetOperationCount(EBatchKind::Collect, RowCount + 1) > AffordableOperations);

		// Outside what any sorter costs, so what comes back is the guard rather than the arithmetic.
		Metrics->SetOperationCost(EBatchKind::Collect, TargetNanoseconds * 2.0);
		CHECK(Metrics->GetBatchSize(EBatchKind::Collect, Budget) == MinBatchSize);

		Metrics->SetOperationCost(EBatchKind::Collect, 0.001);
		CHECK(Metrics->GetBatchSize(EBatchKind::Collect, Budget) == MaxBatchSize);
	}

	SECTION("A sorting kind gets the most rows it can compare within the budget")
	{
		TSharedRef<FSorterMetrics> Metrics = FSorterMetrics::FindOrAdd("Test.Calibration.Sorting");
		Metrics->Reset();

		const double Costs[] = { 0.001, 1.0, 10.0, 100.0, 1000.0, 12345.0, 100000.0, TargetNanoseconds * 2.0 };
		for (const double Cost : Costs)
		{
			Metrics->SetOperationCost(EBatchKind::ComparativeSort, Cost);
			const int32 RowCount = Metrics->GetBatchSize(EBatchKind::ComparativeSort, Budget);
			const double AffordableOperations = TargetNanoseconds / Cost;

			// The answer is the largest row count whose comparisons fit, so that count fits and one more doesn't. The two
			// guards are the exceptions, being answers the budget didn't pick.
			if (RowCount > MinComparativeRowCount)
			{
				CHECK(FSorterMetrics::GetOperationCount(EBatchKind::ComparativeSort, RowCount) <= AffordableOperations);
			}
			if (RowCount < MaxBatchSize)
			{
				CHECK(FSorterMetrics::GetOperationCount(EBatchKind::ComparativeSort, RowCount + 1) > AffordableOperations);
			}
		}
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
			TArray<RowHandle> Array = { { 1 }, { 3 }, { 5 }, { 2 }, { 4 }, { 6 } };
			
			TArray<FPrefix> Prefixes;
			Prefixes.AddUninitialized(Array.Num());
			
			FSortTasks Tasks;
			Tasks.CollectPrefixes(EScratchUse::None, Prefixes, Array, FStructArrayView(), *Storage, SimpleSorter, 6);
			Tasks.AddWorkBarrier();
			Tasks.RadixSortPrefixes(Prefixes);
			Tasks.AddWorkBarrier();
			Tasks.CopyPrefixesToRowHandleArray(Array, Prefixes);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, { { 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 6 } }));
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
			TArray<RowHandle> Array = { { 0 }, { 1 }, { 2 }, { 3 }, { 4 }, { 5 } };

			FSortTasks Tasks;
			Tasks.ComparativeSortRanges(Array, FStructArrayView(), *Storage, StringSorter, 6);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, { { 0 }, { 1 }, { 5 }, { 4 }, { 2 }, { 3 } }));
		}

		SECTION("Comparative sort with empty strings")
		{
			TSharedPtr<FStringCompareColumnSorter> StringSorter = MakeShared<FStringCompareColumnSorter>();

			/* 00 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 01 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 02 */ StringSorter->Strings.Emplace(TEXT("Toolbar"));
			/* 03 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 04 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 05 */ StringSorter->Strings.Emplace(TEXT("Text"));
			/* 06 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 07 */ StringSorter->Strings.Emplace(TEXT("Icon"));
			/* 08 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 09 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 10 */ StringSorter->Strings.Emplace(TEXT("RowHandle"));
			/* 11 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 12 */ StringSorter->Strings.Emplace(TEXT("Large"));
			/* 13 */ StringSorter->Strings.Emplace(TEXT("Default"));
			/* 14 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 15 */ StringSorter->Strings.Emplace(TEXT("Large"));
			/* 16 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 17 */ StringSorter->Strings.Emplace(TEXT(""));

			TArray<RowHandle> Array = { { 0 }, { 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 6 }, { 7 }, { 8 }, { 9 }, { 10 }, { 11 }, { 12 }, { 13 }, { 14 }, { 15 }, { 16 }, { 17 } };

			FSortTasks Tasks;
			Tasks.ComparativeSortRanges(Array, FStructArrayView(), *Storage, StringSorter, 2500);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), 
				CompareRows(Array, { { 0 }, { 1 }, { 3 }, { 4 }, { 6 }, { 8 }, { 9 }, { 11 }, { 14 }, { 16 }, { 17 }, { 13 }, { 7 }, { 12 }, { 15 }, { 10 }, { 5 }, { 2 } }));
		}

		SECTION("Comparative sort with empty names")
		{
			TSharedPtr<FNameCompareColumnSorter<TSortByName<>>> NameSorter = MakeShared<FNameCompareColumnSorter<TSortByName<>>>();

			/* 00 */ NameSorter->Names.Emplace(TEXT(""));
			/* 01 */ NameSorter->Names.Emplace(TEXT(""));
			/* 02 */ NameSorter->Names.Emplace(TEXT("Toolbar"));
			/* 03 */ NameSorter->Names.Emplace(TEXT(""));
			/* 04 */ NameSorter->Names.Emplace(TEXT(""));
			/* 05 */ NameSorter->Names.Emplace(TEXT("Text"));
			/* 06 */ NameSorter->Names.Emplace(TEXT(""));
			/* 07 */ NameSorter->Names.Emplace(TEXT("Icon"));
			/* 08 */ NameSorter->Names.Emplace(TEXT(""));
			/* 09 */ NameSorter->Names.Emplace(TEXT(""));
			/* 10 */ NameSorter->Names.Emplace(TEXT("RowHandle"));
			/* 11 */ NameSorter->Names.Emplace(TEXT(""));
			/* 12 */ NameSorter->Names.Emplace(TEXT("Large"));
			/* 13 */ NameSorter->Names.Emplace(TEXT("Default"));
			/* 14 */ NameSorter->Names.Emplace(TEXT(""));
			/* 15 */ NameSorter->Names.Emplace(TEXT("Large"));
			/* 16 */ NameSorter->Names.Emplace(TEXT(""));
			/* 17 */ NameSorter->Names.Emplace(TEXT(""));

			TArray<RowHandle> Array = { { 0 }, { 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 6 }, { 7 }, { 8 }, { 9 }, { 10 }, { 11 }, { 12 }, { 13 }, { 14 }, { 15 }, { 16 }, { 17 } };

			FSortTasks Tasks;
			Tasks.ComparativeSortRanges(Array, FStructArrayView(), *Storage, NameSorter, 2500);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."),
				CompareRows(Array, { { 0 }, { 1 }, { 3 }, { 4 }, { 6 }, { 8 }, { 9 }, { 11 }, { 14 }, { 16 }, { 17 }, { 13 }, { 7 }, { 12 }, { 15 }, { 10 }, { 5 }, { 2 } }));
		}

		SECTION("Comparative sort with empty names with none")
		{
			TSharedPtr<FNameCompareColumnSorter<TSortByName<ESortByNameFlags::WithNone>>> NameSorter =
				MakeShared<FNameCompareColumnSorter<TSortByName<ESortByNameFlags::WithNone>>>();

			/* 00 */ NameSorter->Names.Emplace(TEXT(""));
			/* 01 */ NameSorter->Names.Emplace(TEXT(""));
			/* 02 */ NameSorter->Names.Emplace(TEXT("Toolbar"));
			/* 03 */ NameSorter->Names.Emplace(TEXT(""));
			/* 04 */ NameSorter->Names.Emplace(TEXT(""));
			/* 05 */ NameSorter->Names.Emplace(TEXT("Text"));
			/* 06 */ NameSorter->Names.Emplace(TEXT(""));
			/* 07 */ NameSorter->Names.Emplace(TEXT("Icon"));
			/* 08 */ NameSorter->Names.Emplace(TEXT(""));
			/* 09 */ NameSorter->Names.Emplace(TEXT(""));
			/* 10 */ NameSorter->Names.Emplace(TEXT("RowHandle"));
			/* 11 */ NameSorter->Names.Emplace(TEXT(""));
			/* 12 */ NameSorter->Names.Emplace(TEXT("Large"));
			/* 13 */ NameSorter->Names.Emplace(TEXT("Default"));
			/* 14 */ NameSorter->Names.Emplace(TEXT(""));
			/* 15 */ NameSorter->Names.Emplace(TEXT("Large"));
			/* 16 */ NameSorter->Names.Emplace(TEXT(""));
			/* 17 */ NameSorter->Names.Emplace(TEXT(""));

			TArray<RowHandle> Array = { { 0 }, { 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 6 }, { 7 }, { 8 }, { 9 }, { 10 }, { 11 }, { 12 }, { 13 }, { 14 }, { 15 }, { 16 }, { 17 } };

			FSortTasks Tasks;
			Tasks.ComparativeSortRanges(Array, FStructArrayView(), *Storage, NameSorter, 2500);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."),
				CompareRows(Array, { { 13 }, { 7 }, { 12 }, { 15 }, { 0 }, { 1 }, { 3 }, { 4 }, { 6 }, { 8 }, { 9 }, { 11 }, { 14 }, { 16 }, { 17 }, { 10 }, { 5 }, { 2 } }));
		}

		SECTION("Merge sort - Equal range")
		{
			TArray<RowHandle> Array = { { 1 }, { 3 }, { 5 }, { 2 }, { 4 }, { 6 } };
			TArray<RowHandle> Scratch;
			Scratch.AddUninitialized(6);

			FSortTasks Tasks;
			Tasks.MergeSortedAdjacentRanges(Array, Scratch, FStructArrayView(), *Storage, SimpleSorter, 3);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, { { 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 6 } }));
		}

		SECTION("Merge sort - Right fits in single left slot")
		{
			TArray<RowHandle> Array = { { 1 }, { 7 }, { 9 }, { 2 }, { 4 }, { 6 } };
			TArray<RowHandle> Scratch;
			Scratch.AddUninitialized(6);

			FSortTasks Tasks;
			Tasks.MergeSortedAdjacentRanges(Array, Scratch, FStructArrayView(), *Storage, SimpleSorter, 3);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, { { 1 }, { 2 }, { 4 }, { 6 }, { 7 }, { 9 } }));
		}

		SECTION("Merge sort - Uneven split")
		{
			TArray<RowHandle> Array = { { 1 }, { 3 }, { 5 }, { 7 }, { 2 }, { 4 } };
			TArray<RowHandle> Scratch;
			Scratch.AddUninitialized(6);

			FSortTasks Tasks;
			Tasks.MergeSortedAdjacentRanges(Array, Scratch, FStructArrayView(), *Storage, SimpleSorter, 4);
			RunTasks(Tasks, false);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, { { 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 7 } }));
		}

		SECTION("Bucketize Range - Single prefix")
		{
			TArray<RowHandle> Array = 
			{ 
				{				0x0101 }, 
				{ 0x0203 }, 
				{ 0x0105 }, 
				{ 0x0107 }, 
				{ 0x0202 }, 
				{ 0x0104 }
			};
			TArray<FPrefix> Prefixes;
			TArray<FPrefix> PrefixesShadow;
			Prefixes.AddUninitialized(Array.Num());
			PrefixesShadow.AddUninitialized(Array.Num());

			FSortTasks Tasks;
			Tasks.CollectPrefixes(EScratchUse::None, Prefixes, Array, FStructArrayView(), *Storage, SimpleSorter, 6);
			Tasks.AddWorkBarrier();
			Tasks.BucketizeRange(EScratchUse::None, Array, Prefixes, PrefixesShadow, FStructArrayView(), SimpleSorter, *Storage, 6, 0);
			RunTasks(Tasks, true);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array, 
				{ 
					{					0x0101 },
					{ 0x0104 },
					{ 0x0105 },
					{ 0x0107 },
					{ 0x0202 },
					{ 0x0203 }
				}));
		}

		SECTION("Bucketize Range - Multiple prefixes")
		{
			TArray<RowHandle> Array =
			{
				{				0x0101 },
				{ 0x0203 },
				{ 0x0105 },
				{ 0x0107 },
				{ 0x0202 },
				{ 0x0104 }
			};
			TArray<FPrefix> Prefixes;
			TArray<FPrefix> PrefixesShadow;
			Prefixes.AddUninitialized(Array.Num());
			PrefixesShadow.AddUninitialized(Array.Num());

			TSharedPtr<FPrefixExpandedColumnSorter> PrefixExpandedSorter = MakeShared<FPrefixExpandedColumnSorter>();
			FSortTasks Tasks;
			Tasks.CollectPrefixes(EScratchUse::None, Prefixes, Array, FStructArrayView(), *Storage, PrefixExpandedSorter, 6);
			Tasks.AddWorkBarrier();
			Tasks.BucketizeRange(EScratchUse::None, Array, Prefixes, PrefixesShadow, FStructArrayView(), PrefixExpandedSorter, *Storage, 6, 0);
			RunTasks(Tasks, true);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array,
				{
					{					0x0101 },
					{ 0x0104 },
					{ 0x0105 },
					{ 0x0107 },
					{ 0x0202 },
					{ 0x0203 }
				}));
		}

		SECTION("Bucketize Range - Variable prefix length")
		{
			TArray<RowHandle> Array =
			{
				{				0x1108 },
				{ 0x2218 },
				{ 0x1118 },
				{ 0x1128 },
				{ 0x2210 },
				{ 0x1120 }
			};
			TArray<FPrefix> Prefixes;
			TArray<FPrefix> PrefixesShadow;
			Prefixes.AddUninitialized(Array.Num());
			PrefixesShadow.AddUninitialized(Array.Num());

			TSharedPtr<FPrefixVariableLengthColumnSorter> PrefixExpandedSorter = MakeShared<FPrefixVariableLengthColumnSorter>();
			FSortTasks Tasks;
			Tasks.CollectPrefixes(EScratchUse::None, Prefixes, Array, FStructArrayView(), *Storage, PrefixExpandedSorter, 6);
			Tasks.AddWorkBarrier();
			Tasks.BucketizeRange(EScratchUse::None, Array, Prefixes, PrefixesShadow, FStructArrayView(), PrefixExpandedSorter, *Storage, 6, 0);
			RunTasks(Tasks, true);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), CompareRows(Array,
				{
					{					0x1108 },
					{ 0x1118 },
					{ 0x1120 },
					{ 0x1128 },
					{ 0x2210 },
					{ 0x2218 }
				}));
		}

		auto BucketizeRangeLargeNumber = [this, Storage](bool bWithComparisons)
			{
				constexpr int32 Count = 1000;

				TArray<RowHandle> Array;
				Array.Reserve(Count);

				for (int32 Random = 0; Random < Count; ++Random)
				{
					Array.Add(FTedsRowHandle{ static_cast<uint64>(FMath::Rand32()) });
				}

				TArray<RowHandle> Compare = Array;
				Algo::StableSort(Compare);

				TArray<FPrefix> Prefixes;
				TArray<FPrefix> PrefixesShadow;
				Prefixes.AddUninitialized(Array.Num());
				PrefixesShadow.AddUninitialized(Array.Num());

				TSharedPtr<FPrefixExpandedColumnSorter> PrefixExpandedSorter = MakeShared<FPrefixExpandedColumnSorter>();
				FSortTasks Tasks;
				Tasks.CollectPrefixes(EScratchUse::None, Prefixes, Array, FStructArrayView(), *Storage, PrefixExpandedSorter, 50);
				Tasks.AddWorkBarrier();
				Tasks.BucketizeRange(EScratchUse::None, Array, Prefixes, PrefixesShadow, FStructArrayView(), PrefixExpandedSorter, *Storage, 50,
					bWithComparisons ? 50 : 0);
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

TEST_CASE_NAMED(TEDS_QueryStack_RowSortNode_SortNode_Integration_Tests, "Editor::DataStorage::QueryStack::FRowSortNode::Integration", "[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Testing;
	using namespace UE::Editor::DataStorage::QueryStack;
	using namespace UE::Editor::DataStorage::QueryStack::Sorting;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		SECTION("Full sort single strings")
		{
			TSharedPtr<FStringCompareColumnSorter> StringSorter = MakeShared<FStringCompareColumnSorter>();

			/* 00 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 01 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 02 */ StringSorter->Strings.Emplace(TEXT("Toolbar"));
			/* 03 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 04 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 05 */ StringSorter->Strings.Emplace(TEXT("Text"));
			/* 06 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 07 */ StringSorter->Strings.Emplace(TEXT("Icon"));
			/* 08 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 09 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 10 */ StringSorter->Strings.Emplace(TEXT("RowHandle"));
			/* 11 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 12 */ StringSorter->Strings.Emplace(TEXT("Large"));
			/* 13 */ StringSorter->Strings.Emplace(TEXT("Default"));
			/* 14 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 15 */ StringSorter->Strings.Emplace(TEXT("Large"));
			/* 16 */ StringSorter->Strings.Emplace(TEXT(""));
			/* 17 */ StringSorter->Strings.Emplace(TEXT(""));

			FRowHandleArray Array(FRowHandleArrayView(
				{				{ 0 }, { 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 6 }, { 7 }, { 8 }, { 9 }, { 10 }, { 11 }, { 12 }, { 13 }, { 14 }, { 15 }, { 16 }, { 17 } },
				FRowHandleArrayView::EFlags::IsUnique));
			
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(StringSorter);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, StringSorter);

			UpdateNode(*Storage, SortNode);
			
			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."),
				CompareRows(SortNode->GetRows(), { { 0 }, { 1 }, { 3 }, { 4 }, { 6 }, { 8 }, { 9 }, { 11 }, { 14 }, { 16 }, { 17 }, { 13 }, { 7 }, { 12 }, { 15 }, { 10 }, { 5 }, { 2 } }));
		}

		SECTION("Full sort single names")
		{
			TSharedPtr<FNameCompareColumnSorter<TSortByName<>>> NameSorter = MakeShared<FNameCompareColumnSorter<TSortByName<>>>();

			/* 00 */ NameSorter->Names.Emplace(TEXT(""));
			/* 01 */ NameSorter->Names.Emplace(TEXT(""));
			/* 02 */ NameSorter->Names.Emplace(TEXT("Toolbar"));
			/* 03 */ NameSorter->Names.Emplace(TEXT(""));
			/* 04 */ NameSorter->Names.Emplace(TEXT(""));
			/* 05 */ NameSorter->Names.Emplace(TEXT("Text"));
			/* 06 */ NameSorter->Names.Emplace(TEXT(""));
			/* 07 */ NameSorter->Names.Emplace(TEXT("Icon"));
			/* 08 */ NameSorter->Names.Emplace(TEXT(""));
			/* 09 */ NameSorter->Names.Emplace(TEXT(""));
			/* 10 */ NameSorter->Names.Emplace(TEXT("RowHandle"));
			/* 11 */ NameSorter->Names.Emplace(TEXT(""));
			/* 12 */ NameSorter->Names.Emplace(TEXT("Large"));
			/* 13 */ NameSorter->Names.Emplace(TEXT("Default"));
			/* 14 */ NameSorter->Names.Emplace(TEXT(""));
			/* 15 */ NameSorter->Names.Emplace(TEXT("Large"));
			/* 16 */ NameSorter->Names.Emplace(TEXT(""));
			/* 17 */ NameSorter->Names.Emplace(TEXT(""));

			FRowHandleArray Array(FRowHandleArrayView(
				{				{ 0 }, { 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 6 }, { 7 }, { 8 }, { 9 }, { 10 }, { 11 }, { 12 }, { 13 }, { 14 }, { 15 }, { 16 }, { 17 } },
				FRowHandleArrayView::EFlags::IsUnique));

			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(NameSorter);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, NameSorter);

			UpdateNode(*Storage, SortNode);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."),
				CompareRows(SortNode->GetRows(), { { 0 }, { 1 }, { 3 }, { 4 }, { 6 }, { 8 }, { 9 }, { 11 }, { 14 }, { 16 }, { 17 }, { 13 }, { 7 }, { 12 }, { 15 }, { 10 }, { 5 }, { 2 } }));
		}

		SECTION("Full sort single names with none")
		{
			TSharedPtr<FNameCompareColumnSorter<TSortByName<ESortByNameFlags::WithNone>>> NameSorter =
				MakeShared<FNameCompareColumnSorter<TSortByName<ESortByNameFlags::WithNone>>>();

			/* 00 */ NameSorter->Names.Emplace(TEXT(""));
			/* 01 */ NameSorter->Names.Emplace(TEXT(""));
			/* 02 */ NameSorter->Names.Emplace(TEXT("Toolbar"));
			/* 03 */ NameSorter->Names.Emplace(TEXT(""));
			/* 04 */ NameSorter->Names.Emplace(TEXT(""));
			/* 05 */ NameSorter->Names.Emplace(TEXT("Text"));
			/* 06 */ NameSorter->Names.Emplace(TEXT(""));
			/* 07 */ NameSorter->Names.Emplace(TEXT("Icon"));
			/* 08 */ NameSorter->Names.Emplace(TEXT(""));
			/* 09 */ NameSorter->Names.Emplace(TEXT(""));
			/* 10 */ NameSorter->Names.Emplace(TEXT("RowHandle"));
			/* 11 */ NameSorter->Names.Emplace(TEXT(""));
			/* 12 */ NameSorter->Names.Emplace(TEXT("Large"));
			/* 13 */ NameSorter->Names.Emplace(TEXT("Default"));
			/* 14 */ NameSorter->Names.Emplace(TEXT(""));
			/* 15 */ NameSorter->Names.Emplace(TEXT("Large"));
			/* 16 */ NameSorter->Names.Emplace(TEXT(""));
			/* 17 */ NameSorter->Names.Emplace(TEXT(""));

			FRowHandleArray Array(FRowHandleArrayView(
				{				{ 0 }, { 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 6 }, { 7 }, { 8 }, { 9 }, { 10 }, { 11 }, { 12 }, { 13 }, { 14 }, { 15 }, { 16 }, { 17 } },
				FRowHandleArrayView::EFlags::IsUnique));

			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(NameSorter);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, NameSorter);

			UpdateNode(*Storage, SortNode);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."),
				CompareRows(SortNode->GetRows(), { { 13 }, { 7 }, { 12 }, { 15 }, { 0 }, { 1 }, { 3 }, { 4 }, { 6 }, { 8 }, { 9 }, { 11 }, { 14 }, { 16 }, { 17 }, { 10 }, { 5 }, { 2 } }));
		}
	}
}

TEST_CASE_NAMED(TEDS_QueryStack_RowSortNode_Scratch_Tests, "Editor::DataStorage::QueryStack::FRowSortNode::Scratch",
	"[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Testing;
	using namespace UE::Editor::DataStorage::QueryStack;
	using namespace UE::Editor::DataStorage::QueryStack::Sorting;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		SECTION("The caching pass fills every row before any prefix or comparison runs")
		{
			// Over MinBatchSize, which is what an uncalibrated sorter's batches come out at, so the caching pass is several tasks
			// with a barrier behind them rather than a single task that trivially finishes first. It also puts the row count over
			// the comparative cutoff, which is what makes the sort take the prefix path rather than comparing everything at once.
			constexpr int32 RowCount = 200;
			TSharedPtr<FCachingTestSorter> Sorter = MakeShared<FCachingTestSorter>();
			Sorter->ExpectedRowCount = RowCount;

			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			FRowHandleArray Array(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique));
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(Sorter);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, Sorter);

			UpdateNode(*Storage, SortNode);

			CheckScratchObservations(Sorter->Observations, RowCount);
			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), AreRowsAscending(SortNode->GetRows()));
		}

		SECTION("A sorter without a scratch type is never routed to the cached functions")
		{
			// Over the cutoff an uncalibrated sorter gets, so the sort takes the prefix path and the calls counted below are prefix
			// calls. Which of the two hooks answers doesn't change what this proves, since the framework picks the pair once at
			// setup, but the prefix path is the one that runs every kind of task and so the one worth routing through here.
			constexpr int32 RowCount = 200;
			TSharedPtr<FScratchUseProbeSorter> Sorter = MakeShared<FScratchUseProbeSorter>();

			CHECK_MESSAGE(TEXT("A sorter that caches nothing shouldn't declare a scratch type."),
				Sorter->GetScratchType() == nullptr);

			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			FRowHandleArray Array(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique));
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(Sorter);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, Sorter);

			UpdateNode(*Storage, SortNode);

			// A sorter routed to the cached pair by mistake would never reach these, and the templated interfaces answer that
			// pair with an assert, so this is what catches the mistake before it takes the process down.
			CHECK_MESSAGE(TEXT("The framework never called the hooks that take no scratch."),
				Sorter->HookCalls.load(std::memory_order_relaxed) > 0);
			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), AreRowsAscending(SortNode->GetRows()));
		}

		SECTION("Duplicate rows each get their own scratch slot")
		{
			// A map from row handle to slot would have collapsed these into one instance, which is the reason the slot travels
			// inside the element being sorted instead. FRowHandleArray doesn't guarantee uniqueness, so this is reachable.
			TArray<RowHandle> Rows = { { 5 }, { 5 }, { 5 }, { 2 }, { 5 } };
			TSharedPtr<FCachingTestSorter> Sorter = MakeShared<FCachingTestSorter>();
			Sorter->ExpectedRowCount = Rows.Num();

			FScratchStructArray Scratch;
			Scratch.Initialize(Sorter->GetScratchType(), Rows.Num());

			FSortTasks Tasks;
			Tasks.CacheRows(Rows, Scratch.GetView(), *Storage, Sorter, 2);
			RunTasks(Tasks, false);

			TConstArrayView<FSortNodeTestScratch> Cached = Scratch.GetTyped<FSortNodeTestScratch>();
			REQUIRE(Cached.Num() == Rows.Num());

			TSet<int32> Sequences;
			for (int32 Index = 0; Index < Rows.Num(); ++Index)
			{
				CHECK_MESSAGE(*FString::Printf(TEXT("Slot %i was never cached."), Index), Cached[Index].Sequence != 0);
				CHECK_MESSAGE(*FString::Printf(TEXT("Slot %i holds a row other than the one at that position."), Index),
					Cached[Index].CachedRow == Rows[Index]);
				Sequences.Add(Cached[Index].Sequence);
			}
			CHECK_MESSAGE(TEXT("Two rows shared a scratch slot."), Sequences.Num() == Rows.Num());
		}

		SECTION("Scratch slots survive the radix sort")
		{
			constexpr int32 RowCount = 20;
			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			TSharedPtr<FCachingTestSorter> Sorter = MakeShared<FCachingTestSorter>();
			Sorter->ExpectedRowCount = RowCount;

			FScratchStructArray Scratch;
			Scratch.Initialize(Sorter->GetScratchType(), RowCount);

			TArray<FPrefix> Prefixes;
			Prefixes.AddUninitialized(RowCount);

			FSortTasks Tasks;
			Tasks.CacheRows(Rows, Scratch.GetView(), *Storage, Sorter, 4);
			Tasks.AddWorkBarrier();
			Tasks.CollectPrefixes(EScratchUse::Cached, Prefixes, Rows, Scratch.GetView(), *Storage, Sorter, 4);
			Tasks.AddWorkBarrier();
			Tasks.RadixSortPrefixes(Prefixes);
			RunTasks(Tasks, false);

			// RadixSort64 moves whole FPrefix elements, so a row and the slot it was cached into have to still line up after it.
			TConstArrayView<FSortNodeTestScratch> Cached = Scratch.GetTyped<FSortNodeTestScratch>();
			for (const FPrefix& Prefix : Prefixes)
			{
				REQUIRE(Prefix.ScratchIndex >= 0);
				REQUIRE(Prefix.ScratchIndex < Cached.Num());
				if (Cached[Prefix.ScratchIndex].CachedRow != Prefix.Row)
				{
					CHECK_MESSAGE(TEXT("A prefix points at a scratch slot cached for a different row."), false);
					break;
				}
			}
			CheckScratchObservations(Sorter->Observations, RowCount);
		}

		SECTION("Scratch slots survive bucketizing")
		{
			// The other place a slot could be separated from its row: bucketizing distributes whole prefixes between two arrays
			// and re-runs on each bucket, so the pairing has to survive an arbitrary number of redistributions.
			constexpr int32 RowCount = 20;
			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			TSharedPtr<FCachingTestSorter> Sorter = MakeShared<FCachingTestSorter>();
			Sorter->ExpectedRowCount = RowCount;

			FScratchStructArray Scratch;
			Scratch.Initialize(Sorter->GetScratchType(), RowCount);

			TArray<RowHandle> Output = Rows;
			TArray<FPrefix> Prefixes;
			TArray<FPrefix> PrefixesShadow;
			Prefixes.AddUninitialized(RowCount);
			PrefixesShadow.AddUninitialized(RowCount);

			FSortTasks Tasks;
			Tasks.CacheRows(Rows, Scratch.GetView(), *Storage, Sorter, 4);
			Tasks.AddWorkBarrier();
			Tasks.CollectPrefixes(EScratchUse::Cached, Prefixes, Rows, Scratch.GetView(), *Storage, Sorter, 4);
			Tasks.AddWorkBarrier();
			Tasks.BucketizeRange(EScratchUse::Cached, Output, Prefixes, PrefixesShadow, Scratch.GetView(), Sorter, *Storage, 4, 4);
			RunTasks(Tasks, true);

			CheckScratchObservations(Sorter->Observations, RowCount);
			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), AreRowsAscending(Output));
		}

		SECTION("Cancelling a sort mid-flight destroys the scratch it had allocated")
		{
			constexpr int32 RowCount = 500;
			TSharedPtr<FLifetimeScratchTestSorter> Sorter = MakeShared<FLifetimeScratchTestSorter>();

			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			FRowHandleArray Array(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique));
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(Sorter);
			// One tick, 100 nanoseconds, the smallest budget there is short of none at all. Setting the sort up costs more than
			// that on any machine, so the sort is left part way through by construction rather than by being too slow to finish.
			// Given as the node's frame duration rather than as an allotted time because a full update passes UnlimitedTime, which
			// makes this the only thing the step is measured against, with no share of it lost to the nodes above.
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, Sorter, FTimespan(1));

			ResetScratchLifetimeCounters();

			FExplicitUpdateExecutor Executor("RowSortNodeScratchTeardownExecutor", SortNode);
			Executor.Update();

			// Setting the sort up allocates the scratch before any task runs, so this holds however far the tasks got.
			REQUIRE(ScratchLifetimeConstructed.load(std::memory_order_relaxed) == RowCount);
			// Whatever is left of the budget after the setup, an update runs at most one round of tasks before it re-tests the
			// time, and the caching pass is the first of several rounds. So there is always work outstanding here, on any
			// machine, and the cancellation below lands on a sort that still holds its scratch.
			REQUIRE(SortNode->IsSorting());
			CHECK_MESSAGE(TEXT("Nothing should have been destroyed while the sort is still running."),
				ScratchLifetimeDestroyed.load(std::memory_order_relaxed) == 0);

			// A revision bump is what cancels a sort in flight, and it's the path a rapid second column header click takes.
			ArrayNode->MarkDirty();
			Executor.Update();

			CHECK_MESSAGE(TEXT("The cancelled sort's scratch was never destroyed."), WaitForScratchDestroyedCount(RowCount));
		}

		SECTION("Cancelling a sort mid-flight leaves the rows a valid permutation")
		{
			// Over the cutoff an uncalibrated sorter gets, so the sort takes the prefix path and writes its result a bucket at a
			// time. That result is only an ordering once every position has been written, which is why it's built somewhere other
			// than the array the parent hands out.
			constexpr int32 RowCount = 200;
			TSharedPtr<FCachingTestSorter> Sorter = MakeShared<FCachingTestSorter>();
			Sorter->ExpectedRowCount = RowCount;

			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			FRowHandleArray Array(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique));
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(Sorter);
			// A hundred nanoseconds, so a step runs one round of tasks and stops. That's what makes the loop below a count of
			// rounds rather than a guess at how much of the sort a step happens to get through on the machine it runs on.
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, Sorter, FTimespan(1));

			FExplicitUpdateExecutor Executor("RowSortNodeCancelIntegrityExecutor", SortNode);

			// Cancel after a growing number of rounds so the interruptions land in different phases, rather than picking one
			// phase and hoping it's the one that matters. A revision bump is what cancels a sort in flight.
			for (int32 RoundsBeforeCancel = 1; RoundsBeforeCancel <= 6; ++RoundsBeforeCancel)
			{
				for (int32 Round = 0; Round < RoundsBeforeCancel; ++Round)
				{
					Executor.Update();
				}
				REQUIRE(SortNode->IsSorting());
				ArrayNode->MarkDirty();
			}

			UpdateNode(*Storage, SortNode);

			// Every cancelled sort above handed its rows to the one after it. Had any of them published a partial bucketized
			// result, the array would hold some rows twice and others not at all, and no later sort recovers an order from that.
			CHECK_MESSAGE(TEXT("A cancelled sort left the rows in a state no later sort could order."),
				AreRowsAscending(SortNode->GetRows()));
		}

		SECTION("A completed sort destroys its scratch")
		{
			constexpr int32 RowCount = 200;
			TSharedPtr<FLifetimeScratchTestSorter> Sorter = MakeShared<FLifetimeScratchTestSorter>();

			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			FRowHandleArray Array(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique));
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(Sorter);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, Sorter);

			ResetScratchLifetimeCounters();
			UpdateNode(*Storage, SortNode);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), AreRowsAscending(SortNode->GetRows()));
			// Handed to a background task rather than destroyed inline, because it lands in the same frame the sorted rows
			// become visible.
			CHECK_MESSAGE(TEXT("A finished sort left its scratch behind."), WaitForScratchDestroyedCount(RowCount));
		}
	}
}

TEST_CASE_NAMED(TEDS_QueryStack_RowSortNode_FixedSizeOnly_Tests,
	"Editor::DataStorage::QueryStack::FRowSortNode::FixedSizeOnly", "[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Testing;
	using namespace UE::Editor::DataStorage::QueryStack;
	using namespace UE::Editor::DataStorage::QueryStack::Sorting;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		SECTION("A fixed size 64 sorter radix sorts through the node")
		{
			// Nothing measured for the radix sort yet, so the node has no reason to believe one task won't fit and takes the
			// single radix task the sort type exists for.
			constexpr int32 RowCount = 200;
			TSharedPtr<FFixedSize64TestSorter> Sorter = MakeShared<FFixedSize64TestSorter>();
			REQUIRE(Sorter->GetSortType() == FColumnSorterInterface::ESortType::FixedSize64);

			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			FRowHandleArray Array(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique));
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(Sorter);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, Sorter);

			UpdateNode(*Storage, SortNode);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), AreRowsAscending(SortNode->GetRows()));
		}

		SECTION("A fixed size 64 sorter too large for one radix task bucketizes instead")
		{
			// The same sorter and the same expected order, reached the other way. Seeding the radix sort as ruinously expensive
			// puts every row count above what one task can hold, which is what routes the prefixes through the bucketize
			// pipeline. A fixed size 64 prefix never asks for a refresh, so the two paths have to agree on the result.
			constexpr int32 RowCount = 200;
			TSharedPtr<FFixedSize64TestSorter> Sorter = MakeShared<FFixedSize64TestSorter>();

			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			FRowHandleArray Array(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique));
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(Sorter);
			SeedSmallestBatchSize(Sorter, EBatchKind::RadixSort);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, Sorter);

			UpdateNode(*Storage, SortNode);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), AreRowsAscending(SortNode->GetRows()));
		}

		SECTION("A fixed size only sorter sorts through the node")
		{
			// SetupFixedSizeOnly is the one sort type with no production sorter behind it that the caching interfaces actively
			// steer people towards, since FixedSize64 refuses a scratch and names this as the alternative.
			constexpr int32 RowCount = 20;
			TSharedPtr<FFixedSizeOnlyTestSorter> Sorter = MakeShared<FFixedSizeOnlyTestSorter>();
			REQUIRE(Sorter->GetSortType() == FColumnSorterInterface::ESortType::FixedSizeOnly);

			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			FRowHandleArray Array(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique));
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(Sorter);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, Sorter);

			UpdateNode(*Storage, SortNode);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), AreRowsAscending(SortNode->GetRows()));
		}

		SECTION("A caching fixed size only sorter sorts through the node")
		{
			constexpr int32 RowCount = 20;
			TSharedPtr<FCachingFixedSizeOnlyTestSorter> Sorter = MakeShared<FCachingFixedSizeOnlyTestSorter>();
			Sorter->ExpectedRowCount = RowCount;

			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			FRowHandleArray Array(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique));
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(Sorter);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, Sorter);

			UpdateNode(*Storage, SortNode);

			CheckScratchObservations(Sorter->Observations, RowCount);
			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), AreRowsAscending(SortNode->GetRows()));
		}
	}
}

TEST_CASE_NAMED(TEDS_QueryStack_RowSortNode_ComparativeSort_Tests,
	"Editor::DataStorage::QueryStack::FRowSortNode::ComparativeSort", "[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Testing;
	using namespace UE::Editor::DataStorage::QueryStack;
	using namespace UE::Editor::DataStorage::QueryStack::Sorting;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		SECTION("A comparative sorter sorts through the node")
		{
			// Nothing in the tree returns this sort type, so SetupComparativeSort and the merge behind it run from here alone.
			constexpr int32 RowCount = 20;
			TSharedPtr<FComparativeTestSorter> Sorter = MakeShared<FComparativeTestSorter>();
			REQUIRE(Sorter->GetSortType() == FColumnSorterInterface::ESortType::ComparativeSort);

			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			FRowHandleArray Array(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique));
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(Sorter);
			// The sort's runs and the merge's split are one number, so a cutoff at its lower bound leaves ten sorted pairs for the
			// merge to fold back together over several levels. Left uncalibrated the whole array is a single run and the merge has
			// nothing to do, and the merge is the half of SetupComparativeSort nothing else reaches. Ten sorted pairs can't come out
			// ascending unless every level of it ran and ran correctly, so the check below is what covers it.
			SeedSmallestBatchSize(Sorter, EBatchKind::ComparativeSort);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, Sorter);

			UpdateNode(*Storage, SortNode);

			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), AreRowsAscending(SortNode->GetRows()));
		}

		SECTION("A caching comparative sorter sorts through the node")
		{
			// The only route to the FSortRow instantiations of the comparative sort and merge tasks, which no other sort type
			// reaches: the hybrid path sorts prefixes and its small row count arm never merges.
			constexpr int32 RowCount = 20;
			TSharedPtr<FCachingComparativeTestSorter> Sorter = MakeShared<FCachingComparativeTestSorter>();
			Sorter->ExpectedRowCount = RowCount;

			TArray<RowHandle> Rows = MakeShuffledRows(RowCount);
			FRowHandleArray Array(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique));
			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(Array);
			ResetSorterMetrics(Sorter);
			// As above, so the pairs the sort leaves behind still have to be merged. Here that also puts the slot through the merge,
			// which is the reordering a scratch index is most easily separated from its row by.
			SeedSmallestBatchSize(Sorter, EBatchKind::ComparativeSort);
			TSharedPtr<FRowSortNode> SortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, Sorter);

			UpdateNode(*Storage, SortNode);

			CheckScratchObservations(Sorter->Observations, RowCount);
			CHECK_MESSAGE(TEXT("Sorted array didn't match expectation."), AreRowsAscending(SortNode->GetRows()));
		}

		SECTION("Merging adjacent ranges of rows paired with a scratch slot")
		{
			// Driven directly rather than through the node, because the merge assumes every run of SplitPosition rows is already
			// sorted. Nothing enforces that: it holds only because the comparative sort ahead of it built runs of exactly that
			// size, so the two have to be given the same value.
			constexpr int32 SplitPosition = 4;
			TArray<RowHandle> Rows = { { 0 }, { 2 }, { 4 }, { 6 }, { 1 }, { 3 }, { 5 }, { 7 } };
			TSharedPtr<FCachingComparativeTestSorter> Sorter = MakeShared<FCachingComparativeTestSorter>();
			Sorter->ExpectedRowCount = Rows.Num();

			FScratchStructArray Scratch;
			Scratch.Initialize(Sorter->GetScratchType(), Rows.Num());

			// CacheRows pairs the row at Rows[N] with the instance at Scratch[N], which is the pairing FSortRow then carries.
			TArray<FSortRow> SortRows;
			SortRows.Reserve(Rows.Num());
			for (int32 Index = 0; Index < Rows.Num(); ++Index)
			{
				SortRows.Add(FSortRow{ .Row = Rows[Index], .ScratchIndex = Index });
			}
			TArray<FSortRow> MergeBuffer;
			MergeBuffer.AddUninitialized(Rows.Num() / 2);

			FSortTasks Tasks;
			Tasks.CacheRows(Rows, Scratch.GetView(), *Storage, Sorter, Rows.Num());
			Tasks.AddWorkBarrier();
			Tasks.MergeSortedAdjacentRanges(SortRows, MergeBuffer, Scratch.GetView(), *Storage, Sorter, SplitPosition);
			RunTasks(Tasks, false);

			TArray<RowHandle> Merged;
			Merged.Reserve(SortRows.Num());
			for (const FSortRow& SortRow : SortRows)
			{
				Merged.Add(SortRow.Row);
			}
			CHECK_MESSAGE(TEXT("Merged array didn't match expectation."), AreRowsAscending(Merged));

			// The merge moves whole FSortRow elements, so every one still has to name the slot cached for its own row.
			TConstArrayView<FSortNodeTestScratch> Cached = Scratch.GetTyped<FSortNodeTestScratch>();
			for (const FSortRow& SortRow : SortRows)
			{
				REQUIRE(SortRow.ScratchIndex >= 0);
				REQUIRE(SortRow.ScratchIndex < Cached.Num());
				if (Cached[SortRow.ScratchIndex].CachedRow != SortRow.Row)
				{
					CHECK_MESSAGE(TEXT("A merged row points at a scratch slot cached for a different row."), false);
					break;
				}
			}
			CheckScratchObservations(Sorter->Observations, Rows.Num());
		}
	}
}

TEST_CASE_NAMED(TEDS_QueryStack_RowSortNode_TwoSorts_Tests,
	"Editor::DataStorage::QueryStack::FRowSortNode::TwoSorts", "[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Testing;
	using namespace UE::Editor::DataStorage::QueryStack;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		SECTION("A secondary sort which starts again while the primary sort runs leaves the primary sort with the new rows")
		{
			// The chain of FTedsTableViewerModel with a primary and a secondary header sort: the primary sort reads a copy of the
			// rows of the secondary sort, which reorders the rows of the source in place
			// Enough rows that each sort takes several rounds of tasks
			constexpr int32 RowCount = 1000;
			TSharedPtr<FStringCompareColumnSorter> PrimarySorter = MakeShared<FStringCompareColumnSorter>();
			TSharedPtr<FStringCompareColumnSorter> SecondarySorter = MakeShared<FStringCompareColumnSorter>();
			for (int32 Row = 0; Row < 2 * RowCount; ++Row)
			{
				// Ten primary keys, so the primary sort has ties for the secondary sort to order
				PrimarySorter->Strings.Add(FString::Printf(TEXT("%i"), Row % 10));
				SecondarySorter->Strings.Add(FString::Printf(TEXT("%04i"), 2 * RowCount - Row));
			}

			const TArray<RowHandle> OldRows = MakeShuffledRows(RowCount);
			TArray<RowHandle> NewRows;
			for (RowHandle Row : OldRows)
			{
				NewRows.Add(static_cast<RowHandle>(Row.AsNumber() + RowCount));
			}

			// Refills the source after a growing number of rounds of the primary sort, so the refill lands in different phases
			for (int32 RoundsBeforeRefill = 0; RoundsBeforeRefill < 3; ++RoundsBeforeRefill)
			{
				ResetSorterMetrics(PrimarySorter);
				TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(
					FRowHandleArray(FRowHandleArrayView(OldRows, FRowHandleArrayView::EFlags::IsUnique)));
				// One tick per step, as in the tests above, so each update runs one round of tasks of each sort
				TSharedPtr<FRowSortNode> SecondarySortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, SecondarySorter, FTimespan(1));
				TSharedPtr<FRowCopyNode> CopyNode = MakeShared<FRowCopyNode>(SecondarySortNode);
				TSharedPtr<FRowSortNode> PrimarySortNode = MakeShared<FRowSortNode>(*Storage, CopyNode, PrimarySorter, FTimespan(1));
				FExplicitUpdateExecutor Executor("RowSortNodeTwoSortsExecutor", PrimarySortNode);

				const uint64 StartTime = FPlatformTime::Cycles64();
				auto HasTimeLeft = [StartTime]()
				{
					return FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartTime) < 30.0;
				};

				do
				{
					Executor.Update();
				} while (HasTimeLeft() && SecondarySortNode->IsSorting());
				for (int32 Round = 0; Round < RoundsBeforeRefill; ++Round)
				{
					Executor.Update();
				}
				REQUIRE_MESSAGE(TEXT("The primary sort ended before the refill, so the test checks nothing."), PrimarySortNode->IsSorting());

				// Same count at the same address, as a filter node which refills after a rename
				FRowHandleArray& SourceRows = ArrayNode->GetMutableRows();
				SourceRows.Reset();
				SourceRows.Append(NewRows, FRowHandleArrayView::EFlags::IsUnique);
				ArrayNode->MarkDirty();

				do
				{
					Executor.Update();
				} while (HasTimeLeft() && (SecondarySortNode->IsSorting() || PrimarySortNode->IsSorting()));
				REQUIRE_MESSAGE(TEXT("The sorts did not end in time."), !SecondarySortNode->IsSorting() && !PrimarySortNode->IsSorting());

				TConstArrayView<RowHandle> SortedRowsView = PrimarySortNode->GetRows();
				TArray<RowHandle> SortedRows(SortedRowsView);
				for (int32 Index = 1; Index < SortedRows.Num(); ++Index)
				{
					const FString& Previous = PrimarySorter->Strings[static_cast<int32>(SortedRows[Index - 1].AsNumber())];
					const FString& Current = PrimarySorter->Strings[static_cast<int32>(SortedRows[Index].AsNumber())];
					if (Previous.Compare(Current) > 0)
					{
						CHECK_MESSAGE(TEXT("The rows of the primary sort are not in the order of the primary key."), false);
						break;
					}
				}

				TArray<RowHandle> ExpectedRows = NewRows;
				Algo::Sort(SortedRows);
				Algo::Sort(ExpectedRows);
				CHECK_MESSAGE(TEXT("The rows of the primary sort are not the rows of the source after the refill."),
					CompareRows(SortedRows, ExpectedRows));
			}
		}

		SECTION("The primary sort gets the rows of a secondary sort which has not ended yet")
		{
			// FTedsTableViewerModel builds the chain over a new filter node, which gets its rows only in the first update
			constexpr int32 RowCount = 1000;
			TSharedPtr<FStringCompareColumnSorter> PrimarySorter = MakeShared<FStringCompareColumnSorter>();
			TSharedPtr<FStringCompareColumnSorter> SecondarySorter = MakeShared<FStringCompareColumnSorter>();
			for (int32 Row = 0; Row < RowCount; ++Row)
			{
				PrimarySorter->Strings.Add(FString::Printf(TEXT("%i"), Row % 10));
				SecondarySorter->Strings.Add(FString::Printf(TEXT("%04i"), RowCount - Row));
			}

			TSharedPtr<FRowArrayNode> ArrayNode = MakeShared<FRowArrayNode>(FRowHandleArray());
			TSharedPtr<FRowSortNode> SecondarySortNode = MakeShared<FRowSortNode>(*Storage, ArrayNode, SecondarySorter, FTimespan(1));
			TSharedPtr<FRowCopyNode> CopyNode = MakeShared<FRowCopyNode>(SecondarySortNode);
			TSharedPtr<FRowSortNode> PrimarySortNode = MakeShared<FRowSortNode>(*Storage, CopyNode, PrimarySorter, FTimespan(1));
			FExplicitUpdateExecutor Executor("RowSortNodeTwoSortsFirstUpdateExecutor", PrimarySortNode);

			ArrayNode->GetMutableRows().Append(MakeShuffledRows(RowCount), FRowHandleArrayView::EFlags::IsUnique);
			ArrayNode->MarkDirty();
			Executor.Update();

			REQUIRE_MESSAGE(TEXT("The secondary sort ended in the first update, so the test checks nothing."), SecondarySortNode->IsSorting());
			CHECK_MESSAGE(TEXT("The primary sort has no rows while the secondary sort runs."), PrimarySortNode->GetRows().Num() == RowCount);
		}
	}
}

#endif // #if WITH_TESTS
