// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Math/NumericLimits.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Timespan.h"
#include "TedsQueryStackInterfaces.h"
#include "Templates/FunctionFwd.h"
#include "Templates/PimplPtr.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::DataStorage::QueryStack::Sorting
{
	// Which tasks a batch size applies to. Defined with the tasks themselves, which this node is built on top of.
	enum class EBatchKind : uint8;
	// What sorting has measured about a column sorter, shared by every node sorting with that sorter.
	struct FSorterMetrics;
}

namespace UE::Editor::DataStorage::QueryStack
{
	namespace Private
	{
		// Information used only when sorting is active.
		struct FSortContext;
	}

	/**
	 * Sorts the rows in the parent node using a provided column sorter. Column sorters can be found on TEDS UI widget constructors,
	 * or custom sorters can be created.
	 */
	class FRowSortNode : public IRowNode
	{
	public:
		TEDSQUERYSTACK_API FRowSortNode(ICoreProvider& InStorage, TSharedPtr<IRowNode> InParent,
			FTimespan InMaxFrameDuration = FTimespan::FromMilliseconds(2));
		TEDSQUERYSTACK_API FRowSortNode(ICoreProvider& InStorge, TSharedPtr<IRowNode> InParent,
			TSharedPtr<const FColumnSorterInterface> InColumnSorter, FTimespan InMaxFrameDuration = FTimespan::FromMilliseconds(2));
		virtual ~FRowSortNode() override = default;

		TEDSQUERYSTACK_API void SetColumnSorter(TSharedPtr<const FColumnSorterInterface> InColumnSorter);
		TEDSQUERYSTACK_API TSharedPtr<const FColumnSorterInterface> GetColumnSorter() const;
		TEDSQUERYSTACK_API bool IsSorting() const;

		TEDSQUERYSTACK_API virtual RevisionId GetRevision() const override;
		TEDSQUERYSTACK_API virtual void VisitParents(ParentListCallback Callback) override;
		TEDSQUERYSTACK_API virtual FRowHandleArrayView GetRows() const override;
		TEDSQUERYSTACK_API virtual FRowHandleArray& GetMutableRows() override;

	protected:
		TEDSQUERYSTACK_API virtual void Update(FTimespan AllottedTime) override;
	
	private:
		/**
		 * How much of a step's budget is adopted when it comes in above what's been seen so far, and when it comes in below. Fall
		 * fast and rise slow, because sizing tasks against more time than a step turns out to have overruns that step while sizing
		 * against less only costs extra dispatches.
		 */
		static constexpr double BudgetRisingSmoothing = 0.1;
		static constexpr double BudgetFallingSmoothing = 0.35;

		/**
		 * Everything the node derives from its own budget, as opposed to what the sorter's metrics hold. A sorter's metrics are
		 * shared by every node using that sorter, so a budget derived value can't live there. Every field is solved fresh when a
		 * sort is set up, so nothing here survives to be stale.
		 */
		struct FCalibration
		{
			/** Rows per task, one entry per kind this node sizes, sized on construction so the enum needn't be visible here. */
			TArray<int32> CalibratedBatchSizes;
			/**
			 * Rows below which a whole sort skips the prefix pass, and rows below which a bucket is comparative sorted rather than
			 * split again. One per kind because only one of the two is reachable from each: skipping the prefix pass runs a full
			 * compare on every pair, while a bucket only compares rows whose prefixes tied, which is the cheaper of the two. Both
			 * come from the metrics, which answer how many rows of a kind fit a budget. Zero until a sort has been set up.
			 */
			int32 ComparativeSortCutoff = 0;
			int32 PrefixComparativeSortCutoff = 0;
		};

		/** Rows per parallel task for one kind of work, as solved for the sort being set up. */
		int32 GetCalibratedBatchSize(Sorting::EBatchKind Kind) const;
		/**
		 * The row count at which a bucket stops being split further and is comparative sorted instead. That sort arrives as a
		 * single task covering the whole bucket, so the cutoff is also the cap on the largest task a sort can be asked to run. It's
		 * what fits Budget once a comparison of that kind has been measured, and the smallest task worth dispatching until one has.
		 */
		int32 GetComparativeSortCutoff(Sorting::EBatchKind Kind, FTimespan Budget) const;
		/**
		 * Folds the budget this step was given into the estimate the next sort sizes itself against. Called for every step, whether
		 * or not one starts a sort, so the estimate keeps following the frame while a node has nothing to do.
		 */
		void UpdateBudgetEstimate(FTimespan StepBudget);
		/**
		 * Sets each kind's batch size to the rows that fit a fixed fraction of the sort's budget, from what an operation cost the
		 * previous sort. Answers to the budget this sort is starting under rather than an average of past ones, so a step that has
		 * half the time of the last one halves its tasks instead of trailing the change by several sorts.
		 */
		void CalibrateBatchSizes(FTimespan Budget);
		/** Takes over the per row costs the finished sort measured, which is what the next sort sizes itself against. */
		void RecordRowCosts();
		/**
		 * Opens the Insights region covering a whole sort and starts the clock its duration is measured against. The region is
		 * closed by the sort context it belongs to, so a sort that's abandoned still shows where its time went.
		 */
		void BeginSortMeasurement();
		/** Traces how long the finished sort took, across every frame it spanned. Only a sort that reached the end has one. */
		void RecordSortDuration();

		/** Allocates the per-row scratch storage if the column sorter declared a type for it. */
		void SetupScratchStorage(int32 RowCount);
		/** Pairs every row with its scratch slot so the comparative paths can reorder both together. */
		void SetupSortRows(FRowHandleArrayView Rows);
		/**
		 * Storage for a sort that writes its result a bucket at a time. Such a result is only a valid ordering once every
		 * position has been written, so it can't be built in the rows the parent hands out: abandoning it partway would leave
		 * those holding some rows twice and others not at all, and the next sort would read that back in as its input.
		 */
		void SetupOutputRows(int32 RowCount);
		void SetupFixedSize64();
		void SetupFixedSizeOnly();
		void SetupComparativeSort();
		void SetupHybridSort();
		
		TSharedPtr<const FColumnSorterInterface> ColumnSorter;
		TSharedPtr<IRowNode> Parent;
		
		TPimplPtr<Private::FSortContext> SortContext;

		FTimespan MaxFrameDuration;
		/** The budget a sort sizes its tasks against, following the steps a node is given. Zero until the first of them. */
		FTimespan BudgetEstimate;
		FCalibration Calibration;
		TSharedPtr<Sorting::FSorterMetrics> Metrics;
		RevisionId LastUpdatedRevision = TNumericLimits<RevisionId>::Max();
		RevisionId Revision = UninitializedRevisionId;
		
		ICoreProvider& Storage;
		
		bool bIsParentUnique = false;
	};
} // namespace UE::Editor::DataStorage::QueryStack
