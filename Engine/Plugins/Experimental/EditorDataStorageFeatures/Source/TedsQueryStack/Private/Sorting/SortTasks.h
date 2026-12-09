// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <type_traits>
#include "DataStorage/Handles.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/MpscQueue.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Timespan.h"
#include "Misc/TVariant.h"
#include "StructUtils/StructArrayView.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

namespace UE::Editor::DataStorage
{
	class FColumnSorterInterface;
	class FRowHandleArray;
	class ICoreProvider;
}

namespace UE::Editor::DataStorage::QueryStack::Sorting
{
	struct FPrefix
	{
		uint64 Prefix;
		RowHandle Row;
		/** Slot in the sorter's scratch storage for this row, only meaningful if the sorter declared a scratch type. */
		int32 ScratchIndex;
		bool bHasRemainingBytes;
	};

	/**
	 * Element uses during parts of the sort that reorder and require scratch storage.
	 * Keeping them paired guarantees they stay in sync.
	 */
	struct FSortRow
	{
		RowHandle Row = InvalidRowHandle;
		int32 ScratchIndex = INDEX_NONE;
	};

	/**
	 * Selects which pair of sorter functions a task calls. The choice is made when the task is created rather than tested
	 * on every call.
	 */
	enum class EScratchUse : uint8
	{
		None,
		Cached
	};

	/** Adds additional profiling information for Insights at a minor performance cost and profiling noise. */
	extern bool bExtendedProfilingEnabled;

	/**
	 * How many task lengths fit in a budget. Not a task count, but how much of a budget a single task may eat, since a task
	 * can't be stopped once it starts. Shared with the sort node, which sizes batches against the same fraction.
	 */
	inline constexpr int32 TaskLengthsPerBudget = 4;

	/**
	 * Runaway guards rather than tuning values. Below the lower bound scheduling a task costs more than the task does. The upper
	 * bound has to clear the cheapest sorters by a wide margin: a sorter that packs a row handle straight into a prefix costs a
	 * couple of nanoseconds a row, so it legitimately wants hundreds of thousands of rows to fill a task. These only exist so a
	 * bad measurement can't collapse a whole sort into a single task.
	 */
	inline constexpr int32 MinBatchSize = 32;
	inline constexpr int32 MaxBatchSize = 262144;

	/**
	 * The fewest rows a sorting kind is given. Its row count is the point at which rows are compared rather than split again, so
	 * splitting below it costs another pass over the rows rather than another task, and an expensive comparator can legitimately
	 * want to compare only a handful at a time. Below two rows there's nothing to compare. Lower than MinBatchSize because that
	 * one bounds a batch a task is handed, while this one is also the run length the merge starts from, so raising it would size
	 * tasks against something other than the time a comparison takes.
	 */
	inline constexpr int32 MinComparativeRowCount = 2;

	/**
	 * How far above the average a task of a kind is assumed to run, in standard deviations. Set so the estimate covers the spread
	 * of a round rather than its average.
	 */
	inline constexpr double PeakStandardDeviations = 2.0;

	/**
	 * Weight given to the newest round's estimate when following the peak. Rise fast and fall slow, because reading low makes
	 * batches larger and overruns the budget while reading high only costs a few extra dispatches.
	 */
	inline constexpr double PeakRisingSmoothing = 0.25;
	inline constexpr double PeakFallingSmoothing = 0.1;

	/**
	 * Every kind of task that runs, each measured separately because their per-row costs differ by orders of magnitude. The
	 * kinds before SizedCount also have a batch size this node picks; the rest are sized by the data or by the sorter, but
	 * still need a measured cost so the update loop can tell whether one fits in the time it has left.
	 */
	enum class EBatchKind : uint8
	{
		Cache,
		Collect,
		Refresh,
		SortRows,
		SizedCount,
		Bucketize = SizedCount,
		ComparativeSort,
		PrefixComparativeSort,
		Merge,
		Copy,
		RadixSort,
		Count,
		/** Barriers, which are never executed and so never timed. */
		Unmeasured = Count
	};

