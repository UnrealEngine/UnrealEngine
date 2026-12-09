// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsRowSortNode.h"

#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Async/ParallelFor.h"
#include "CoreGlobals.h"
#include "DataStorage/Debug/Log.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "Sorting/ScratchStructArray.h"
#include "Sorting/SortTasks.h"

namespace UE::Editor::DataStorage::QueryStack
{
	namespace Private
	{

		/** Whether tasks should call the column sorter's cached functions or the ones that take no scratch. */
		static Sorting::EScratchUse GetScratchUse(const FColumnSorterInterface& Sorter)
		{
			return Sorter.GetScratchType() != nullptr ? Sorting::EScratchUse::Cached : Sorting::EScratchUse::None;
		}

		struct FSortContext
		{
			TArray<Sorting::FPrefix> PrefixArray;
			TArray<Sorting::FPrefix> PrefixShadowArray;
			TArray<RowHandle> RowHandleArray;
			/** Destination for paths that write their result a bucket at a time. Empty for paths that write theirs in one task. */
			TArray<RowHandle> OutputRowArray;
			TArray<Sorting::FSortRow> SortRowArray;
			TArray<Sorting::FSortRow> SortRowShadowArray;
			Sorting::FScratchStructArray Scratch;
			Sorting::FSortTasks Tasks;
			/** Number of rows this sort was set up for, taken before any task runs so it survives the parent changing underneath. */
			int32 RowCount = 0;
			/** When the sort was set up, so its duration covers every frame it spans rather than the work inside one of them. */
			uint64 StartCycles = 0;
			/** The Insights region covering this sort. Zero when regions aren't being traced. */
			uint64 RegionId = 0;

			~FSortContext();
		};

		FSortContext::~FSortContext()
		{
			// Destroying a scratch entry walks a pointer per element, so it's handed off rather than paid for on this thread.
			// Shutdown has no later frame to defer into and a queued task no defined end there, so it releases in place.
			if (!IsEngineExitRequested())
			{
				Scratch.ResetAsync();
			}
			else
			{
				Scratch.Reset();
			}

			if (RegionId != 0)
			{
				// Closed here rather than on the paths that finish a sort, because a sort is also thrown away when the node is
				// destroyed, and the query stack rebuilds its nodes on every keystroke in the Outliner's search box.
				TRACE_END_REGION_WITH_ID(RegionId);
			}
		}
	} // namespace Private

	FRowSortNode::FRowSortNode(ICoreProvider& InStorage, TSharedPtr<IRowNode> InParent,
		FTimespan InMaxFrameDuration)
		: Parent(MoveTemp(InParent))
		, MaxFrameDuration(InMaxFrameDuration)
		, Storage(InStorage)
	{
		Calibration.CalibratedBatchSizes.SetNumZeroed(static_cast<uint8>(Sorting::EBatchKind::SizedCount));
	}

	FRowSortNode::FRowSortNode(ICoreProvider& InStorage, TSharedPtr<IRowNode> InParent,
		TSharedPtr<const FColumnSorterInterface> InColumnSorter, FTimespan InMaxFrameDuration)
		: ColumnSorter(MoveTemp(InColumnSorter))
		, Parent(MoveTemp(InParent))
		, MaxFrameDuration(InMaxFrameDuration)
		, Storage(InStorage)
	{
		checkf(ColumnSorter == nullptr || !ColumnSorter->GetIdentifier().IsNone(),
			TEXT("A column sorter has no identifier, so nothing measured about it can be told apart from any other sorter."));

		Calibration.CalibratedBatchSizes.SetNumZeroed(static_cast<uint8>(Sorting::EBatchKind::SizedCount));
		if (ColumnSorter)
		{
			Metrics = Sorting::FSorterMetrics::FindOrAdd(ColumnSorter->GetIdentifier());
		}

		UE_LOGF(LogEditorDataStorage, VeryVerbose, "TEDS Sorting: Node ctor Node=0x%p Id=%ls Record=0x%p",
			static_cast<const void*>(this), ColumnSorter ? *ColumnSorter->GetIdentifier().ToString() : TEXT("<none>"),
			static_cast<const void*>(Metrics.Get()));
	}

