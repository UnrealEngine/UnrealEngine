// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	// Pairs with the fence in ProcessQueue after releasing a slot: either our Alloc sees that slot, or the releasing
	// thread's WorkQueue re-check sees our item. Without it both can miss each other and strand the item.
	std::atomic_thread_fence(std::memory_order_seq_cst);

	uint32 ConcurrencySlot;
	if (ConcurrencySlots.Alloc(ConcurrencySlot))
	{
		ProcessQueueFromPush(ConcurrencySlot);
	}
}

bool FPimpl::Wait(FTimespan Timeout)
{
	if (NumWorkItems.load(std::memory_order_acquire) == 0)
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

	// The event stays triggered after the work item count last reached zero. Reset it before checking the count again,
	// otherwise the throttling wait below returns immediately for work items that were pushed since then.
	LocalCompletionEvent->Reset();

	if (NumWorkItems.load(std::memory_order_acquire) == 0)
	{
		return true;
	}

	// We must use the global TaskScheduler's retraction feature (via the call to TryExpedite) to drain all tasks we
	// can find that are queued in the global TaskScheduler but not yet started, because at any time all of the
	// workerthreads in the global TaskScheduler might start working on tasks from another system (e.g. one calling
	// ParallelFor) and be unable to immediately work on the task that we launched. And if all of those tasks block on
	// a resource that our waitthread is holding (e.g. the AssetRegistry's internal critical section), then we would
	// deadlock. For simplicity we wait for a task to be launched into the global TaskScheduler before retracting the
	// task; this is a slight performance wastage but prevents us from having to duplicate or generalize the
	// ProcessQueue code to be called from here as well.
	bool bDidSomething;
	do
	{
		bDidSomething = false;
		for (int32 SlotIndex = 0; SlotIndex < ScheduledTasks.Num(); ++SlotIndex)
		{
			// If the task is being executed then the value will likely be null. However, it's possible the task is 
			// being executed but hasn't cleared this state yet. That is _fine_ since it means our expedite 
			// below will simply fail but it means we are now responsible for destroying the task and must call Release.
			if (FLimiterTask* LimiterTask = ScheduledTasks[SlotIndex].Task.exchange(nullptr, std::memory_order_acquire))
			{
				bDidSomething = true;
				// We populate ScheduledTasks before launching the task, as such we may have retracted a task
				// that hasn't launched yet. To handle that case we TryExecute, and if that fails 
				// (because we are already scheduled) we then expedite the task
				if (!LimiterTask->Task.TryExecute())
				{
					LimiterTask->Task.TryExpedite();
				}
				LimiterTask->Release(); 
			}
		}

		// Avoid monopolizing the CPU to be friendly to platforms with a low core count
		if (!bDidSomething && NumWorkItems.load(std::memory_order_acquire) != 0)
		{
			LocalCompletionEvent->Wait(FTimespan::FromMilliseconds(1));
		}

	// Continue looking for retraction until all pushed items have completed. Stopping our search for retractables
	// as soon as we find nothing is retractable would potentially deadlock in the case that a workerthread afterwards
	// finishes our task that it was working on, queues our next task, but then is assigned another system's before it
	// can start working on the next task for us.
	} while (bDidSomething || NumWorkItems.load(std::memory_order_acquire) != 0);

	// NumWorkItems is 0. Do not wait on the event here because another thread calling Wait may have reset it since
	// the last CompleteWorkItem triggered it.
	return true;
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

			// Increment the refcount and set the ScheduledTask. As soon as ScheduledTasks is set the task might 
			// be retracted, including before it has been scheduled here. As a result, TryLaunch may fail but that 
			// will only occur when TryExecute on the retracting thread has succeeded ensuring our task has been run.
			LimiterTask->AddRef();

			// Additional reference held across TryLaunch: once published, a Wait() thread can
			// retract, execute and free the task before TryLaunch runs, which would then write ScheduledFlag
			// into freed memory.
			LimiterTask->AddRef();
			ScheduledTasks[ConcurrencySlot].Task.store(LimiterTask, std::memory_order_release); // Signal this task has now been scheduled
			// Publish must stay BEFORE TryLaunch: if the task ran to completion before the publish, the store
			// would resurrect a stale/completed entry in the slot, hiding its successor from retraction.
			LowLevelTasks::TryLaunch(Task, bWakeUpWorker ? LowLevelTasks::EQueuePreference::GlobalQueuePreference : LowLevelTasks::EQueuePreference::LocalQueuePreference, bWakeUpWorker);
			LimiterTask->Release(); // drop the reference held across TryLaunch; the task must not be accessed after this
		}
		else
		{
			ConcurrencySlots.Release(ConcurrencySlot);

			// A Push may have landed between our Pop and our Release: its Alloc failed while we still held the slot, so
			// it relies on us to process its item. Re-check the queue and, if it is non-empty, reclaim a slot via the
			// loop condition. The fence pairs with the one in AddWorkItem.
			std::atomic_thread_fence(std::memory_order_seq_cst);
			if (WorkQueue.IsEmpty())
			{
				break;
			}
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
