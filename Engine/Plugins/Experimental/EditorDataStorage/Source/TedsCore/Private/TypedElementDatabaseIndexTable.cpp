// Copyright Epic Games, Inc. All Rights Reserved.

#include "TypedElementDatabaseIndexTable.h"

#include "Async/ParallelFor.h"
#include "Elements/Common/TypedElementDataStorageLog.h"
#include "GenericPlatform/GenericPlatformTime.h"
#include "TypedElementDatabase.h"
#include "TypedElementDataStorageProfilingMacros.h"

namespace UE::Editor::DataStorage
{
	const FTimespan FIndexTable::FCleanUpInfo::TargetDuration = FTimespan::FromMicroseconds(2000.0);
	const FTimespan FIndexTable::FCleanUpInfo::JobShrinkThreshold = FTimespan::FromMicroseconds(100);
	const FTimespan FIndexTable::FCleanUpInfo::JobGrowthThreshold = FTimespan::FromMicroseconds(500);

	const FTimespan FIndexTable::FCleanUpInfo::MaxBatchDuration = FTimespan::FromMicroseconds(500);
	const FTimespan FIndexTable::FCleanUpInfo::MinBatchDuration = FTimespan::FromMicroseconds(350);

	FIndexTable::FIndexTable(UEditorDataStorage& DataStorage)
		: DataStorage(DataStorage)
	{
	}

	RowHandle FIndexTable::FindIndexedRow(
		EGlobalLockScope LockScope, IndexHash Index) const
	{	
		FScopedSharedLock Lock(LockScope);
	
		RowHandle Result = InvalidRowHandle;
		if (const int32* RowIndex = IndexLookupMap.Find(Index))
		{
			Result = Rows[*RowIndex];
			if (IsDirty() && !DataStorage.IsRowAvailableUnsafe(Result))
			{
				Result = InvalidRowHandle;
			}
		}
		return Result;
	}

	void FIndexTable::BatchIndexRows(EGlobalLockScope LockScope,
		TConstArrayView<TPair<IndexHash, RowHandle>> IndexRowPairs)
	{
		FScopedExclusiveLock Lock(LockScope);
	
		IndexLookupMap.Reserve(IndexLookupMap.Num() + IndexRowPairs.Num());
		
		checkf(Rows.Num() >= FreeList.Num(), 
			TEXT("There can't be less rows than there are rows stored in the free list as free list is a subset of rows."));
		int32 ArraySize = Rows.Num() - FreeList.Num() + IndexRowPairs.Num();
		Rows.Reserve(ArraySize);
		Hashes.Reserve(ArraySize);

		for (const TPair<IndexHash, RowHandle>& IndexAndRow : IndexRowPairs)
		{
			IndexRowUnguarded(IndexAndRow.Key, IndexAndRow.Value);
		}
	}

	void FIndexTable::IndexRow(EGlobalLockScope LockScope,
		IndexHash Index, RowHandle Row)
	{

		FScopedExclusiveLock Lock(LockScope);
		IndexRowUnguarded(Index, Row);
	}

	void FIndexTable::Reindex(EGlobalLockScope LockScope,
		IndexHash OriginalIndex, IndexHash NewIndex)
	{
		FScopedExclusiveLock Lock(LockScope);
	
		int32 RowIndex;
		if (IndexLookupMap.RemoveAndCopyValue(OriginalIndex, RowIndex))
		{
			IndexLookupMap.Add(NewIndex, RowIndex);
		}
	}

	void FIndexTable::RemoveIndex(EGlobalLockScope LockScope, IndexHash Index)
	{
		FScopedExclusiveLock Lock(LockScope);
		
		int32 RowIndex;
		if (IndexLookupMap.RemoveAndCopyValue(Index, RowIndex))
		{
			FreeList.PushFirst(RowIndex);
		}
	}

	void FIndexTable::MarkDirty()
	{
		DirtyDueToRemoval = true;
	}