	void FRowSortNode::SetColumnSorter(TSharedPtr<const FColumnSorterInterface> InColumnSorter)
	{
		checkf(InColumnSorter == nullptr || !InColumnSorter->GetIdentifier().IsNone(),
			TEXT("A column sorter has no identifier, so nothing measured about it can be told apart from any other sorter."));

		// Always set this even if it can cause some redundant extra work. It can be that child nodes, such as the node that reverses order
		// or a secondary sort, was called and a new pass is needed to sort everything back in the correct order.
		ColumnSorter = MoveTemp(InColumnSorter);
		if (ColumnSorter)
		{
			Metrics = Sorting::FSorterMetrics::FindOrAdd(ColumnSorter->GetIdentifier());
		}
		else
		{
			Metrics.Reset();
		}

		UE_LOGF(LogEditorDataStorage, VeryVerbose, "TEDS Sorting: SetColumnSorter Node=0x%p Id=%ls Record=0x%p Sorting=%i",
			static_cast<const void*>(this), ColumnSorter ? *ColumnSorter->GetIdentifier().ToString() : TEXT("<none>"),
			static_cast<const void*>(Metrics.Get()), SortContext.IsValid() ? 1 : 0);

		// Restart sort on next update.
		LastUpdatedRevision = TNumericLimits<RevisionId>::Max();
	}
	
	TSharedPtr<const FColumnSorterInterface> FRowSortNode::GetColumnSorter() const
    {
    	return ColumnSorter;
    }

	bool FRowSortNode::IsSorting() const
	{
		return SortContext.IsValid();
	}

	INode::RevisionId FRowSortNode::GetRevision() const
	{
		return Revision;
	}

	void FRowSortNode::Update(FTimespan AllottedTime)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE("[TEDS Sorting] Sort node update");

		// If the update is uncapped then limit to the requested upper limit as otherwise the editor can lock up for a long time.
		// If there's explicit time assigned, use as much of it as needed, even if it exceeds the maximum duration that's
		// specified because TEDS is telling this function that's the amount of time that's available.
		FTimespan StepDuration = AllottedTime == INode::UnlimitedTime ? MaxFrameDuration : AllottedTime;
		// Before anything is taken out of the step, since what a sort sizes itself against is the time it's handed each frame rather
		// than what's left of this one.
		UpdateBudgetEstimate(StepDuration);