	/**
	 * What sorting has measured about one column sorter. Held per sorter rather than per sort node because an operation's cost
	 * describes the sorter and the machine it runs on rather than any one sort, so nodes sorting with the same sorter can pool it.
	 */
	struct FSorterMetrics
	{
		explicit FSorterMetrics(FName InIdentifier);

		/**
		 * The metrics for this sorter, created zeroed on first request and kept for the process. Keyed on the identifier because a
		 * sorter is typically built fresh every time its column is. Call only from the thread driving the sort nodes.
		 */
		static TSharedRef<FSorterMetrics> FindOrAdd(FName Identifier);
		/**
		 * The operations a task of this kind performs over RowCount rows: one per row for the kinds that visit each row once, and
		 * RowCount * log2(RowCount) comparisons for the ones that sort or merge. Costs are held per operation rather than per row
		 * so that a measurement doesn't depend on how large the task that produced it happened to be.
		 */
		static double GetOperationCount(EBatchKind Kind, int32 RowCount);
		/** Whether a task of this kind compares its rows against each other rather than visiting each one once. */
		static bool IsSortingKind(EBatchKind Kind);

		/**
		 * Forgets what's been measured, so the next sort calibrates from nothing. Counter ids survive, as an id names a trace
		 * series rather than holding a measurement and reissuing one would split that series in two.
		 */
		void Reset();

		/**
		 * The recommended batch size for a given kind of task within the given budget. Returns zero if nothing of this kind has
		 * been measured yet.
		 */
		int32 GetBatchSize(EBatchKind Kind, FTimespan Budget) const;

		/** Records what a sort measured an operation of this kind to cost, and emits it, so a stored cost is always a traced one. */
		void SetOperationCost(EBatchKind Kind, double PeakNanoseconds);
		/** What an operation of this kind costs. Result returns nanoseconds. */
		double GetOperationCost(EBatchKind Kind) const;
		/** Every kind's cost in nanoseconds, indexed by EBatchKind, for the callers that hand the whole set over in one go. */
		TConstArrayView<double> GetOperationCosts() const;

		/** Emits a batch size the sorter is being run with. Owned by the node that solved it against its budget, so it's passed in. */
		void TraceBatchSize(EBatchKind Kind, int32 BatchSize);
		/**
		 * Emits how long a completed sort took in wall clock milliseconds. Spans every frame the sort ran over, so unlike the
		 * per operation costs it answers how long a user waited rather than how expensive the work was.
		 */
		void TraceSortDuration(double Milliseconds);

		/** The sorter these belong to, and what the trace counters are named after. */
		FName Identifier;

	private:
		/** The most rows a sorting kind can compare within AffordableOperations, searched as k * log2(k) has no closed form inverse. */
		static int32 SolveSortingRowCount(double AffordableOperations);

		void TraceOperationCost(EBatchKind Kind);

		/**
		 * What an operation of each kind costs in nanoseconds, two standard deviations above the mean, indexed by EBatchKind. Above
		 * the mean because a budget is overrun by the expensive tasks in a round and sizing to the average overruns on about half
		 * of them. Zero for a kind no sort has run yet.
		 */
		TArray<double> PeakNanosecondsPerOperation;
		/** Counter per kind carrying the batch size the sorter ran with. */
		TArray<uint16> BatchSizeCounterIds;
		/** Counter per kind carrying what an operation cost. */
		TArray<uint16> OperationCostCounterIds;
		/** Counter carrying how long a whole sort took. */
		uint16 SortDurationCounterId = 0;
	};

