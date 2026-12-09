// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sorting/SortTasks.h"

#include "Algo/StableSort.h"
#include "Async/ParallelFor.h"
#include "Containers/Map.h"
#include "DataStorage/Debug/Log.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::Editor::DataStorage::QueryStack::Sorting
{
	bool bExtendedProfilingEnabled = false;
	static FAutoConsoleVariableRef CVarExtendedProfilingEnabled(
		TEXT("TEDS.Feature.Sorting.ExtendedProfilingEnabled"),
		bExtendedProfilingEnabled,
		TEXT("Add additional profiling information for Insights at a minor performance cost and profiling noise."),
		ECVF_Default);

	/**
	 * Resolves a slot into the single scratch instance a sorter is handed, or an empty entry if there's no scratch. Kept local to
	 * this file because FScratchEntry comes from the public sorter header, which SortTasks.h deliberately doesn't include.
	 */
	static FScratchEntry GetScratchEntry(FStructArrayView Scratch, int32 ScratchIndex)
	{
		return (ScratchIndex == INDEX_NONE || Scratch.IsEmpty())
			? FScratchEntry()
			: FScratchEntry(Scratch.GetScriptStruct(), static_cast<const uint8*>(Scratch.GetDataAt(ScratchIndex)));
	}

	/**
	 * Compares two elements through whichever pair of sorter functions the task was created for, so the choice between them is
	 * made once rather than at every comparison site. A bare handle is the row itself, anything else carries it in a Row member.
	 */
	template<EScratchUse ScratchUse, typename ElementType>
	static int32 CompareElements(const FColumnSorterInterface& Sorter, const ICoreProvider& Storage, FStructArrayView Scratch,
		const ElementType& Left, const ElementType& Right)
	{
		if constexpr (ScratchUse == EScratchUse::Cached)
		{
			return Sorter.CachedCompare(Storage,
				Left.Row, GetScratchEntry(Scratch, Left.ScratchIndex),
				Right.Row, GetScratchEntry(Scratch, Right.ScratchIndex));
		}
		else if constexpr (std::is_same_v<ElementType, RowHandle>)
		{
			return Sorter.Compare(Storage, Left, Right);
		}
		else
		{
			return Sorter.Compare(Storage, Left.Row, Right.Row);
		}
	}

	/** Entries live for the process, so a sorter that returns after an absence resumes from what it measured before. */
	static TMap<FName, TSharedRef<FSorterMetrics>> SorterMetricsByIdentifier;

	static const TCHAR* GetBatchKindName(EBatchKind Kind)
	{
		switch (Kind)
		{
		case EBatchKind::Cache: return TEXT("Cache");
		case EBatchKind::Collect: return TEXT("Collect");
		case EBatchKind::Refresh: return TEXT("Refresh");
		case EBatchKind::SortRows: return TEXT("SortRows");
		case EBatchKind::Bucketize: return TEXT("Bucketize");
		case EBatchKind::ComparativeSort: return TEXT("ComparativeSort");
		case EBatchKind::PrefixComparativeSort: return TEXT("PrefixComparativeSort");
		case EBatchKind::Merge: return TEXT("Merge");
		case EBatchKind::Copy: return TEXT("Copy");
		case EBatchKind::RadixSort: return TEXT("RadixSort");
		default: return TEXT("Unknown");
		}
	}

	FSorterMetrics::FSorterMetrics(FName InIdentifier)
		: Identifier(InIdentifier)
	{
		PeakNanosecondsPerOperation.SetNumZeroed(static_cast<uint8>(EBatchKind::Count));
		// Sized for every kind rather than only the ones a node sizes, since the comparative cutoffs are traced through here too.
		BatchSizeCounterIds.SetNumZeroed(static_cast<uint8>(EBatchKind::Count));
		OperationCostCounterIds.SetNumZeroed(static_cast<uint8>(EBatchKind::Count));
	}

	TSharedRef<FSorterMetrics> FSorterMetrics::FindOrAdd(FName Identifier)
	{
		TSharedRef<FSorterMetrics>* Metrics = SorterMetricsByIdentifier.Find(Identifier);
		const bool bCreated = Metrics == nullptr;
		if (bCreated)
		{
			Metrics = &SorterMetricsByIdentifier.Add(Identifier, MakeShared<FSorterMetrics>(Identifier));
		}

		// The record's address identifies it across a session, which is what tells a sorter resuming from what it measured before
		// apart from one that's been given a fresh record and is calibrating from nothing.
		UE_LOGF(LogEditorDataStorage, VeryVerbose, "TEDS Sorting: FindOrAdd Id=%ls Created=%i Record=0x%p Records=%i",
			*Identifier.ToString(), bCreated ? 1 : 0, static_cast<const void*>(&Metrics->Get()), SorterMetricsByIdentifier.Num());

		return *Metrics;
	}

	double FSorterMetrics::GetOperationCount(EBatchKind Kind, int32 RowCount)
	{
		double Result = static_cast<double>(RowCount);
		if (IsSortingKind(Kind))
		{
			// A single row is sorted without comparing anything, so anything at or below one row counts as one operation to keep a
			// cost per operation finite.
			Result = RowCount > 1 ? Result * FMath::Log2(Result) : 1.0;
		}
		return Result;
	}

	bool FSorterMetrics::IsSortingKind(EBatchKind Kind)
	{
		return Kind == EBatchKind::ComparativeSort || Kind == EBatchKind::PrefixComparativeSort || Kind == EBatchKind::Merge;
	}

	void FSorterMetrics::Reset()
	{
		for (double& Cost : PeakNanosecondsPerOperation)
		{
			Cost = 0.0;
		}
	}

	int32 FSorterMetrics::GetBatchSize(EBatchKind Kind, FTimespan Budget) const
	{
		int32 Result = 0;
		const double Cost = PeakNanosecondsPerOperation[static_cast<uint8>(Kind)];
		if (Cost > 0.0)
		{
			const double TargetNanoseconds = Budget.GetTotalMilliseconds() * 1000000.0 / TaskLengthsPerBudget;
			const double AffordableOperations = TargetNanoseconds / Cost;

			// A kind that visits each row once spends one operation on it, so the rows that fit are the operations that fit. A
			// sorting kind spends k * log2(k) comparisons on k rows, which has to be solved for instead.
			Result = IsSortingKind(Kind)
				? SolveSortingRowCount(AffordableOperations)
				: static_cast<int32>(FMath::Clamp(AffordableOperations,
					static_cast<double>(MinBatchSize), static_cast<double>(MaxBatchSize)));
		}
		return Result;
	}

	void FSorterMetrics::SetOperationCost(EBatchKind Kind, double PeakNanoseconds)
	{
		PeakNanosecondsPerOperation[static_cast<uint8>(Kind)] = PeakNanoseconds;
		TraceOperationCost(Kind);
	}

	double FSorterMetrics::GetOperationCost(EBatchKind Kind) const
	{
		return PeakNanosecondsPerOperation[static_cast<uint8>(Kind)];
	}

	TConstArrayView<double> FSorterMetrics::GetOperationCosts() const
	{
		return PeakNanosecondsPerOperation;
	}

	void FSorterMetrics::TraceBatchSize(EBatchKind Kind, int32 BatchSize)
	{
#if COUNTERSTRACE_ENABLED
		if (bExtendedProfilingEnabled)
		{
			uint16& CounterId = BatchSizeCounterIds[static_cast<uint8>(Kind)];
			if (CounterId == 0)
			{
				CounterId = FCountersTrace::OutputInitCounter(
					*FString::Printf(TEXT("TedsSorting::BatchSize %s (%s)"), GetBatchKindName(Kind), *Identifier.ToString()),
					TraceCounterType_Int, TraceCounterDisplayHint_None);
			}

			if (CounterId != 0)
			{
				FCountersTrace::OutputSetValue(CounterId, static_cast<int64>(BatchSize));
			}
		}
#endif
	}

	void FSorterMetrics::TraceSortDuration(double Milliseconds)
	{
#if COUNTERSTRACE_ENABLED
		if (bExtendedProfilingEnabled)
		{
			if (SortDurationCounterId == 0)
			{
				SortDurationCounterId = FCountersTrace::OutputInitCounter(
					*FString::Printf(TEXT("TedsSorting::SortDurationMs (%s)"), *Identifier.ToString()),
					TraceCounterType_Float, TraceCounterDisplayHint_None);
			}

			if (SortDurationCounterId != 0)
			{
				FCountersTrace::OutputSetValue(SortDurationCounterId, Milliseconds);
			}
		}
#endif
	}

	int32 FSorterMetrics::SolveSortingRowCount(double AffordableOperations)
	{
		// The comparison count only rises with the row count, so a midpoint that fits rules out everything below it and one that
		// doesn't rules out itself and everything above. Rounding the midpoint up is what keeps a two wide window shrinking. The
		// search range is the clamp the answer needs anyway.
		int32 Low = MinComparativeRowCount;
		int32 High = MaxBatchSize;
		while (Low < High)
		{
			const int32 Middle = Low + ((High - Low + 1) / 2);
			const double Operations = static_cast<double>(Middle) * FMath::Log2(static_cast<double>(Middle));
			if (Operations <= AffordableOperations)
			{
				Low = Middle;
			}
			else
			{
				High = Middle - 1;
			}
		}
		return Low;
	}

	void FSorterMetrics::TraceOperationCost(EBatchKind Kind)
	{
#if COUNTERSTRACE_ENABLED
		if (bExtendedProfilingEnabled)
		{
			const uint8 KindIndex = static_cast<uint8>(Kind);
			uint16& CounterId = OperationCostCounterIds[KindIndex];
			if (CounterId == 0)
			{
				CounterId = FCountersTrace::OutputInitCounter(
					*FString::Printf(TEXT("TedsSorting::PeakNsPerOperation %s (%s)"), GetBatchKindName(Kind),
						*Identifier.ToString()),
					TraceCounterType_Float, TraceCounterDisplayHint_None);
			}

			if (CounterId != 0)
			{
				FCountersTrace::OutputSetValue(CounterId, PeakNanosecondsPerOperation[KindIndex]);
			}
		}
#endif
	}

	void FSortTasks::AddWorkBarrier()
	{
		AddWorkBarrier(MainTaskList);
	}

	void FSortTasks::CacheRows(TConstArrayView<RowHandle> Rows, FStructArrayView Scratch, const ICoreProvider& Storage,
		TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize)
	{
		CacheRows(MainTaskList, Rows, Scratch, Storage, Sorter, BatchSize);
	}

	void FSortTasks::CollectPrefixes(EScratchUse ScratchUse, TArrayView<FPrefix> Output, TConstArrayView<RowHandle> Input,
		FStructArrayView Scratch, const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize)
	{
		if (ScratchUse == EScratchUse::Cached)
		{
			CollectPrefixes<EScratchUse::Cached>(MainTaskList, Output, Input, Scratch, Storage, Sorter, BatchSize);
		}
		else
		{
			CollectPrefixes<EScratchUse::None>(MainTaskList, Output, Input, Scratch, Storage, Sorter, BatchSize);
		}
	}

	void FSortTasks::RefreshPrefixes(EScratchUse ScratchUse, TArrayView<FPrefix> Prefixes, FStructArrayView Scratch,
		const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, uint32 ByteIndex, int32 BatchSize)
	{
		if (ScratchUse == EScratchUse::Cached)
		{
			RefreshPrefixes<EScratchUse::Cached>(MainTaskList, Prefixes, Scratch, Storage, Sorter, ByteIndex, BatchSize);
		}
		else
		{
			RefreshPrefixes<EScratchUse::None>(MainTaskList, Prefixes, Scratch, Storage, Sorter, ByteIndex, BatchSize);
		}
	}

	void FSortTasks::RadixSortPrefixes(TArrayView<FPrefix> Output)
	{
		RadixSortPrefixes(MainTaskList, Output);
	}

	void FSortTasks::CopyPrefixesToRowHandleArray(TArrayView<RowHandle> Output, TConstArrayView<FPrefix> Input)
	{
		CopyPrefixesToRowHandleArray(MainTaskList, Output, Input);
	}

	void FSortTasks::BuildSortRows(TArrayView<FSortRow> Output, TConstArrayView<RowHandle> Input, int32 BatchSize)
	{
		BuildSortRows(MainTaskList, Output, Input, BatchSize);
	}

	void FSortTasks::CopySortRowsToRowHandleArray(TArrayView<RowHandle> Output, TConstArrayView<FSortRow> Input)
	{
		CopySortRowsToRowHandleArray(MainTaskList, Output, Input);
	}

	void FSortTasks::CopyRowHandleArray(TArrayView<RowHandle> Output, TConstArrayView<RowHandle> Input)
	{
		CopyRowHandleArray(MainTaskList, Output, Input);
	}

	void FSortTasks::ComparativeSortRanges(TArrayView<RowHandle> Rows, FStructArrayView Scratch,
		const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize)
	{
		ComparativeSortRanges<EScratchUse::None>(MainTaskList, Rows, Scratch, Storage, Sorter, BatchSize);
	}

	void FSortTasks::ComparativeSortRanges(TArrayView<FSortRow> Rows, FStructArrayView Scratch,
		const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize)
	{
		ComparativeSortRanges<EScratchUse::Cached>(MainTaskList, Rows, Scratch, Storage, Sorter, BatchSize);
	}

	void FSortTasks::MergeSortedAdjacentRanges(TArrayView<RowHandle> Array, TArrayView<RowHandle> MergeBuffer,
		FStructArrayView Scratch, const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter,
		int32 SplitPosition)
	{
		MergeSortedAdjacentRanges<EScratchUse::None>(MainTaskList, Array, MergeBuffer, Scratch, Storage, Sorter, SplitPosition);
	}

	void FSortTasks::MergeSortedAdjacentRanges(TArrayView<FSortRow> Array, TArrayView<FSortRow> MergeBuffer,
		FStructArrayView Scratch, const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter,
		int32 SplitPosition)
	{
		MergeSortedAdjacentRanges<EScratchUse::Cached>(MainTaskList, Array, MergeBuffer, Scratch, Storage, Sorter, SplitPosition);
	}

	void FSortTasks::BucketizeRange(EScratchUse ScratchUse, TArrayView<RowHandle> Array, TArrayView<FPrefix> Prefixes,
		TArrayView<FPrefix> PrefixesShadow, FStructArrayView Scratch, TSharedPtr<const FColumnSorterInterface> Sorter,
		const ICoreProvider& Storage, int32 PrefixBatchSize, int32 SortBatchSize)
	{
		if (ScratchUse == EScratchUse::Cached)
		{
			BucketizeRange<EScratchUse::Cached>(MainTaskList, Array, Prefixes, PrefixesShadow, Scratch, Sorter, Storage,
				PrefixBatchSize, SortBatchSize, 0);
		}
		else
		{
			BucketizeRange<EScratchUse::None>(MainTaskList, Array, Prefixes, PrefixesShadow, Scratch, Sorter, Storage,
				PrefixBatchSize, SortBatchSize, 0);
		}
	}

	void FSortTasks::BuildTaskChain(TaskReferenceChain& Output)
	{
		// First collect all newly added chains.
		while (TaskChain* Next = PendingTasksQueue.Peek())
		{
			PendingTasks.Add(MoveTemp(*Next));
			PendingTasksQueue.Dequeue();
		}

		// Then for each chain, add their commands to the overall chain.
		auto AddTaskToChain = [](TaskReferenceChain& Output, TaskChain& Chain)
			{
				for (FPrefixCollectionBatch& Batch : Chain)
				{
					if (!Batch.bCompleted)
					{
						if (!IsBarrier(Batch))
						{
							Output.Add(&Batch);
						}
						else
						{
							break;
						}
					}
				}
			};
		for (TaskChain& Chain : PendingTasks)
		{
			AddTaskToChain(Output, Chain);
		}
		AddTaskToChain(Output, MainTaskList);
	}

	void FSortTasks::RemoveCompletedTasks()
	{
		auto HasCompleted = [](TaskChain& Chain, bool bCanOpenWorkBarrier)
			{
				for (FPrefixCollectionBatch& Batch : Chain)
				{
					if (!Batch.bCompleted)
					{
						if (Batch.Task.IsType<FChainBarrier>() ||
							(Batch.Task.IsType<FWorkBarrier>() && bCanOpenWorkBarrier))
						{
							Batch.bCompleted = true;
						}
						else
						{
							return false;
						}
					}
				}
				return true;
			};

		// Only the main list can hold a work barrier, which AddWorkBarrier enforces, so nothing here can be waiting on the
		// rest of the sort. Retiring these first is also what makes the check below an accurate reading of what's left.
		for (auto It = PendingTasks.CreateIterator(); It; ++It)
		{
			if (HasCompleted(*It, false))
			{
				It.RemoveCurrentSwap();
			}
		}

		// A chain is only kept while it still holds work, so anything left is work a work barrier has to wait for.
		const bool bCanOpenWorkBarrier = PendingTasks.IsEmpty() && PendingTasksQueue.IsEmpty();
		if (HasCompleted(MainTaskList, bCanOpenWorkBarrier))
		{
			MainTaskList.Reset();
		}
	}

	void FSortTasks::SetPeakCostPerOperation(TConstArrayView<double> NanosecondsPerOperation)
	{
		checkf(NanosecondsPerOperation.Num() == static_cast<int32>(EBatchKind::Count),
			TEXT("Expected a per operation cost for each of the %i task kinds, but received %i."),
			static_cast<int32>(EBatchKind::Count), NanosecondsPerOperation.Num());

		const double CyclesPerNanosecond = 1.0 / (FPlatformTime::GetSecondsPerCycle64() * 1000000000.0);
		for (int32 Index = 0; Index < NanosecondsPerOperation.Num(); ++Index)
		{
			PeakCyclesPerOperation[Index] = NanosecondsPerOperation[Index] * CyclesPerNanosecond;
		}
	}

	void FSortTasks::Update(FTimespan AllottedTime)
	{
		if (HasRemainingTasks())
		{
			bIsUpdating = true;
			const uint64 StartTime = FPlatformTime::Cycles64();
			// Kept in cycles rather than converted per task, as an FTimespan tick is 100ns and a cycle isn't.
			const uint64 AllottedCycles =
				static_cast<uint64>(AllottedTime.GetTotalSeconds() / FPlatformTime::GetSecondsPerCycle64());
			const uint64 TargetCycles = AllottedCycles / TaskLengthsPerBudget;
			do
			{
				BuildTaskChain(LocalTaskChain);
				if (LocalTaskChain.IsEmpty())
				{
					// Every chain starts on a barrier, so retiring those is the progress this round makes. Skipping the
					// dispatch also skips the fold, which would otherwise re-read the previous round's untouched contexts.
					RemoveCompletedTasks();
					continue;
				}

				// Execute the tasks in this batch. Each worker times its own tasks into a private slot, which keeps the
				// measurement out of the way of the work and leaves only a fold over the workers afterwards.
				ParallelForWithTaskContext(TaskTimingContexts, LocalTaskChain.Num(),
					[this, StartTime, AllottedCycles, TargetCycles](FTaskTiming& Timing, int32 Batch)
					{
						const uint64 TaskStartTime = FPlatformTime::Cycles64();
						const uint64 Elapsed = TaskStartTime - StartTime;

						FPrefixCollectionBatch* BatchInfo = LocalTaskChain[Batch];
						const EBatchKind Kind = BatchInfo->Kind;

						uint64 Estimate = GetEstimatedTaskCycles(Kind, BatchInfo->RowCount);
						if (Estimate == 0)
						{
							// Nothing has ever been measured for this kind, so presume a whole task rather than let an
							// unknown cost through unchecked.
							Estimate = TargetCycles;
						}

						// A worker always runs its first task of a round, however little time is left. Without that a task too
						// large for the budgets a frame happens to hand out would be refused every time and the sort would never
						// finish, and no measurement can tell that case apart from one where a later frame would have had room.
						// The overrun it buys is one task, since the workers run theirs alongside each other.
						if (Elapsed + Estimate > AllottedCycles && Timing.TasksRun > 0)
						{
							return;
						}

						checkf(BatchInfo->bCompleted == false, TEXT("Trying to execute an already completed sort task."));
						BatchInfo->bCompleted = true;

						FTaskVisitor Visitor
						{
							.Owner = *this
						};
						Visit(Visitor, BatchInfo->Task);

						Timing.TasksRun++;
						// Against the rows the task was handed rather than the ones it found work for, because a batch size is
						// denominated in rows handed out. Refresh skips rows with no bytes left, and measuring only those would
						// hand the solver a marginal cost to spend on a total, undersizing every later batch by that fraction.
						// A task below the floor is mostly the fixed cost of running at all, which would read as marginal cost.
						const int32 MinimumMeasuredRows = FSorterMetrics::IsSortingKind(Kind) ? MinComparativeRowCount : MinBatchSize;
						if (Kind != EBatchKind::Unmeasured && BatchInfo->RowCount >= MinimumMeasuredRows)
						{
							const uint8 KindIndex = static_cast<uint8>(Kind);
							const double CyclesPerOperation = static_cast<double>(FPlatformTime::Cycles64() - TaskStartTime) /
								FSorterMetrics::GetOperationCount(Kind, BatchInfo->RowCount);
							Timing.TaskCount[KindIndex]++;
							Timing.CyclesPerOperationSum[KindIndex] += CyclesPerOperation;
							Timing.CyclesPerOperationSquaredSum[KindIndex] += CyclesPerOperation * CyclesPerOperation;
						}
					}, EParallelForFlags::Unbalanced);

				int32 TasksRun = 0;
				int32 RoundTaskCount[static_cast<uint8>(EBatchKind::Count)] = {};
				double RoundSum[static_cast<uint8>(EBatchKind::Count)] = {};
				double RoundSquaredSum[static_cast<uint8>(EBatchKind::Count)] = {};
				for (const FTaskTiming& Timing : TaskTimingContexts)
				{
					for (uint8 Kind = 0; Kind < static_cast<uint8>(EBatchKind::Count); ++Kind)
					{
						RoundTaskCount[Kind] += Timing.TaskCount[Kind];
						RoundSum[Kind] += Timing.CyclesPerOperationSum[Kind];
						RoundSquaredSum[Kind] += Timing.CyclesPerOperationSquaredSum[Kind];
					}
					TasksRun += Timing.TasksRun;
				}

				for (uint8 Kind = 0; Kind < static_cast<uint8>(EBatchKind::Count); ++Kind)
				{
					if (RoundTaskCount[Kind] > 0)
					{
						// Mean plus two standard deviations, so the estimate covers what a task at the expensive end of this
						// round's spread cost rather than what an average one did. On a normal distribution that puts roughly
						// 2% of tasks above it, which is the intent: cover the spread, leave the outliers out.
						const double Mean = RoundSum[Kind] / RoundTaskCount[Kind];
						// E[x^2] - E[x]^2. Clamped because that form can land a little below zero once the two terms are close,
						// which is what a round where every task cost the same produces.
						const double Variance = FMath::Max(RoundSquaredSum[Kind] / RoundTaskCount[Kind] - Mean * Mean, 0.0);
						const double StandardDeviation = FMath::Sqrt(Variance);
						const double Estimate = Mean + (StandardDeviation * PeakStandardDeviations);

						double& Peak = PeakCyclesPerOperation[Kind];
						const double Smoothing = Estimate > Peak ? PeakRisingSmoothing : PeakFallingSmoothing;
						// The first reading is taken whole, since easing up from zero would leave the rest of this sort admitting
						// tasks against a cost it already knows to be far too low.
						Peak = Peak <= 0.0
							? Estimate
							: (Peak * (1.0 - Smoothing)) + (Estimate * Smoothing);
					}
				}

				RemoveCompletedTasks();
				LocalTaskChain.Reset();

				if (TasksRun == 0)
				{
					// Nothing fit the time that's left, so re-dispatching the same chain would only spin until the frame ends.
					break;
				}
				// A round is only worth starting if a task's share of the budget is still there for it. Any less and it runs
				// anyway, since every worker takes its first task whether it fits or not, and what overruns is the whole of that
				// task rather than the sliver of time that was left. The first round is exempt, as a sort that never starts never
				// finishes.
			} while (HasRemainingTasks() && FPlatformTime::Cycles64() - StartTime + TargetCycles <= AllottedCycles);
			bIsUpdating = false;
		}
	}

	uint64 FSortTasks::GetEstimatedTaskCycles(EBatchKind Kind, int32 RowCount) const
	{
		// Barriers never reach here. Returning zero instead of asserting leaves the caller's fallback as the one place an
		// unknown cost is dealt with.
		return Kind < EBatchKind::Count
			? static_cast<uint64>(PeakCyclesPerOperation[static_cast<uint8>(Kind)] *
				FSorterMetrics::GetOperationCount(Kind, RowCount))
			: 0;
	}

	double FSortTasks::GetPeakNanosecondsPerOperation(EBatchKind Kind) const
	{
		checkf(Kind < EBatchKind::Count, TEXT("Asked for the per operation cost of batch kind %i, which isn't timed."),
			static_cast<int32>(Kind));

		return PeakCyclesPerOperation[static_cast<uint8>(Kind)] * FPlatformTime::GetSecondsPerCycle64() * 1000000000.0;
	}

	bool FSortTasks::HasRemainingTasks() const
	{
		return !MainTaskList.IsEmpty() || !PendingTasks.IsEmpty() || !PendingTasksQueue.IsEmpty();
	}

	void FSortTasks::PrintRemainingTaskList(FString& Output)
	{
		checkf(!bIsUpdating, TEXT("It's not allowed to call CompileRemainingTaskList while updating."));

		FTaskPrinter Printer{ .Output = Output };

		// Collect pending tasks to make them accessible.
		while (TaskChain* Next = PendingTasksQueue.Peek())
		{
			PendingTasks.Add(MoveTemp(*Next));
			PendingTasksQueue.Dequeue();
		}

		auto ReportChain = [](FTaskPrinter& Printer, const TaskChain& Chain)
			{
				for (const FPrefixCollectionBatch& Batch : Chain)
				{
					Printer.Output.Append(TEXT("    "));
					Visit(Printer, Batch.Task);
					Printer.Output.Append(Batch.bCompleted ? TEXT(" (Completed)\n") : TEXT("\n"));
				}
			};

		Output.Append(TEXT("  Main task list\n"));
		ReportChain(Printer, MainTaskList);
		
		int32 BatchCount = 0;
		for (TaskChain& Chain : PendingTasks)
		{
			Output.Appendf(TEXT("  Batch %i\n"), BatchCount++);
			ReportChain(Printer, Chain);
		}
	}

	void FSortTasks::FTaskVisitor::operator()(const FChainBarrier& Task)
	{
		checkf(false, TEXT("Chain barriers should never be processed."));
	}

	void FSortTasks::FTaskVisitor::operator()(const FWorkBarrier& Task)
	{
		checkf(false, TEXT("Work barriers should never be processed."));
	}

	void FSortTasks::FTaskVisitor::operator()(const FCacheRowsTask& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Cache rows"));

		Task.Sorter->CacheRows(Task.Storage, Task.Rows, Task.Scratch);
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::FTaskVisitor::operator()(const TCollectPrefixesTask<ScratchUse>& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Collect prefixes"));

		const RowHandle* Source = Task.Input.GetData();
		FPrefix* Target = Task.Output.GetData();
		int32 Count = Task.Input.Num();
		int32 ScratchIndex = Task.BaseScratchIndex;

		for (int32 Index = 0; Index < Count; ++Index)
		{
			FPrefixInfo Result;
			if constexpr (ScratchUse == EScratchUse::Cached)
			{
				Result = Task.Sorter->CachedCalculatePrefix(Task.Storage, *Source, GetScratchEntry(Task.Scratch, ScratchIndex), 0);
				Target->ScratchIndex = ScratchIndex;
			}
			else
			{
				Result = Task.Sorter->CalculatePrefix(Task.Storage, *Source, 0);
				Target->ScratchIndex = INDEX_NONE;
			}
			Target->Prefix = Result.Prefix;
			Target->Row = *Source;
			Target->bHasRemainingBytes = Result.bHasRemainingBytes;

			ScratchIndex++;
			Source++;
			Target++;
		}
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::FTaskVisitor::operator()(const TRefreshPrefixesTask<ScratchUse>& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Refresh prefixes"));

		for (FPrefix& Prefix : Task.Prefixes)
		{
			if (Prefix.bHasRemainingBytes)
			{
				FPrefixInfo Result;
				if constexpr (ScratchUse == EScratchUse::Cached)
				{
					Result = Task.Sorter->CachedCalculatePrefix(Task.Storage, Prefix.Row,
						GetScratchEntry(Task.Scratch, Prefix.ScratchIndex), Task.ByteIndex);
				}
				else
				{
					Result = Task.Sorter->CalculatePrefix(Task.Storage, Prefix.Row, Task.ByteIndex);
				}
				Prefix.Prefix = Result.Prefix;
				Prefix.bHasRemainingBytes = Result.bHasRemainingBytes;
			}
			else
			{
				Prefix.Prefix = 0;
			}
		}
	}

	void FSortTasks::FTaskVisitor::operator()(const FRadixSortPrefixesTask& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Radix sort prefixes"));

		RadixSort64(Task.Output.GetData(), Task.Output.Num(),
			[](const FPrefix& Prefix)
			{
				return Prefix.Prefix;
			});
	}

	void FSortTasks::FTaskVisitor::operator()(const FBuildSortRowsTask& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Build sort rows"));

		const RowHandle* Source = Task.Input.GetData();
		FSortRow* Target = Task.Output.GetData();
		int32 Count = Task.Input.Num();
		int32 ScratchIndex = Task.BaseScratchIndex;

		for (int32 Index = 0; Index < Count; ++Index)
		{
			Target->Row = *Source;
			Target->ScratchIndex = ScratchIndex;

			ScratchIndex++;
			Source++;
			Target++;
		}
	}

	void FSortTasks::FTaskVisitor::operator()(const FCopyPrefixesToRowHandleArrayTask& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Copy out prefixes to array"));

		const FPrefix* InputIt = Task.Input.GetData();
		const FPrefix* InputEnd = InputIt + Task.Input.Num();
		RowHandle* OutputIt = Task.Output.GetData();

		while (InputIt < InputEnd)
		{
			*OutputIt = InputIt->Row;
			OutputIt++;
			InputIt++;
		}
	}

	void FSortTasks::FTaskVisitor::operator()(const FCopySortRowsToRowHandleArrayTask& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Copy out sort rows to array"));

		const FSortRow* InputIt = Task.Input.GetData();
		const FSortRow* InputEnd = InputIt + Task.Input.Num();
		RowHandle* OutputIt = Task.Output.GetData();

		while (InputIt < InputEnd)
		{
			*OutputIt = InputIt->Row;
			OutputIt++;
			InputIt++;
		}
	}

	void FSortTasks::FTaskVisitor::operator()(const FCopyRowHandleArrayTask& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Copy out rows to array"));

		FMemory::Memcpy(Task.Output.GetData(), Task.Input.GetData(), Task.Input.Num() * sizeof(RowHandle));
	}

	template<EScratchUse ScratchUse, typename ElementType>
	void FSortTasks::FTaskVisitor::operator()(const TComparativeSortRangeTask<ScratchUse, ElementType>& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Comparative sort"));

		Algo::StableSort(Task.Rows, [&Task](const ElementType& Left, const ElementType& Right)
			{
				return CompareElements<ScratchUse>(*Task.Sorter, Task.Storage, Task.Scratch, Left, Right) < 0;
			});
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::FTaskVisitor::operator()(const TComparativeSortRowHandlePrefixRangeTask<ScratchUse>& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Comparative sort with prefix"));

		Algo::StableSort(Task.Rows, [&Task](const FPrefix& Left, const FPrefix& Right)
			{
				if (Left.Prefix == Right.Prefix)
				{
					return CompareElements<ScratchUse>(*Task.Sorter, Task.Storage, Task.Scratch, Left, Right) < 0;
				}
				else
				{
					return (Left.Prefix < Right.Prefix) ? true : false;
				}
			});
	}

	template<EScratchUse ScratchUse, typename ElementType>
	void FSortTasks::FTaskVisitor::operator()(const TMergeSortedAdjacentRangesTask<ScratchUse, ElementType>& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Merge"));

		// Only merge if the first element from the right range is within the left range, otherwise the
		// array is already sorted.
		TArrayView<ElementType> Left(Task.Array.GetData(), Task.SplitPosition);

		ElementType* LeftBegin = Task.Array.GetData();
		ElementType* RightBegin = LeftBegin + Task.SplitPosition;
		ElementType* LeftLast = RightBegin - 1;
		ElementType* LeftEnd = RightBegin;
		ElementType* RightEnd = LeftBegin + Task.Array.Num();
		ElementType* RightIt = RightEnd - 1;
		ElementType* InsertBack = RightIt;

		if (CompareElements<ScratchUse>(*Task.Sorter, Task.Storage, Task.Scratch, *LeftLast, *RightBegin) > 0)
		{
			int32 RightCount = static_cast<int32>(RightEnd - RightBegin);

			// Copy the right section to a temporary location so it doesn't interfere with the sorting. Update the pointers
			// to for right as the values are now in the merge buffer.
			FMemory::Memcpy(Task.MergeBuffer.GetData(), RightBegin, RightCount * sizeof(ElementType));
			RightBegin = Task.MergeBuffer.GetData();
			RightEnd = RightBegin + RightCount;
			RightIt = RightEnd - 1;

			// For each entry in the right section, find the insertion point in the left section. Move everything from the
			// left up to that point and insert the right value.
			while (RightIt >= RightBegin)
			{
				int32 InsertPoint = Algo::LowerBound(Left, *RightIt,
					[&Task](const ElementType& Left, const ElementType& Right)
					{
						return CompareElements<ScratchUse>(*Task.Sorter, Task.Storage, Task.Scratch, Left, Right) < 0;
					});
				if (int32 ReadBlockSize = Left.Num() - InsertPoint; ReadBlockSize > 0)
				{
					InsertBack -= ReadBlockSize - 1;
					FMemory::Memmove(InsertBack, Left.GetData() + InsertPoint, ReadBlockSize * sizeof(ElementType));
					Left.LeftChopInline(ReadBlockSize);
					InsertBack--;
				}
				*InsertBack = *RightIt;
				RightIt--;
				InsertBack--;
			}
			// Any values remaining on the left side will already be sorted.
		}
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::FTaskVisitor::operator()(const TBucketizeRangesTask<ScratchUse>& Task)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT("[TEDS Sorting] Bucketize"));

		int32 Counts[256];
		FMemory::Memzero(Counts, sizeof(Counts));
		bool bHasRemainingBytes[256];
		FMemory::Memzero(bHasRemainingBytes, sizeof(bHasRemainingBytes));

		// Collect the prefix count at the request byte.
		int32 Shift = 56 - ((Task.Index & 7) << 3);
		for (const FPrefix& Prefix : Task.Prefixes)
		{
			uint8 Index = static_cast<uint8>(Prefix.Prefix >> Shift);
			Counts[Index]++;
			bHasRemainingBytes[Index] = bHasRemainingBytes[Index] || Prefix.bHasRemainingBytes;
		}

		// Convert counts into offsets.
		int32 Offsets[256];
		Offsets[0] = 0;
		for (int32 Index = 0; Index < 255; ++Index)
		{
			Offsets[Index + 1] = Offsets[Index] + Counts[Index];
		}

		// Distribute the prefixes.
		for (const FPrefix& Prefix : Task.Prefixes)
		{
			uint8 Index = static_cast<uint8>(Prefix.Prefix >> Shift);
			Task.PrefixesShadow[Offsets[Index]++] = Prefix;
		}
		
		// Create new tasks for each group that still needs work.
		uint32 NextIndex = Task.Index + 1;
		TaskChain SubTasks;
		if ((NextIndex & 7) == 0)
		{
			int32 Offset = 0;
			bool bAddedRefreshPrefixesTask = false;
			for (int32 Index = 0; Index < 256; ++Index)
			{
				int32 Count = Counts[Index];
				if (Count == 1)
				{
					// If there's only one value in the bucket, then it's already in the correct place and there's no need for further 
					// sorting.
					Task.Array[Offset] = Task.PrefixesShadow[Offset].Row;
				}
				else if (bHasRemainingBytes[Index]) // If there are no entries in this slot this is guaranteed to be false.
				{
					Owner.RefreshPrefixes<ScratchUse>(SubTasks, Task.PrefixesShadow.Slice(Offset, Count), Task.Scratch, Task.Storage,
						Task.Sorter, NextIndex, Task.PrefixBatchSize);
					bAddedRefreshPrefixesTask = true;
				}
				else
				{
					// If there are no prefixes left, there's no more sorting that can happen, which means the values all have the same value.
					for (int32 SubIndex = Offset; SubIndex < Offset + Count; ++SubIndex)
					{
						Task.Array[SubIndex] = Task.PrefixesShadow[SubIndex].Row;
					}
				}
				Offset += Count;
			}

			if (bAddedRefreshPrefixesTask)
			{
				Owner.AddChainBarrier(SubTasks);
				
				Offset = 0;
				for (int32 Index = 0; Index < 256; ++Index)
				{
					int32 Count = Counts[Index];
					if (bHasRemainingBytes[Index])
					{
						// Can't start a comparative sort here because the barrier wouldn't protect against work in a separate task list.
						// This would mean adding the compares in the same task list which would result in additional barriers in this list
						// and less parallelization. Instead let another loop of bucketization happen which guarantees the prefixes are
						// collected.
						Owner.BucketizeRange<ScratchUse>(
							SubTasks,
							Task.Array.Slice(Offset, Count),
							Task.PrefixesShadow.Slice(Offset, Count),
							Task.Prefixes.Slice(Offset, Count),
							Task.Scratch, Task.Sorter, Task.Storage, Task.PrefixBatchSize, Task.SortBatchSize, NextIndex);
					}
					Offset += Count;
				}
			}
		}
		else
		{
			int32 Offset = 0;
			for (int32 Index = 0; Index < 256; ++Index)
			{
				int32 Count = Counts[Index];
				if (Count == 1)
				{
					// If there's only one value in the bucket, then it's already in the correct place and there's no need for further 
					// sorting.
					Task.Array[Offset] = Task.PrefixesShadow[Offset].Row;
				}
				else if (Count > 1)
				{
					if (Count < Task.SortBatchSize)
					{
						// Do the final sort and copy in a separate list to avoid the barrier causing additional delays and maximizing
						// parallelization.
						TArrayView<FPrefix> SubPrefixView = Task.PrefixesShadow.Slice(Offset, Count);
						TaskChain CompareSortTask;
						CompareSortTask.Reserve(3);
						Owner.ComparativeSortRowHandlePrefixRanges<ScratchUse>(CompareSortTask, SubPrefixView, Task.Scratch,
							Task.Storage, Task.Sorter);
						Owner.AddChainBarrier(CompareSortTask);
						Owner.CopyPrefixesToRowHandleArray(CompareSortTask, Task.Array.Slice(Offset, Count), SubPrefixView);
						Owner.PendingTasksQueue.Enqueue(MoveTemp(CompareSortTask));
					}
					else
					{
						Owner.BucketizeRange<ScratchUse>(
							SubTasks,
							Task.Array.Slice(Offset, Count),
							Task.PrefixesShadow.Slice(Offset, Count),
							Task.Prefixes.Slice(Offset, Count),
							Task.Scratch, Task.Sorter, Task.Storage, Task.PrefixBatchSize, Task.SortBatchSize, NextIndex);
					}
				}
				Offset += Count;
			}
		}
		if (!SubTasks.IsEmpty())
		{
			Owner.PendingTasksQueue.Enqueue(MoveTemp(SubTasks));
		}
	}

	void FSortTasks::FTaskPrinter::operator()(const FChainBarrier& Task)
	{
		Output += TEXT("- Chain barrier -");
	}

	void FSortTasks::FTaskPrinter::operator()(const FWorkBarrier& Task)
	{
		Output += TEXT("- Work barrier -");
	}

	void FSortTasks::FTaskPrinter::operator()(const FCacheRowsTask& Task)
	{
		Output.Appendf(TEXT("Cache rows - Rows [0x%p, %i], Scratch [0x%p, %i]"),
			Task.Rows.GetData(), Task.Rows.Num(),
			Task.Scratch.GetData(), Task.Scratch.Num());
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::FTaskPrinter::operator()(const TCollectPrefixesTask<ScratchUse>& Task)
	{
		Output.Appendf(TEXT("Collect prefixes - Input [0x%p, %i], Output [0x%p, %i], Base scratch index %i"),
			Task.Input.GetData(), Task.Input.Num(), Task.Output.GetData(), Task.Output.Num(), Task.BaseScratchIndex);
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::FTaskPrinter::operator()(const TRefreshPrefixesTask<ScratchUse>& Task)
	{
		Output.Appendf(TEXT("Refresh prefixes - Prefixes [0x%p, %i], Byte Index %u"), 
			Task.Prefixes.GetData(), Task.Prefixes.Num(), Task.ByteIndex);
	}

	void FSortTasks::FTaskPrinter::operator()(const FRadixSortPrefixesTask& Task)
	{
		Output.Appendf(TEXT("Radix sort prefixes - Output [0x%p, %i]"), Task.Output.GetData(), Task.Output.Num());
	}

	void FSortTasks::FTaskPrinter::operator()(const FBuildSortRowsTask& Task)
	{
		Output.Appendf(TEXT("Build sort rows - Input [0x%p, %i], Output [0x%p, %i], Base scratch index %i"),
			Task.Input.GetData(), Task.Input.Num(), Task.Output.GetData(), Task.Output.Num(), Task.BaseScratchIndex);
	}

	void FSortTasks::FTaskPrinter::operator()(const FCopyPrefixesToRowHandleArrayTask& Task)
	{
		Output.Appendf(TEXT("Copy prefixes to row handle array - Input [0x%p, %i], Output [0x%p, %i]"), 
			Task.Input.GetData(), Task.Input.Num(), Task.Output.GetData(), Task.Output.Num());
	}

	void FSortTasks::FTaskPrinter::operator()(const FCopySortRowsToRowHandleArrayTask& Task)
	{
		Output.Appendf(TEXT("Copy sort rows to row handle array - Input [0x%p, %i], Output [0x%p, %i]"),
			Task.Input.GetData(), Task.Input.Num(), Task.Output.GetData(), Task.Output.Num());
	}

	void FSortTasks::FTaskPrinter::operator()(const FCopyRowHandleArrayTask& Task)
	{
		Output.Appendf(TEXT("Copy row handle array - Input [0x%p, %i], Output [0x%p, %i]"),
			Task.Input.GetData(), Task.Input.Num(), Task.Output.GetData(), Task.Output.Num());
	}

	template<EScratchUse ScratchUse, typename ElementType>
	void FSortTasks::FTaskPrinter::operator()(const TComparativeSortRangeTask<ScratchUse, ElementType>& Task)
	{
		Output.Appendf(TEXT("Comparative sort - Rows [0x%p, %i]"), Task.Rows.GetData(), Task.Rows.Num());
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::FTaskPrinter::operator()(const TComparativeSortRowHandlePrefixRangeTask<ScratchUse>& Task)
	{
		Output.Appendf(TEXT("Comparative sort (prefixed) - Rows [0x%p, %i]"), Task.Rows.GetData(), Task.Rows.Num());
	}

	template<EScratchUse ScratchUse, typename ElementType>
	void FSortTasks::FTaskPrinter::operator()(const TMergeSortedAdjacentRangesTask<ScratchUse, ElementType>& Task)
	{
		Output.Appendf(TEXT("Merge - Array [0x%p, %i], Merge buffer [0x%p, %i], Scratch [0x%p, %i], Split pos %i"),
			Task.Array.GetData(), Task.Array.Num(),
			Task.MergeBuffer.GetData(), Task.MergeBuffer.Num(),
			Task.Scratch.GetData(), Task.Scratch.Num(),
			Task.SplitPosition);
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::FTaskPrinter::operator()(const TBucketizeRangesTask<ScratchUse>& Task)
	{
		Output.Appendf(TEXT("Bucketize range - Array [0x%p, %i], Prefixes [0x%p, %i], Shadow Prefixes [0x%p, %i] Prefix batch size %i, Sort batch size %i, Index %i"),
			Task.Array.GetData(), Task.Array.Num(),
			Task.Prefixes.GetData(), Task.Prefixes.Num(),
			Task.PrefixesShadow.GetData(), Task.PrefixesShadow.Num(),
			Task.PrefixBatchSize, Task.SortBatchSize, Task.Index);
	}

	void FSortTasks::AddChainBarrier(TaskChain& Tasks)
	{
		Tasks.Emplace(FPrefixCollectionBatch
			{
				.Task = TaskVariant(TInPlaceType<FChainBarrier>(), FChainBarrier{})
			});
	}

	void FSortTasks::AddWorkBarrier(TaskChain& Tasks)
	{
		checkf(&Tasks == &MainTaskList,
			TEXT("A work barrier waits on every other chain, so two of them in separate chains would wait on each other. "
				"Only the main task list may hold one."));

		Tasks.Emplace(FPrefixCollectionBatch
			{
				.Task = TaskVariant(TInPlaceType<FWorkBarrier>(), FWorkBarrier{})
			});
	}

	bool FSortTasks::IsBarrier(const FPrefixCollectionBatch& Batch)
	{
		return Batch.Task.IsType<FChainBarrier>() || Batch.Task.IsType<FWorkBarrier>();
	}

	void FSortTasks::CacheRows(TaskChain& Tasks, TConstArrayView<RowHandle> Rows, FStructArrayView Scratch,
		const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize)
	{
		checkf(Scratch.Num() >= Rows.Num(),
			TEXT("The scratch storage holds %i instances, which isn't enough for the %i rows that need preparing."),
			Scratch.Num(), Rows.Num());

		int32 Count = Rows.Num();
		Tasks.Reserve(Tasks.Num() + (Count / BatchSize) + 1);
		for (int32 Batch = 0; Batch < Count; Batch += BatchSize)
		{
			int32 SubBatchEnd = FMath::Min(Batch + BatchSize, Count);
			int32 SubBatchCount = SubBatchEnd - Batch;

			Tasks.Emplace(FPrefixCollectionBatch
				{
					.Task = TaskVariant(TInPlaceType<FCacheRowsTask>(), FCacheRowsTask
						{
							.Rows = Rows.Slice(Batch, SubBatchCount),
							.Scratch = Scratch.Slice(Batch, SubBatchCount),
							.Sorter = Sorter,
							.Storage = Storage
						}),
					.Kind = EBatchKind::Cache,
					.RowCount = SubBatchCount
				});
		}
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::CollectPrefixes(TaskChain& Tasks, TArrayView<FPrefix> Output, TConstArrayView<RowHandle> Input,
		FStructArrayView Scratch, const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize)
	{
		checkf(Output.Num() >= Input.Num(), TEXT("A prefix array can't be generated from an input that's smaller than the prefix table."));

		int32 Count = Input.Num();
		Tasks.Reserve(Tasks.Num() + (Count / BatchSize) + 1);
		for (int32 Batch = 0; Batch < Count; Batch += BatchSize)
		{
			int32 SubBatchEnd = FMath::Min(Batch + BatchSize, Count);
			int32 SubBatchCount = SubBatchEnd - Batch;

			Tasks.Emplace(FPrefixCollectionBatch
				{
					.Task = TaskVariant(TInPlaceType<TCollectPrefixesTask<ScratchUse>>(), TCollectPrefixesTask<ScratchUse>
						{
							.Output = Output.Slice(Batch, SubBatchCount),
							.Input = Input.Slice(Batch, SubBatchCount),
							.Scratch = Scratch,
							.Sorter = Sorter,
							.Storage = Storage,
							.BaseScratchIndex = Batch
						}),
					.Kind = EBatchKind::Collect,
					.RowCount = SubBatchCount
				});
		}
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::RefreshPrefixes(TaskChain& Tasks, TArrayView<FPrefix> Prefixes, FStructArrayView Scratch,
		const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, uint32 ByteIndex, int32 BatchSize)
	{
		int32 Count = Prefixes.Num();
		Tasks.Reserve(Tasks.Num() + (Count / BatchSize) + 1);
		for (int32 Batch = 0; Batch < Count; Batch += BatchSize)
		{
			int32 SubBatchEnd = FMath::Min(Batch + BatchSize, Count);
			int32 SubBatchCount = SubBatchEnd - Batch;

			Tasks.Emplace(FPrefixCollectionBatch
				{
					.Task = TaskVariant(TInPlaceType<TRefreshPrefixesTask<ScratchUse>>(), TRefreshPrefixesTask<ScratchUse>
					{
						.Prefixes = Prefixes.Slice(Batch, SubBatchCount),
						.Scratch = Scratch,
						.Sorter = Sorter,
						.Storage = Storage,
						.ByteIndex = ByteIndex
					}),
					.Kind = EBatchKind::Refresh,
					.RowCount = SubBatchCount
				});
		}
	}

	void FSortTasks::RadixSortPrefixes(TaskChain& Tasks, TArrayView<FPrefix> Output)
	{
		Tasks.Emplace(FPrefixCollectionBatch
			{
				.Task = TaskVariant(TInPlaceType<FRadixSortPrefixesTask>(), FRadixSortPrefixesTask
					{
						.Output = Output
					}),
				.Kind = EBatchKind::RadixSort,
				.RowCount = Output.Num()
			});
	}

	void FSortTasks::CopyPrefixesToRowHandleArray(TaskChain& Tasks, TArrayView<RowHandle> Output, TConstArrayView<FPrefix> Input)
	{
		checkf(Output.Num() == Input.Num(),
			TEXT("The input sort prefix list doesn't have the same number of entries as the row handle output array."));
		Tasks.Emplace(FPrefixCollectionBatch
			{
				.Task = TaskVariant(TInPlaceType<FCopyPrefixesToRowHandleArrayTask>(), FCopyPrefixesToRowHandleArrayTask
					{
						.Output = Output,
						.Input = Input
					}),
				.Kind = EBatchKind::Copy,
				.RowCount = Input.Num()
			});
	}

	void FSortTasks::BuildSortRows(TaskChain& Tasks, TArrayView<FSortRow> Output, TConstArrayView<RowHandle> Input, int32 BatchSize)
	{
		checkf(Output.Num() == Input.Num(),
			TEXT("The sort row output array doesn't have the same number of entries as the row handle input array."));

		int32 Count = Input.Num();
		Tasks.Reserve(Tasks.Num() + (Count / BatchSize) + 1);
		for (int32 Batch = 0; Batch < Count; Batch += BatchSize)
		{
			int32 SubBatchEnd = FMath::Min(Batch + BatchSize, Count);
			int32 SubBatchCount = SubBatchEnd - Batch;

			Tasks.Emplace(FPrefixCollectionBatch
				{
					.Task = TaskVariant(TInPlaceType<FBuildSortRowsTask>(), FBuildSortRowsTask
						{
							.Output = Output.Slice(Batch, SubBatchCount),
							.Input = Input.Slice(Batch, SubBatchCount),
							.BaseScratchIndex = Batch
						}),
					.Kind = EBatchKind::SortRows,
					.RowCount = SubBatchCount
				});
		}
	}

	void FSortTasks::CopySortRowsToRowHandleArray(TaskChain& Tasks, TArrayView<RowHandle> Output, TConstArrayView<FSortRow> Input)
	{
		checkf(Output.Num() == Input.Num(),
			TEXT("The input sort row list doesn't have the same number of entries as the row handle output array."));
		Tasks.Emplace(FPrefixCollectionBatch
			{
				.Task = TaskVariant(TInPlaceType<FCopySortRowsToRowHandleArrayTask>(), FCopySortRowsToRowHandleArrayTask
					{
						.Output = Output,
						.Input = Input
					}),
				.Kind = EBatchKind::Copy,
				.RowCount = Input.Num()
			});
	}

	void FSortTasks::CopyRowHandleArray(TaskChain& Tasks, TArrayView<RowHandle> Output, TConstArrayView<RowHandle> Input)
	{
		checkf(Output.Num() == Input.Num(),
			TEXT("The input row handle list doesn't have the same number of entries as the row handle output array."));
		Tasks.Emplace(FPrefixCollectionBatch
			{
				.Task = TaskVariant(TInPlaceType<FCopyRowHandleArrayTask>(), FCopyRowHandleArrayTask
					{
						.Output = Output,
						.Input = Input
					}),
				.Kind = EBatchKind::Copy,
				.RowCount = Input.Num()
			});
	}

	template<EScratchUse ScratchUse, typename ElementType>
	void FSortTasks::ComparativeSortRanges(TaskChain& Tasks, TArrayView<ElementType> Rows, FStructArrayView Scratch,
		const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter, int32 BatchSize)
	{
		int32 Count = Rows.Num();
		Tasks.Reserve(Tasks.Num() + (Count / BatchSize) + 1);
		for (int32 Batch = 0; Batch < Count; Batch += BatchSize)
		{
			int32 SubBatchCount = FMath::Min(Batch + BatchSize, Count) - Batch;
			Tasks.Emplace(FPrefixCollectionBatch
				{
					.Task = TaskVariant(TInPlaceType<TComparativeSortRangeTask<ScratchUse, ElementType>>(),
						TComparativeSortRangeTask<ScratchUse, ElementType>
						{
							.Rows = Rows.Slice(Batch, SubBatchCount),
							.Scratch = Scratch,
							.Sorter = Sorter,
							.Storage = Storage
						}),
					.Kind = EBatchKind::ComparativeSort,
					.RowCount = SubBatchCount
				});
		}
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::ComparativeSortRowHandlePrefixRanges(TaskChain& Tasks, TArrayView<FPrefix> Rows, FStructArrayView Scratch,
		const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter)
	{
		Tasks.Emplace(FPrefixCollectionBatch
			{
				.Task = TaskVariant(TInPlaceType<TComparativeSortRowHandlePrefixRangeTask<ScratchUse>>(),
					TComparativeSortRowHandlePrefixRangeTask<ScratchUse>
					{
						.Rows = Rows,
						.Scratch = Scratch,
						.Sorter = Sorter,
						.Storage = Storage
					}),
				.Kind = EBatchKind::PrefixComparativeSort,
				.RowCount = Rows.Num()
			});
	}

	template<EScratchUse ScratchUse, typename ElementType>
	void FSortTasks::MergeSortedAdjacentRanges(TaskChain& Tasks, TArrayView<ElementType> Array, TArrayView<ElementType> MergeBuffer,
		FStructArrayView Scratch, const ICoreProvider& Storage, TSharedPtr<const FColumnSorterInterface> Sorter,
		int32 SplitPosition)
	{
		int32 Count = Array.Num();
		// Only sort if the number of entries is larger than the split position, otherwise there is no right side to merge in.
		while (Count > SplitPosition)
		{
			int32 MergeBufferBatch = 0;
			int32 BatchSize = SplitPosition * 2;
			Tasks.Reserve(Tasks.Num() + (Count / BatchSize) + 1);
			for (int32 Batch = 0; Batch < Count; Batch += BatchSize)
			{
				int32 SubBatchCount = FMath::Min(Batch + BatchSize, Count) - Batch;
				if (SubBatchCount > SplitPosition)
				{
					int32 SubBatchMergeBufferCount = SubBatchCount - SplitPosition;

					Tasks.Emplace(FPrefixCollectionBatch
						{
							.Task = TaskVariant(TInPlaceType<TMergeSortedAdjacentRangesTask<ScratchUse, ElementType>>(),
								TMergeSortedAdjacentRangesTask<ScratchUse, ElementType>
								{
									.Array = Array.Slice(Batch, SubBatchCount),
									.MergeBuffer = MergeBuffer.Slice(MergeBufferBatch, SubBatchMergeBufferCount),
									.Scratch = Scratch,
									.Sorter = Sorter,
									.Storage = Storage,
									.SplitPosition = SplitPosition
								}),
							.Kind = EBatchKind::Merge,
							.RowCount = SubBatchCount
						});
					MergeBufferBatch += SubBatchMergeBufferCount;
				}
			}

			// Each level merges pairs of the previous level's results, which is an ordering within this chain alone.
			AddChainBarrier(Tasks);

			SplitPosition *= 2;
		}
	}

	template<EScratchUse ScratchUse>
	void FSortTasks::BucketizeRange(TaskChain& Tasks, TArrayView<RowHandle> Array, TArrayView<FPrefix> Prefixes,
		TArrayView<FPrefix> PrefixesShadow, FStructArrayView Scratch, TSharedPtr<const FColumnSorterInterface> Sorter,
		const ICoreProvider& Storage, int32 PrefixBatchSize, int32 SortBatchSize, uint32 ByteIndex)
	{
		Tasks.Emplace(FPrefixCollectionBatch
			{
				.Task = TaskVariant(TInPlaceType<TBucketizeRangesTask<ScratchUse>>(), TBucketizeRangesTask<ScratchUse>
					{
						.Array = Array,
						.Prefixes = Prefixes,
						.PrefixesShadow = PrefixesShadow,
						.Scratch = Scratch,
						.Sorter = Sorter,
						.Storage = Storage,
						.PrefixBatchSize = PrefixBatchSize,
						.SortBatchSize = SortBatchSize,
						.Index = ByteIndex
					}),
				.Kind = EBatchKind::Bucketize,
				.RowCount = Prefixes.Num()
			});
	}


} // namespace UE::Editor::DataStorage::QueryStack::Sorting