		if (Parent->GetRevision() != LastUpdatedRevision)
		{
			LastUpdatedRevision = Parent->GetRevision();

			if (ColumnSorter)
			{
				const uint64 SetupStartTime = FPlatformTime::Cycles64();

				// The costs a sort starts from, paired with the sizes CalibrateBatchSizes solves out of them below.
				{
					TConstArrayView<double> Costs = Metrics->GetOperationCosts();
					UE_LOGF(LogEditorDataStorage, VeryVerbose,
						"TEDS Sorting: Setup Node=0x%p Id=%ls Record=0x%p ParentRev=%llu Abandoned=%i Rows=%i Budget=%.3fms Estimate=%.3fms "
						"Costs[Cache=%.1f Collect=%.1f Refresh=%.1f SortRows=%.1f Bucketize=%.1f Comparative=%.1f PrefixComparative=%.1f]",
						static_cast<const void*>(this), *ColumnSorter->GetIdentifier().ToString(),
						static_cast<const void*>(Metrics.Get()),
						static_cast<uint64>(LastUpdatedRevision),
						SortContext.IsValid() && SortContext->Tasks.HasRemainingTasks() ? 1 : 0,
						Parent->GetRows().Num(), StepDuration.GetTotalMilliseconds(), BudgetEstimate.GetTotalMilliseconds(),
						Costs[static_cast<uint8>(Sorting::EBatchKind::Cache)],
						Costs[static_cast<uint8>(Sorting::EBatchKind::Collect)],
						Costs[static_cast<uint8>(Sorting::EBatchKind::Refresh)],
						Costs[static_cast<uint8>(Sorting::EBatchKind::SortRows)],
						Costs[static_cast<uint8>(Sorting::EBatchKind::Bucketize)],
						Costs[static_cast<uint8>(Sorting::EBatchKind::ComparativeSort)],
						Costs[static_cast<uint8>(Sorting::EBatchKind::PrefixComparativeSort)]);
				}

				// If there's already a sort in progress, this will effectively cancel it, clean it up and start a new one. Safe
				// because the ParallelFor driving the tasks is synchronous, so nothing is left holding a view into the context
				// once an update returns.
				SortContext = MakePimpl<Private::FSortContext>();
				SortContext->RowCount = Parent->GetRows().Num();
				BeginSortMeasurement();
				// What a row cost previously is the only basis the first task of each kind has for judging whether it fits
				// in the time that's left, since this sort hasn't measured anything yet.
				SortContext->Tasks.SetPeakCostPerOperation(Metrics->GetOperationCosts());
				// The setup below hands each task list its batch size, so the sizes have to be solved before it runs. Done here
				// against the estimate rather than this step, since the lists are built once and every later step lives with them.
				CalibrateBatchSizes(BudgetEstimate);

				switch (ColumnSorter->GetSortType())
				{
				case FColumnSorterInterface::ESortType::FixedSize64:
					SetupFixedSize64();
					break;
				case FColumnSorterInterface::ESortType::FixedSizeOnly:
					SetupFixedSizeOnly();
					break;
				case FColumnSorterInterface::ESortType::ComparativeSort:
					SetupComparativeSort();
					break;
				case FColumnSorterInterface::ESortType::HybridSort:
					SetupHybridSort();
					break;
				default:
					checkf(false, TEXT("Unsupported sort type: %i"), static_cast<int32>(ColumnSorter->GetSortType()));
					break;
				}

				// Setting a sort up runs on this thread and inside this update, so it's time the tasks below no longer have.
				const FTimespan SetupDuration = FTimespan::FromSeconds(
					FPlatformTime::GetSecondsPerCycle64() * static_cast<double>(FPlatformTime::Cycles64() - SetupStartTime));
				StepDuration = FMath::Max(StepDuration - SetupDuration, FTimespan::Zero());
			}
			else
			{
				UE_LOGF(LogEditorDataStorage, VeryVerbose, "TEDS Sorting: Abandon Node=0x%p Reason=NoSorter Sorting=%i",
					static_cast<const void*>(this), SortContext.IsValid() ? 1 : 0);

				// A sort in flight has no sorter left to finish it with, and everything below here needs one. Abandoned rather
				// than drained, since what it measured is only half a sort's worth and would misrepresent the sorter it came from.
				SortContext.Reset();
				Revision++;
			}
		}

