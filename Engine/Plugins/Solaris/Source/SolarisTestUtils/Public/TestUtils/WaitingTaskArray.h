// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Async/TransactionallySafeMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "UObject/GCObject.h"
#include "VerseStm.h"
#include "VerseVM/VVMCoroutine.h"
#include "VerseVM/VVMExecutionContext.h"

#if !WITH_ENGINE
#include "VersePredictsTypes.h"
#endif

struct FWaitingTask
{
	TVerseCall<void> Awaiter; // The task that is waiting
	int64 TicksRemaining = 0; // How many ticks this coroutine still needs to wait

	void AddReferencedObjects(FReferenceCollector& Collector)
	{
		Awaiter.AddReferencedObjects(Collector);
	}
};

struct FWaitingTaskArray : public FGCObject
{
	int32 Push(verse::FExecutionContext ExecContext, TVerseCall<void> Awaiter, int64 TicksRemaining)
	{
		int32 TaskIndex = INDEX_NONE;
		{
			UE::TScopeLock Lock(Mutex);

			// Repurpose a previously deallocated task if possible.
			for (int32 Index = 0; Index < Tasks.Num(); ++Index)
			{
				if (Tasks[Index].Awaiter == nullptr)
				{
					Awaiter.Defer(ExecContext, [this, Index] { Deallocate(Index); });
					Tasks[Index] = FWaitingTask(MoveTemp(Awaiter), TicksRemaining);
					TaskIndex = Index;
					break;
				}
			}

			if (TaskIndex == INDEX_NONE)
			{
				// Create a new task.
				TaskIndex = Tasks.Num();
				Awaiter.Defer(ExecContext, [this, TaskIndex] { Deallocate(TaskIndex); });
				Tasks.Emplace(MoveTemp(Awaiter), TicksRemaining);
			}
		}

		if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
		{
			Verse::Stm::OnRollback([this, TaskIndex] { Deallocate(TaskIndex); });
		}

		return TaskIndex;
	}

	void Deallocate(int32 Index)
	{
		UE::TScopeLock Lock(Mutex);
		Tasks[Index].Awaiter = nullptr;
	}

	void Empty()
	{
		// While tasks should be canceled between tests, this provides further isolation:
		// the number of slots in the array can influence the order tasks are resumed.
		UE::TScopeLock Lock(Mutex);
		Tasks.Empty();
	}

	FVerseResult WaitTicks(TVerseCall<void> Call, int64 NumberOfTicks)
	{
		verse::FExecutionContext ExecContext = verse::FExecutionContext::GetActiveContext();

		// Complete immediately if there is nothing to do
		if (NumberOfTicks <= 0)
		{
			return Call.Return(ExecContext);
		}

		Push(ExecContext, MoveTemp(Call), NumberOfTicks);
		return FVerseResult::Suspend();
	}

	void TickOnce()
	{
#if !WITH_ENGINE
		FScopedPredictsDebugFrame PredictsFrame;
#endif
		verse::FExecutionContext ExecContext = verse::FExecutionContext::GetActiveContext();

        // Traverse waiting tasks. The loop is written defensively, as the array might grow or entries 
		// might be deallocated whenever an awaiter is invoked. Array entries are never reordered once
		// pushed, so walking forwards should behave consistently.
		UE::TScopeLock Lock(Mutex);
		int NumTasksToTick = Tasks.Num();
        for (int32 Index = 0; Index < NumTasksToTick; ++Index)
        {
			FWaitingTask& WaitingTask = Tasks[Index];
			if (WaitingTask.Awaiter && --WaitingTask.TicksRemaining <= 0)
			{
				TVerseCall<void> Awaiter = WaitingTask.Awaiter;

				// Temporarily release the mutex before resuming the task, since the awaiter is allowed
				// change the task array.
				Mutex.Unlock();
				Awaiter.Return(ExecContext);
				Mutex.Lock();
			}
        }
	}

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override
	{
		UE::TUniqueLock Lock(Mutex);
		for (FWaitingTask& Task : Tasks)
		{
			Task.AddReferencedObjects(Collector);
		}
	}

	virtual FString GetReferencerName() const override
	{
		return TEXT("WaitingTaskArray");
	}

private:
	UE::FTransactionallySafeMutex Mutex;
	TArray<FWaitingTask> Tasks;
};
