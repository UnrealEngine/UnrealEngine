// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tasks/TaskConcurrencyLimiter.h"
#include "Tasks/Task.h"
#include "Containers/LockFreeList.h"
#include "Templates/SharedPointer.h"
#include "Experimental/ConcurrentLinearAllocator.h"
#include "CoreTypes.h"

#include <AtomicQueue.h>

namespace UE::Tasks::TaskConcurrencyLimiter_Private
{
	FPimpl::~FPimpl()
	{
		if (FEvent* Event = CompletionEvent.exchange(nullptr, std::memory_order_relaxed))
		{
			FPlatformProcess::ReturnSynchEventToPool(Event);
		}
	}

	void FPimpl::AddWorkItem(FLimiterTask* Task)
	{
		NumWorkItems.fetch_add(1, std::memory_order_acquire);

		WorkQueue.Push(Task);

		uint32 ConcurrencySlot;
		if (ConcurrencySlots.Alloc(ConcurrencySlot))
		{
			ProcessQueueFromPush(ConcurrencySlot);
		}
	}

	bool FPimpl::Wait(FTimespan Timeout)
	{
		if (NumWorkItems.load(std::memory_order_relaxed) == 0)
		{
			return true;
		}

		FEvent* LocalCompletionEvent = CompletionEvent.load(std::memory_order_acquire);
		if (LocalCompletionEvent == nullptr)
		{
			FEvent* NewEvent = FPlatformProcess::GetSynchEventFromPool(true);
			if (!CompletionEvent.compare_exchange_strong(LocalCompletionEvent, NewEvent, std::memory_order_acq_rel, std::memory_order_acquire))
			{
				FPlatformProcess::ReturnSynchEventToPool(NewEvent);
			}
			else
			{
				LocalCompletionEvent = NewEvent;
			}
		}

		if (NumWorkItems.load(std::memory_order_acquire) == 0)
		{
			return true;
		}

		// We must drain all work we can find via retraction since 
		// we can't be sure if the worker threads are able to proceed.
		bool bDidSomething;
		do
		{
			bDidSomething = false;
			// Before we wait on our completion event, find tasks that are currently in the task system and attempt to run them inline
			// since it's possible task threads are waiting on work that was submitted to the limiter and may not make progress otherwise
			for (int32 SlotIndex = 0; SlotIndex < ScheduledTasks.Num(); ++SlotIndex)
			{
				// If the task is being executed then the value will likely be null. However, it's possible the task is 
				// being executed but hasn't cleared this state yet. That is _fine_ since it means our expedite 
				// below will simply fail but it means we are now responsible for destroying the task and must call Release.
				if (FLimiterTask* LimiterTask = ScheduledTasks[SlotIndex].Task.exchange(nullptr, std::memory_order_acquire))
				{
					bDidSomething = true;
					LimiterTask->Task.TryExpedite();
					LimiterTask->Release(); 
				}
			}
		} while (bDidSomething || NumWorkItems.load(std::memory_order_acquire) != 0);

		// This should fall-through immediately
		return LocalCompletionEvent->Wait(Timeout);
	}

	void FPimpl::ProcessQueue(uint32 ConcurrencySlot, bool bSkipFirstWakeUp)
	{
		bool bWakeUpWorker = !bSkipFirstWakeUp;
		do
		{
			if (FLimiterTask* LimiterTask = WorkQueue.Pop())
			{
				LowLevelTasks::FTask& Task = LimiterTask->Task;

				// Now that we know the ConcurrencySlot, set it at launch time so
				// the executor can retrieve it.
				Task.SetUserData((void*)(UPTRINT)ConcurrencySlot);

				// Before we launch the job, increment the task lifetime since the job may run and complete before we assign to ScheduledTasks
				LimiterTask->AddRef();
				LowLevelTasks::TryLaunch(Task, bWakeUpWorker ? LowLevelTasks::EQueuePreference::GlobalQueuePreference : LowLevelTasks::EQueuePreference::LocalQueuePreference, bWakeUpWorker);
				ScheduledTasks[ConcurrencySlot].Task.store(LimiterTask, std::memory_order_release); // Signal this task has now been scheduled
			}
			else
			{
				ConcurrencySlots.Release(ConcurrencySlot);
				break;
			}

			// Don't skip wake-up if we launch any additional tasks.
			bWakeUpWorker = true;

		} while (ConcurrencySlots.Alloc(ConcurrencySlot));
	}

	void FPimpl::ProcessQueueFromWorker(uint32 ConcurrencySlot)
	{
		// Once we are in a worker thread, we want to schedule on the local queue without waking up additional workers
		// to allow our own worker to pick up the next item and avoid wake-up cost / context switch.
		// We must check IsInWorkerThread() since it's possible we have retracted the work to run outside of a worker thread
		ProcessQueue(ConcurrencySlot, IsInWorkerThread());
	}

	void FPimpl::ProcessQueueFromPush(uint32 ConcurrencySlot)
	{
		// When we push new items, we don't want to skip any wake-up.
		static constexpr bool bSkipFirstWakeUp = false;

		ProcessQueue(ConcurrencySlot, bSkipFirstWakeUp);
	}

	void FPimpl::CompleteWorkItem(uint32 ConcurrencySlot)
	{
		if (NumWorkItems.fetch_sub(1, std::memory_order_release) == 1)
		{
			if (FEvent* LocalCompletionEvent = CompletionEvent.load(std::memory_order_acquire))
			{
				LocalCompletionEvent->Trigger();
			}
		}

		ProcessQueueFromWorker(ConcurrencySlot);
	}

} // namespace UE::Tasks::TaskConcurrencyLimiter_Private