	/** Simple task queue system for the various operations needed to sort row handles using a column sorter. */
	class FSortTasks
	{
	public:
		void AddWorkBarrier();
		void CacheRows(TConstArrayView<RowHandle> Rows, FStructArrayView Scratch, const ICoreProvider& Storage,
			TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize);
		void CollectPrefixes(EScratchUse ScratchUse, TArrayView<FPrefix> Output, TConstArrayView<RowHandle> Input,
			FStructArrayView Scratch, const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize);
		void RefreshPrefixes(EScratchUse ScratchUse, TArrayView<FPrefix> Prefixes, FStructArrayView Scratch,
			const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, uint32 ByteIndex, int32 BatchSize);
		void RadixSortPrefixes(TArrayView<FPrefix> Output);
		void BuildSortRows(TArrayView<FSortRow> Output, TConstArrayView<RowHandle> Input, int32 BatchSize);
		void CopyPrefixesToRowHandleArray(TArrayView<RowHandle> Output, TConstArrayView<FPrefix> Input);
		void CopySortRowsToRowHandleArray(TArrayView<RowHandle> Output, TConstArrayView<FSortRow> Input);
		void CopyRowHandleArray(TArrayView<RowHandle> Output, TConstArrayView<RowHandle> Input);
		/** Sorts over RowHandle when the sorter needs no scratch and over FSortRow when it does, so the slot rides along. */
		void ComparativeSortRanges(TArrayView<RowHandle> Rows, FStructArrayView Scratch, const ICoreProvider& Storage,
			TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize);
		void ComparativeSortRanges(TArrayView<FSortRow> Rows, FStructArrayView Scratch, const ICoreProvider& Storage,
			TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize);
		void MergeSortedAdjacentRanges(TArrayView<RowHandle> Array, TArrayView<RowHandle> MergeBuffer, FStructArrayView Scratch,
			const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 SplitPosition);
		void MergeSortedAdjacentRanges(TArrayView<FSortRow> Array, TArrayView<FSortRow> MergeBuffer, FStructArrayView Scratch,
			const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 SplitPosition);
		void BucketizeRange(EScratchUse ScratchUse, TArrayView<RowHandle> Array, TArrayView<FPrefix> Prefixes,
			TArrayView<FPrefix> PrefixesShadow, FStructArrayView Scratch, TSharedPtr<const FColumnSorterInterface> Sorter,
			const ICoreProvider& Storage, int32 PrefixBatchSize, int32 SortBatchSize);

		/**
		 * Hands over what an operation of each kind cost at the expensive end of the spread seen previously, indexed by EBatchKind.
		 * The sort node owns that across sorts, so the first task of a kind can be judged against real numbers instead of nothing.
		 */
		void SetPeakCostPerOperation(TConstArrayView<double> NanosecondsPerOperation);

		void Update(FTimespan AllottedTime);

		/**
		 * What a task of this kind over this many rows should cost, or zero if its cost isn't known yet. Scaled from a per-operation
		 * cost because durations aren't comparable between tasks: a Refresh bucket is whatever size the distribution produced.
		 * Answers whether a task will fit, so it follows an expensive operation rather than an average one.
		 */
		uint64 GetEstimatedTaskCycles(EBatchKind Kind, int32 RowCount) const;

		/**
		 * What an operation of this kind costs two standard deviations above the mean, smoothed across rounds and carried in from
		 * the previous sort. Batch sizes and the admission check both run off this, since a budget is overrun by the expensive
		 * tasks in a round and sizing to the average overruns on about half of them.
		 */
		double GetPeakNanosecondsPerOperation(EBatchKind Kind) const;

		/** Whether or not there are still any tasks remaining. If this is called during update it may not provide accurate results. */
		bool HasRemainingTasks() const;
		/** 
		 * Collects all tasks pending on various threads and compile them together into a list of remaining tasks. This cannot be safely
		 * called if Update is doing work.
		 */
		void PrintRemainingTaskList(FString& Output);