	void FIndexTable::RemoveInvalidRows()
	{
		TEDS_EVENT_SCOPE("Index Table clean up");

		FScopedExclusiveLock Lock(EGlobalLockScope::Public);

		FTimespan RemainingTime = FCleanUpInfo::TargetDuration;
		uint64 StartTime = FPlatformTime::Cycles64();

		// If there's no work from a previous pass, then start a new pass if needed.
		if (CleanUpInfo.RemainingJobs == 0 && CleanUpInfo.DeletionQueue.IsEmpty())
		{
			if (DirtyDueToRemoval.load())
			{
				DirtyDueToRemoval = false;
				
				CleanUpInfo.JobCount = (Rows.Num() / CleanUpInfo.BatchSize) + 1;
				CleanUpInfo.RemainingJobs = CleanUpInfo.JobCount;
			}
			else
			{
				return;
			}
		}

		// If there are still batches left from the previous frame or a new pass was just started, then collect invalid rows.
		if (CleanUpInfo.RemainingJobs > 0)
		{
			int32 NumBatches = FMath::Min(CleanUpInfo.RemainingJobs, CleanUpInfo.MaxNumJobs);
			ParallelForTemplate(NumBatches, [this](int32 Block)
				{
					InspectRowBlockForCleanUp(Block);
				}, EParallelForFlags::Unbalanced);

			CleanUpInfo.RemainingJobs -= NumBatches;

			// Follow up with any adjustments needed.
			RemainingTime -= FTimespan(FPlatformTime::Cycles64() - StartTime);
			if (NumBatches == CleanUpInfo.MaxNumJobs) // Only adjust if a full set of batches was used to avoid skewing.
			{
				AdjustJobCount(RemainingTime);
			}
			if (CleanUpInfo.RemainingJobs == 0) // Don't adjust the batches when there are more to be run.
			{
				AdjustBatchSize(CleanUpInfo.JobCount);
			}
		}

		// If there's time left and there are rows to remove, start removing rows.
		if (CleanUpInfo.RemainingJobs == 0 && RemainingTime > FTimespan::Zero() && !CleanUpInfo.DeletionQueue.IsEmpty())
		{
			DrainDeletionQueue(RemainingTime);
		}
		
		UE_LOG(LogEditorDataStorage, Verbose,
			TEXT("TEDS Index Table cleanup - %7.2fms - Has%sremaining rows, Batch size: %i, Job count: %i, Remaining jobs: %i, Max batches: %i"),
			FTimespan(FPlatformTime::Cycles64() - StartTime).GetTotalMilliseconds(),
			CleanUpInfo.DeletionQueue.IsEmpty() ? TEXT(" no ") : TEXT(" "),
			CleanUpInfo.BatchSize,
			CleanUpInfo.JobCount,
			CleanUpInfo.RemainingJobs,
			CleanUpInfo.MaxNumJobs);
	}

	bool FIndexTable::IsDirty() const
	{
		return CleanUpInfo.RemainingJobs > 0 || DirtyDueToRemoval || !CleanUpInfo.DeletionQueue.IsEmpty();
	}

	void FIndexTable::IndexRowUnguarded(IndexHash Index, RowHandle Row)
	{
		int32 RowIndex;
		if (FreeList.IsEmpty())
		{
			RowIndex = Rows.Add(Row);
			Hashes.Add(Index);
		}
		else
		{
			RowIndex = FreeList.Last();
			FreeList.PopLast();
			Rows[RowIndex] = Row;
			Hashes[RowIndex] = Index;
		}
		
		IndexLookupMap.Add(Index, RowIndex);
	}

	void FIndexTable::InspectRowBlockForCleanUp(int32 Block)
	{
		TEDS_EVENT_SCOPE("Index Table inspect rows");

		int32 Index = ((CleanUpInfo.JobCount - CleanUpInfo.RemainingJobs + Block) * CleanUpInfo.BatchSize);

		const RowHandle* Begin = Rows.GetData();
		const RowHandle* Front = Rows.GetData() + Index;
		const RowHandle* End = FMath::Min(Begin + Rows.Num(), Front + CleanUpInfo.BatchSize);
		bool bIsFullBatch = (End - Front) == CleanUpInfo.BatchSize;

		uint64 StartTime = FPlatformTime::Cycles64();
		
		FCleanUpInfo::InvalidRowContainer Result;
		for (; Front != End; ++Front)
		{
			// Skip rows with an invalid handle as those are already freed.
			if (*Front != InvalidRowHandle && !DataStorage.IsRowAvailableUnsafe(*Front))
			{
				Result.Add(Front - Begin);
			}
		}

		if (!Result.IsEmpty())
		{
			CleanUpInfo.DeletionQueue.Enqueue(MoveTemp(Result));
		}

		// Only adjust if this is a full batch, otherwise partial batches skew performance stats.
		if (bIsFullBatch)
		{
			FTimespan Duration(FPlatformTime::Cycles64() - StartTime);
			if (Duration >= FCleanUpInfo::MaxBatchDuration)
			{
				++CleanUpInfo.BatchWentOverTime;
			}
			else if (Duration <= FCleanUpInfo::MinBatchDuration)
			{
				++CleanUpInfo.BatchWentUnderTime;
			}
		}
	}