		if (SortContext)
		{
			if (SortContext->Tasks.HasRemainingTasks())
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("[TEDS Sorting] Sorter '%s' tasks"), 
					*ColumnSorter->GetShortName().ToString()));

				SortContext->Tasks.Update(StepDuration);
			}

			// Check remaining tasks again as the update above could have added new tasks.
			if (!SortContext->Tasks.HasRemainingTasks())
			{
				// No work left, so the sort context goes and further processing stops.
				Revision++;
				RecordRowCosts();
				RecordSortDuration();
				SortContext.Reset();
			}
		}
	}

	void FRowSortNode::VisitParents(ParentListCallback Callback)
	{
		Callback(Parent);
	}

	int32 FRowSortNode::GetCalibratedBatchSize(Sorting::EBatchKind Kind) const
	{
		checkf(Kind < Sorting::EBatchKind::SizedCount,
			TEXT("Asked for the batch size of task kind %i, which is sized by the data or the sorter rather than by this node."),
			static_cast<int32>(Kind));

		return Calibration.CalibratedBatchSizes[static_cast<uint8>(Kind)];
	}

	int32 FRowSortNode::GetComparativeSortCutoff(Sorting::EBatchKind Kind, FTimespan Budget) const
	{
		// How many rows of this kind fit the share of the budget one task may take. A bucket at or under this is compared rather
		// than split again, so the answer is entirely about the time a task has and needs nothing from the sorter.
		int32 Result = Metrics->GetBatchSize(Kind, Budget);
		if (Result == 0)
		{
			// Each of the two kinds is reachable from one branch of a hybrid sort alone, so a kind that hasn't run has no cost of
			// its own. The other kind's comparisons are the nearest measurement there is.
			Result = Metrics->GetBatchSize(Kind == Sorting::EBatchKind::ComparativeSort
				? Sorting::EBatchKind::PrefixComparativeSort
				: Sorting::EBatchKind::ComparativeSort, Budget);
		}
		if (Result == 0)
		{
			// Nothing comparative has been measured at all. The whole cutoff arrives as one task that can't be stopped once it
			// starts, so an unmeasured sorter is held to the smallest task worth dispatching. The sort that runs it is the one
			// that measures what it should have been.
			Result = Sorting::MinBatchSize;
		}
		return Result;
	}

	void FRowSortNode::UpdateBudgetEstimate(FTimespan StepBudget)
	{
		if (!BudgetEstimate.IsZero())
		{
			const double Smoothing = StepBudget < BudgetEstimate ? BudgetFallingSmoothing : BudgetRisingSmoothing;
			BudgetEstimate = BudgetEstimate * (1.0 - Smoothing) + StepBudget * Smoothing;
		}
		else
		{
			// Nothing to follow yet, and starting from zero would size a cold node's first sort entirely from the batch floors.
			BudgetEstimate = StepBudget;
		}
	}

	void FRowSortNode::CalibrateBatchSizes(FTimespan Budget)
	{
		Calibration.ComparativeSortCutoff = GetComparativeSortCutoff(Sorting::EBatchKind::ComparativeSort, Budget);
		Calibration.PrefixComparativeSortCutoff =
			GetComparativeSortCutoff(Sorting::EBatchKind::PrefixComparativeSort, Budget);
		Metrics->TraceBatchSize(Sorting::EBatchKind::ComparativeSort, Calibration.ComparativeSortCutoff);
		Metrics->TraceBatchSize(Sorting::EBatchKind::PrefixComparativeSort, Calibration.PrefixComparativeSortCutoff);

		for (uint8 KindIndex = 0; KindIndex < static_cast<uint8>(Sorting::EBatchKind::SizedCount); ++KindIndex)
		{
			const Sorting::EBatchKind Kind = static_cast<Sorting::EBatchKind>(KindIndex);
			const int32 Size = Metrics->GetBatchSize(Kind, Budget);
			// A kind with nothing measured starts as small as a task is worth dispatching. Cheap to run and cheap to be wrong
			// about, and the sort it runs in is the one that measures what it should have been.
			Calibration.CalibratedBatchSizes[KindIndex] = Size > 0 ? Size : Sorting::MinBatchSize;
			Metrics->TraceBatchSize(Kind, Calibration.CalibratedBatchSizes[KindIndex]);
		}

		UE_LOGF(LogEditorDataStorage, VeryVerbose,
			"TEDS Sorting: Calibrated Node=0x%p Sizes[Cache=%i Collect=%i Refresh=%i SortRows=%i] "
			"Cutoffs[Comparative=%i PrefixComparative=%i]",
			static_cast<const void*>(this),
			Calibration.CalibratedBatchSizes[static_cast<uint8>(Sorting::EBatchKind::Cache)],
			Calibration.CalibratedBatchSizes[static_cast<uint8>(Sorting::EBatchKind::Collect)],
			Calibration.CalibratedBatchSizes[static_cast<uint8>(Sorting::EBatchKind::Refresh)],
			Calibration.CalibratedBatchSizes[static_cast<uint8>(Sorting::EBatchKind::SortRows)],
			Calibration.ComparativeSortCutoff, Calibration.PrefixComparativeSortCutoff);
	}

	void FRowSortNode::RecordRowCosts()
	{
		int32 WrittenCount = 0;
		// A sort too small to fill a single batch spends most of itself on the fixed cost of running at all, so it reads far more
		// expensive per operation than the sorter is. MinBatchSize is the same threshold from the other side, the count below
		// which dispatching a task costs more than the task does.
		if (SortContext->RowCount >= Sorting::MinBatchSize)
		{
			for (uint8 KindIndex = 0; KindIndex < static_cast<uint8>(Sorting::EBatchKind::Count); ++KindIndex)
			{
				const Sorting::EBatchKind Kind = static_cast<Sorting::EBatchKind>(KindIndex);
				const double Cost = SortContext->Tasks.GetPeakNanosecondsPerOperation(Kind);
				if (Cost <= 0.0)
				{
					// The sort ran no tasks of this kind, so it has nothing to say about what an operation costs.
					continue;
				}

				// Taken as it stands rather than smoothed again here, since the tasks already followed it round by round.
				Metrics->SetOperationCost(Kind, Cost);
				++WrittenCount;
			}
		}

		// A written count of zero against a row count below MinBatchSize is a sort that was deliberately not recorded.
		UE_LOGF(LogEditorDataStorage, VeryVerbose,
			"TEDS Sorting: Recorded Node=0x%p Id=%ls Record=0x%p Rows=%i Written=%i Comparative=%.1f PrefixComparative=%.1f",
			static_cast<const void*>(this), *ColumnSorter->GetIdentifier().ToString(),
			static_cast<const void*>(Metrics.Get()), SortContext->RowCount, WrittenCount,
			Metrics->GetOperationCost(Sorting::EBatchKind::ComparativeSort),
			Metrics->GetOperationCost(Sorting::EBatchKind::PrefixComparativeSort));
	}

	void FRowSortNode::BeginSortMeasurement()
	{
		SortContext->StartCycles = FPlatformTime::Cycles64();
		if (SHOULD_TRACE_REGION())
		{
			// A region rather than a profiler scope because a sort spans as many frames as its budget needs, and a scope has to
			// open and close inside one. Identified by id rather than by name, since the table viewer runs two nodes through the
			// same sorter at once and two regions of one name can't be told apart.
			SortContext->RegionId = TRACE_BEGIN_REGION_WITH_ID(
				*FString::Printf(TEXT("TEDS Sort: %s"), *ColumnSorter->GetIdentifier().ToString()), TEXT("TEDS"));
		}
	}

	void FRowSortNode::RecordSortDuration()
	{
		const double Milliseconds = FPlatformTime::GetSecondsPerCycle64() *
			static_cast<double>(FPlatformTime::Cycles64() - SortContext->StartCycles) * 1000.0;
		Metrics->TraceSortDuration(Milliseconds);
	}

	void FRowSortNode::SetupScratchStorage(int32 RowCount)
	{
		SortContext->Scratch.Initialize(ColumnSorter->GetScratchType(), RowCount);
		SortContext->Tasks.CacheRows(Parent->GetRows(), SortContext->Scratch.GetView(), Storage, ColumnSorter,
			GetCalibratedBatchSize(Sorting::EBatchKind::Cache));
		SortContext->Tasks.AddWorkBarrier();
	}

	void FRowSortNode::SetupSortRows(FRowHandleArrayView Rows)
	{
		SortContext->SortRowArray.AddUninitialized(Rows.Num());
		SortContext->Tasks.BuildSortRows(SortContext->SortRowArray, Rows,
			GetCalibratedBatchSize(Sorting::EBatchKind::SortRows));
		SortContext->Tasks.AddWorkBarrier();
	}

	void FRowSortNode::SetupOutputRows(int32 RowCount)
	{
		SortContext->OutputRowArray.AddUninitialized(RowCount);
	}

	void FRowSortNode::SetupFixedSize64()
	{
		FRowHandleArrayView Rows = Parent->GetRows();
		// A radix sort covers the whole array in one task that can't be stopped once it starts, so it's only worth taking while
		// the array fits the share of a budget a task may have. Zero means nothing has measured it yet, which is admitted at any
		// size because only a radix task measures a radix sort: refusing one while unmeasured leaves the kind unmeasured for the
		// process and the path unreachable. The bucketize alternative heads with a whole array task of its own, so what's at stake
		// is the difference between the two rather than one unstoppable task against none.
		const int32 RadixSortRowCount = Metrics->GetBatchSize(Sorting::EBatchKind::RadixSort, BudgetEstimate);
		if (RadixSortRowCount == 0 || Rows.Num() <= RadixSortRowCount)
		{
			FRowHandleArray& MutableRows = Parent->GetMutableRows();
			TArrayView<RowHandle> RowView = MutableRows.GetMutableRows(MutableRows.IsUnique()
				? FRowHandleArray::EFlags::IsUnique
				: FRowHandleArray::EFlags::None);
			SortContext->PrefixArray.AddUninitialized(Rows.Num());
			SortContext->Tasks.CollectPrefixes(Private::GetScratchUse(*ColumnSorter), SortContext->PrefixArray, Rows, SortContext->Scratch.GetView(), Storage,
				ColumnSorter, GetCalibratedBatchSize(Sorting::EBatchKind::Collect));
			SortContext->Tasks.AddWorkBarrier();

			SortContext->Tasks.RadixSortPrefixes(SortContext->PrefixArray);
			SortContext->Tasks.AddWorkBarrier();

			SortContext->Tasks.CopyPrefixesToRowHandleArray(RowView, SortContext->PrefixArray);
		}
		else
		{
			// Too many rows for one task, so the prefixes are sorted a bucket at a time instead, which is parallel and admission
			// checked per bucket. A fixed size 64 prefix is complete at the first byte and so never asks for a refresh, which
			// makes it a special case of the fixed size path rather than a different problem.
			UE_LOGF(LogEditorDataStorage, VeryVerbose,
				"TEDS Sorting: Bucketizing a fixed size 64 sort Node=0x%p Rows=%i RadixSortFits=%i",
				static_cast<const void*>(this), Rows.Num(), RadixSortRowCount);
			SetupFixedSizeOnly();
		}
	}

	void FRowSortNode::SetupFixedSizeOnly()
	{
		FRowHandleArrayView Rows = Parent->GetRows();
		if (ColumnSorter->GetScratchType() != nullptr)
		{
			SetupScratchStorage(Rows.Num());
		}

		SortContext->PrefixArray.AddUninitialized(Rows.Num());
		SortContext->Tasks.CollectPrefixes(Private::GetScratchUse(*ColumnSorter), SortContext->PrefixArray, Rows, SortContext->Scratch.GetView(), Storage,
			ColumnSorter, GetCalibratedBatchSize(Sorting::EBatchKind::Collect));
		SortContext->Tasks.AddWorkBarrier();

		SortContext->PrefixShadowArray.AddUninitialized(Rows.Num());
		SetupOutputRows(Rows.Num());
		SortContext->Tasks.BucketizeRange(Private::GetScratchUse(*ColumnSorter), SortContext->OutputRowArray, SortContext->PrefixArray,
			SortContext->PrefixShadowArray, SortContext->Scratch.GetView(), ColumnSorter, Storage,
			GetCalibratedBatchSize(Sorting::EBatchKind::Refresh),
			0 /* Never fall down to a comparative sort. The assumption is that this is called when all prefixes are the same limited size, though this is not mandatory. */);
		SortContext->Tasks.AddWorkBarrier();

		FRowHandleArray& MutableRows = Parent->GetMutableRows();
		FRowHandleArray::EFlags Flags = MutableRows.IsUnique() ? FRowHandleArray::EFlags::IsUnique : FRowHandleArray::EFlags::None;
		SortContext->Tasks.CopyRowHandleArray(MutableRows.GetMutableRows(Flags), SortContext->OutputRowArray);
	}

	void FRowSortNode::SetupComparativeSort()
	{
		FRowHandleArray& MutableRows = Parent->GetMutableRows();
		FRowHandleArray::EFlags Flags = MutableRows.IsUnique() ? FRowHandleArray::EFlags::IsUnique : FRowHandleArray::EFlags::None;
		// The runs the comparative sort leaves behind are what the merge starts from, so the two take one number rather than two.
		// A merge that split anywhere else would read across a boundary nothing had sorted. It follows the sort's size rather than
		// its own measured cost for that reason, and Merge is still measured, since the update loop judges whether one fits.
		// The levels double until one covers the array, so the last merge is a single task over every row and runs whatever the
		// budget has left.
		const int32 SortBatchSize = Calibration.ComparativeSortCutoff;
		if (ColumnSorter->GetScratchType() != nullptr)
		{
			// Sort pairs of a row and its scratch slot so the slot survives the reordering, then write the rows back out.
			SetupScratchStorage(MutableRows.Num());
			SetupSortRows(Parent->GetRows());

			SortContext->Tasks.ComparativeSortRanges(SortContext->SortRowArray, SortContext->Scratch.GetView(), Storage, ColumnSorter,
				SortBatchSize);
			SortContext->Tasks.AddWorkBarrier();

			SortContext->SortRowShadowArray.AddUninitialized(MutableRows.Num() / 2); // Only for the right portion of the merge.
			SortContext->Tasks.MergeSortedAdjacentRanges(SortContext->SortRowArray, SortContext->SortRowShadowArray,
				SortContext->Scratch.GetView(), Storage, ColumnSorter, SortBatchSize);
			SortContext->Tasks.AddWorkBarrier();

			SortContext->Tasks.CopySortRowsToRowHandleArray(MutableRows.GetMutableRows(Flags), SortContext->SortRowArray);
		}
		else
		{
			SortContext->Tasks.ComparativeSortRanges(MutableRows.GetMutableRows(Flags), SortContext->Scratch.GetView(), Storage,
				ColumnSorter, SortBatchSize);
			SortContext->Tasks.AddWorkBarrier();

			SortContext->RowHandleArray.AddUninitialized(MutableRows.Num() / 2); // Used only for the right portion of the merge for temporary storage.
			SortContext->Tasks.MergeSortedAdjacentRanges(MutableRows.GetMutableRows(Flags), SortContext->RowHandleArray,
				SortContext->Scratch.GetView(), Storage, ColumnSorter, SortBatchSize);
		}
	}

	void FRowSortNode::SetupHybridSort()
	{
		FRowHandleArray& MutableRows = Parent->GetMutableRows();
		FRowHandleArrayView Rows = Parent->GetRows();
		if (ColumnSorter->GetScratchType() != nullptr)
		{
			SetupScratchStorage(Rows.Num());
		}

		// The branch tests the cutoff of the kind the arm below it runs, so the arm that skips the prefix pass stays covered by a
		// single comparative task: it's only reached when the row count is under the cutoff it then sorts with.
		if (Rows.Num() >= Calibration.ComparativeSortCutoff)
		{
			SortContext->PrefixArray.AddUninitialized(Rows.Num());
			SortContext->Tasks.CollectPrefixes(Private::GetScratchUse(*ColumnSorter), SortContext->PrefixArray, Rows, SortContext->Scratch.GetView(),
				Storage, ColumnSorter, GetCalibratedBatchSize(Sorting::EBatchKind::Collect));
			SortContext->Tasks.AddWorkBarrier();

			SortContext->PrefixShadowArray.AddUninitialized(Rows.Num());
			SetupOutputRows(Rows.Num());
			SortContext->Tasks.BucketizeRange(Private::GetScratchUse(*ColumnSorter), SortContext->OutputRowArray, SortContext->PrefixArray,
				SortContext->PrefixShadowArray, SortContext->Scratch.GetView(), ColumnSorter, Storage,
				GetCalibratedBatchSize(Sorting::EBatchKind::Refresh), Calibration.PrefixComparativeSortCutoff);
			SortContext->Tasks.AddWorkBarrier();

			FRowHandleArray::EFlags Flags = MutableRows.IsUnique() ? FRowHandleArray::EFlags::IsUnique : FRowHandleArray::EFlags::None;
			SortContext->Tasks.CopyRowHandleArray(MutableRows.GetMutableRows(Flags), SortContext->OutputRowArray);
		}
		else
		{
			// If there are less than the sort batch size of entries then there's no need for a prefix pass as it'll add extra work to sort since each
			// bucket is going to be smaller than the batch size and instantly go to comparative sort.
			FRowHandleArray::EFlags Flags = MutableRows.IsUnique() ? FRowHandleArray::EFlags::IsUnique : FRowHandleArray::EFlags::None;
			if (ColumnSorter->GetScratchType() != nullptr)
			{
				// A single batch covers everything at this size, so the rows only need writing back once the sort is done.
				SetupSortRows(Rows);
				SortContext->Tasks.ComparativeSortRanges(SortContext->SortRowArray, SortContext->Scratch.GetView(), Storage,
					ColumnSorter, Calibration.ComparativeSortCutoff);
				SortContext->Tasks.AddWorkBarrier();

				SortContext->Tasks.CopySortRowsToRowHandleArray(MutableRows.GetMutableRows(Flags), SortContext->SortRowArray);
			}
			else
			{
				SortContext->Tasks.ComparativeSortRanges(MutableRows.GetMutableRows(Flags), SortContext->Scratch.GetView(), Storage,
					ColumnSorter, Calibration.ComparativeSortCutoff);
			}
		}
	}

	FRowHandleArrayView FRowSortNode::GetRows() const
	{
		return Parent->GetRows();
	}

	FRowHandleArray& FRowSortNode::GetMutableRows()
	{
		return Parent->GetMutableRows();
	}
} // namespace UE::Editor::DataStorage::QueryStack