	private:
		/** Holds back the rest of its own chain, leaving every other chain free to run alongside it. */
		struct FChainBarrier {};
		/** Holds back the rest of its chain until the sort has no work outstanding anywhere. */
		struct FWorkBarrier {};
		struct FCacheRowsTask
		{
			TConstArrayView<RowHandle> Rows;
			FStructArrayView Scratch;
			TSharedPtr<const FColumnSorterInterface> Sorter;
			const ICoreProvider& Storage;
		};
		template<EScratchUse ScratchUse>
		struct TCollectPrefixesTask
		{
			TArrayView<FPrefix> Output;
			TConstArrayView<RowHandle> Input;
			FStructArrayView Scratch;
			TSharedPtr<const FColumnSorterInterface> Sorter;
			const ICoreProvider& Storage;
			/** Scratch slot of the first row in this batch. The rest follow contiguously, since Scratch is the whole array here. */
			int32 BaseScratchIndex;
		};
		template<EScratchUse ScratchUse>
		struct TRefreshPrefixesTask
		{
			TArrayView<FPrefix> Prefixes;
			FStructArrayView Scratch;
			TSharedPtr<const FColumnSorterInterface> Sorter;
			const ICoreProvider& Storage;
			uint32 ByteIndex;
		};
		struct FRadixSortPrefixesTask
		{
			TArrayView<FPrefix> Output;
		};
		struct FBuildSortRowsTask
		{
			TArrayView<FSortRow> Output;
			TConstArrayView<RowHandle> Input;
			int32 BaseScratchIndex;
		};
		struct FCopyPrefixesToRowHandleArrayTask
		{
			TArrayView<RowHandle> Output;
			TConstArrayView<FPrefix> Input;
		};
		struct FCopySortRowsToRowHandleArrayTask
		{
			TArrayView<RowHandle> Output;
			TConstArrayView<FSortRow> Input;
		};
		struct FCopyRowHandleArrayTask
		{
			TArrayView<RowHandle> Output;
			TConstArrayView<RowHandle> Input;
		};
		template<EScratchUse ScratchUse, typename ElementType>
		struct TComparativeSortRangeTask
		{
			static_assert((ScratchUse == EScratchUse::Cached) == std::is_same_v<ElementType, FSortRow>,
				"Only FSortRow carries a scratch slot, so it pairs with EScratchUse::Cached and RowHandle with EScratchUse::None.");

			TArrayView<ElementType> Rows;
			FStructArrayView Scratch;
			TSharedPtr<const FColumnSorterInterface> Sorter;
			const ICoreProvider& Storage;
		};
		template<EScratchUse ScratchUse>
		struct TComparativeSortRowHandlePrefixRangeTask
		{
			TArrayView<FPrefix> Rows;
			FStructArrayView Scratch;
			TSharedPtr<const FColumnSorterInterface> Sorter;
			const ICoreProvider& Storage;
		};
		template<EScratchUse ScratchUse, typename ElementType>
		struct TMergeSortedAdjacentRangesTask
		{
			static_assert((ScratchUse == EScratchUse::Cached) == std::is_same_v<ElementType, FSortRow>,
				"Only FSortRow carries a scratch slot, so it pairs with EScratchUse::Cached and RowHandle with EScratchUse::None.");

			TArrayView<ElementType> Array;
			TArrayView<ElementType> MergeBuffer;
			FStructArrayView Scratch;
			TSharedPtr<const FColumnSorterInterface> Sorter;
			const ICoreProvider& Storage;
			int32 SplitPosition;
		};
		template<EScratchUse ScratchUse>
		struct TBucketizeRangesTask
		{
			TArrayView<RowHandle> Array;
			TArrayView<FPrefix> Prefixes;
			TArrayView<FPrefix> PrefixesShadow;
			FStructArrayView Scratch;
			TSharedPtr<const FColumnSorterInterface> Sorter;
			const ICoreProvider& Storage;
			int32 PrefixBatchSize;
			int32 SortBatchSize;
			uint32 Index;
		};
		using TaskVariant = TVariant<
			FChainBarrier,
			FWorkBarrier,
			FCacheRowsTask,
			TCollectPrefixesTask<EScratchUse::None>,
			TCollectPrefixesTask<EScratchUse::Cached>,
			TRefreshPrefixesTask<EScratchUse::None>,
			TRefreshPrefixesTask<EScratchUse::Cached>,
			FRadixSortPrefixesTask,
			FBuildSortRowsTask,
			FCopyPrefixesToRowHandleArrayTask,
			FCopySortRowsToRowHandleArrayTask,
			FCopyRowHandleArrayTask,
			TComparativeSortRangeTask<EScratchUse::None, RowHandle>,
			TComparativeSortRangeTask<EScratchUse::Cached, FSortRow>,
			TComparativeSortRowHandlePrefixRangeTask<EScratchUse::None>,
			TComparativeSortRowHandlePrefixRangeTask<EScratchUse::Cached>,
			TMergeSortedAdjacentRangesTask<EScratchUse::None, RowHandle>,
			TMergeSortedAdjacentRangesTask<EScratchUse::Cached, FSortRow>,
			TBucketizeRangesTask<EScratchUse::None>,
			TBucketizeRangesTask<EScratchUse::Cached>
		>;