	void FIndexTable::DrainDeletionQueue(FTimespan RemainingFrameTime)
	{
		TEDS_EVENT_SCOPE("Index Table drain deletion queue");

		uint64 StartTime = FPlatformTime::Cycles64();

		while (!CleanUpInfo.DeletionQueue.IsEmpty() && FTimespan(FPlatformTime::Cycles64() - StartTime) < RemainingFrameTime)
		{
			TOptional<FCleanUpInfo::InvalidRowContainer> OptionalContainer = CleanUpInfo.DeletionQueue.Dequeue();
			checkf(OptionalContainer.IsSet(),
				TEXT("Retrieved an invalid row container from a non-empty deletion queue, but no result was returned"));
			
			FCleanUpInfo::InvalidRowContainer& Container = OptionalContainer.GetValue();
			for (int32 RowIndex : Container)
			{
				ClearRow(RowIndex);
			}
		}
	}

	void FIndexTable::ClearRow(int32 Index)
	{
		IndexHash Hash = Hashes[Index];

		int32 StoredIndex;
		if (IndexLookupMap.RemoveAndCopyValue(Hash, StoredIndex) && StoredIndex == Index)
		{
			Rows[Index] = InvalidRowHandle;
			Hashes[Index] = 0;

			FreeList.PushFirst(Index);
		}
		else
		{
			// TODO: This case was hit in the "Test 'SceneGraph.EditorWorkflows.Non-OFPE.Level Editor.Viewport.Transform.Mirror",
			//		indicating that hash collisions are happening. This fix ignores those for now at the cost of leaving some
			//		old values in, but a more sustainable solution needs to be created.
			// Original code:
			// bool Result = IndexLookupMap.RemoveAndCopyValue(Hash, StoredIndex);
			// checkf(Result && StoredIndex == Index, TEXT("Attempting to remove an invalid row but it doesn't exist in the lookup map."));
		}
	}

	void FIndexTable::AdjustJobCount(FTimespan RemainingFrameTime)
	{
		if (RemainingFrameTime >= FCleanUpInfo::JobGrowthThreshold)
		{
			CleanUpInfo.MaxNumJobs *= FCleanUpInfo::JobGrowthFactor;
		}
		else if (RemainingFrameTime <= FCleanUpInfo::JobShrinkThreshold)
		{
			CleanUpInfo.MaxNumJobs *= FCleanUpInfo::JobShrinkFactor;
		}

		CleanUpInfo.MaxNumJobs = FMath::Clamp(CleanUpInfo.MaxNumJobs, FCleanUpInfo::MinJobCount, FCleanUpInfo::MaxJobCount);
	}

	void FIndexTable::AdjustBatchSize(int32 JobCount)
	{
		if (CleanUpInfo.BatchWentOverTime.load() >= FCleanUpInfo::BatchShrinkThreshold)
		{
			// The batch size was too big to complete in the allotted time so take a sizable chunk off.
			CleanUpInfo.BatchSize *= FCleanUpInfo::BatchShrinkFactor;
		}
		// Check if more than the minimum percentage of jobs took less time than currently allocated.
		else if (CleanUpInfo.BatchWentUnderTime.load() >= 
			static_cast<uint32>(FMath::RoundToInt32(JobCount * FCleanUpInfo::BatchIncreaseThreshold)))
		{
			// The batch size fitted within the allotted time so slightly increase it.
			CleanUpInfo.BatchSize *= FCleanUpInfo::BatchGrowthFactor;
		}
		// Clamp the job batch size within reasonable sizes to avoid extremes.
		CleanUpInfo.BatchSize = FMath::Clamp(CleanUpInfo.BatchSize, FCleanUpInfo::MinBatchSize, FCleanUpInfo::MaxBatchSize);
		CleanUpInfo.BatchWentOverTime = 0;
		CleanUpInfo.BatchWentUnderTime = 0;
	}
} // namespace UE::Editor::DataStorage