		struct FPrefixCollectionBatch
		{
			TaskVariant Task;
			/** Both set where the task is scheduled, since that's the only place that knows the batch size and the slice it cut. */
			EBatchKind Kind = EBatchKind::Unmeasured;
			int32 RowCount = 0;
			bool bCompleted = false;
		};
		
		struct FTaskVisitor
		{
			void operator()(const FChainBarrier& Task);
			void operator()(const FWorkBarrier& Task);
			void operator()(const FCacheRowsTask& Task);
			template<EScratchUse ScratchUse>
			void operator()(const TCollectPrefixesTask<ScratchUse>& Task);
			template<EScratchUse ScratchUse>
			void operator()(const TRefreshPrefixesTask<ScratchUse>& Task);
			void operator()(const FRadixSortPrefixesTask& Task);
			void operator()(const FBuildSortRowsTask& Task);
			void operator()(const FCopyPrefixesToRowHandleArrayTask& Task);
			void operator()(const FCopySortRowsToRowHandleArrayTask& Task);
			void operator()(const FCopyRowHandleArrayTask& Task);
			template<EScratchUse ScratchUse, typename ElementType>
			void operator()(const TComparativeSortRangeTask<ScratchUse, ElementType>& Task);
			template<EScratchUse ScratchUse>
			void operator()(const TComparativeSortRowHandlePrefixRangeTask<ScratchUse>& Task);
			template<EScratchUse ScratchUse, typename ElementType>
			void operator()(const TMergeSortedAdjacentRangesTask<ScratchUse, ElementType>& Task);
			template<EScratchUse ScratchUse>
			void operator()(const TBucketizeRangesTask<ScratchUse>& Task);

			FSortTasks& Owner;
		};

		struct FTaskPrinter
		{
			void operator()(const FChainBarrier& Task);
			void operator()(const FWorkBarrier& Task);
			void operator()(const FCacheRowsTask& Task);
			template<EScratchUse ScratchUse>
			void operator()(const TCollectPrefixesTask<ScratchUse>& Task);
			template<EScratchUse ScratchUse>
			void operator()(const TRefreshPrefixesTask<ScratchUse>& Task);
			void operator()(const FRadixSortPrefixesTask& Task);
			void operator()(const FBuildSortRowsTask& Task);
			void operator()(const FCopyPrefixesToRowHandleArrayTask& Task);
			void operator()(const FCopySortRowsToRowHandleArrayTask& Task);
			void operator()(const FCopyRowHandleArrayTask& Task);
			template<EScratchUse ScratchUse, typename ElementType>
			void operator()(const TComparativeSortRangeTask<ScratchUse, ElementType>& Task);
			template<EScratchUse ScratchUse>
			void operator()(const TComparativeSortRowHandlePrefixRangeTask<ScratchUse>& Task);
			template<EScratchUse ScratchUse, typename ElementType>
			void operator()(const TMergeSortedAdjacentRangesTask<ScratchUse, ElementType>& Task);
			template<EScratchUse ScratchUse>
			void operator()(const TBucketizeRangesTask<ScratchUse>& Task);

			FString& Output;
		};
		
		using TaskChain = TArray<FPrefixCollectionBatch>;
		using TaskReferenceChain = TArray<FPrefixCollectionBatch*>;

		/** One worker's timings per kind, so measuring costs nothing beyond local arithmetic while tasks are in flight. */
		struct FTaskTiming
		{
			/**
			 * Per operation rather than per task, since the batches of one kind differ in size and the last is a remainder. A
			 * count and two sums rather than the values themselves, as that is all a mean and a standard deviation need and it
			 * folds across workers by adding.
			 */
			int32 TaskCount[static_cast<uint8>(EBatchKind::Count)] = {};
			double CyclesPerOperationSum[static_cast<uint8>(EBatchKind::Count)] = {};
			double CyclesPerOperationSquaredSum[static_cast<uint8>(EBatchKind::Count)] = {};
			/**
			 * Counted over all kinds, to tell a round that made no progress from one that did, and to let a worker recognize its
			 * own first task of a round, which runs whether or not it fits the time that's left.
			 */
			int32 TasksRun = 0;
		};

		void AddChainBarrier(TaskChain& Tasks);
		void AddWorkBarrier(TaskChain& Tasks);
		/** Whether this batch holds back the tasks behind it, of either kind. */
		static bool IsBarrier(const FPrefixCollectionBatch& Batch);
		void CacheRows(TaskChain& Tasks, TConstArrayView<RowHandle> Rows, FStructArrayView Scratch,
			const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize);
		template<EScratchUse ScratchUse>
		void CollectPrefixes(TaskChain& Tasks, TArrayView<FPrefix> Output, TConstArrayView<RowHandle> Input,
			FStructArrayView Scratch, const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize);
		template<EScratchUse ScratchUse>
		void RefreshPrefixes(TaskChain& Tasks, TArrayView<FPrefix> Prefixes, FStructArrayView Scratch, const ICoreProvider& Storage,
			TSharedPtr<const FColumnSorterInterface> Sorter, uint32 ByteIndex, int32 BatchSize);
		void RadixSortPrefixes(TaskChain& Tasks, TArrayView<FPrefix> Output);
		void BuildSortRows(TaskChain& Tasks, TArrayView<FSortRow> Output, TConstArrayView<RowHandle> Input, int32 BatchSize);
		void CopyPrefixesToRowHandleArray(TaskChain& Tasks, TArrayView<RowHandle> Output, TConstArrayView<FPrefix> Input);
		void CopySortRowsToRowHandleArray(TaskChain& Tasks, TArrayView<RowHandle> Output, TConstArrayView<FSortRow> Input);
		void CopyRowHandleArray(TaskChain& Tasks, TArrayView<RowHandle> Output, TConstArrayView<RowHandle> Input);
		template<EScratchUse ScratchUse, typename ElementType>
		void ComparativeSortRanges(TaskChain& Tasks, TArrayView<ElementType> Rows, FStructArrayView Scratch,
			const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize);
		template<EScratchUse ScratchUse>
		void ComparativeSortRowHandlePrefixRanges(TaskChain& Tasks, TArrayView<FPrefix> Rows, FStructArrayView Scratch,
			const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter);
		template<EScratchUse ScratchUse, typename ElementType>
		void MergeSortedAdjacentRanges(TaskChain& Tasks, TArrayView<ElementType> Array, TArrayView<ElementType> MergeBuffer,
			FStructArrayView Scratch, const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter,
			int32 SplitPosition);
		template<EScratchUse ScratchUse>
		void BucketizeRange(TaskChain& Tasks, TArrayView<RowHandle> Array, TArrayView<FPrefix> Prefixes,
			TArrayView<FPrefix> PrefixesShadow, FStructArrayView Scratch, TSharedPtr<const FColumnSorterInterface> Sorter,
			const ICoreProvider& Storage, int32 PrefixBatchSize, int32 SortBatchSize,
			uint32 ByteIndex);

		void BuildTaskChain(TaskReferenceChain& Output);
		void RemoveCompletedTasks();

		TMpscQueue<TaskChain> PendingTasksQueue;
		TArray<TaskChain> PendingTasks;
		TaskChain MainTaskList;
		TaskReferenceChain LocalTaskChain;
		/** Held across updates rather than declared locally so the per-worker slots keep their capacity between rounds. */
		TArray<FTaskTiming> TaskTimingContexts;

		/**
		 * Seeded from the sort node and then followed round by round, so a kind that proves expensive is charged for it during
		 * the same sort rather than only in the next one. Written only by the thread driving Update, between rounds, so workers
		 * can read it without synchronization.
		 */
		double PeakCyclesPerOperation[static_cast<uint8>(EBatchKind::Count)] = {};

		bool bIsUpdating = false;
	};
} // namespace UE::Editor::DataStorage::QueryStack::Sorting