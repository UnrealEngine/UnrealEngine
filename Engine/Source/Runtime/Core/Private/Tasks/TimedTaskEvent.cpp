// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tasks/TimedTaskEvent.h"

#include "Algo/HeapPop.h"
#include "Algo/HeapPush.h"
#include "Async/EventCount.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "HAL/Thread.h"
#include "Misc/MonotonicTime.h"
#include "Misc/UEOps.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/RefCounting.h"
#include "Templates/NoDestroy.h"
#include "Templates/UniquePtr.h"

namespace UE::Tasks::Private
{

UE_OPS_NAMESPACE_VISIBLE()

/**
 * Queue that fires FTimedTaskEvent when its deadline is reached.
 *
 * A high-priority thread waits until the next deadline and is torn down when idle for a while.
 * Pending events are stored in a min-heap ordered by deadline.
 * Pending events are triggered on shutdown.
 */
class FTimedTaskEventQueue
{
	struct FTimedEvent
	{
		FMonotonicTimePoint Deadline;
		TRefCountPtr<FTaskBase> Event;

		bool UEOpLessThan(const FTimedEvent& Other) const
		{
			return Deadline < Other.Deadline;
		}
	};

public:
	static FTimedTaskEventQueue& Get()
	{
		// Leaked to provide inline triggering of events queued after shutdown.
		static TNoDestroy<FTimedTaskEventQueue> Queue;
		return *Queue;
	}

	void Schedule(FTaskBase* Event, FMonotonicTimePoint Deadline)
	{
		bool bAlreadyShutDown = false;
		bool bStartThread = false;
		bool bWakeThread = false;

		{
			TUniqueLock Lock(Mutex);

			if (UNLIKELY(bShutdown))
			{
				bAlreadyShutDown = true;
			}
			else
			{
				Heap.Add({Deadline, Event});
				Algo::HeapPush(Heap);

				if (!bThreadRunning)
				{
					bThreadRunning = true;
					bStartThread = true;
				}
				else if (Deadline < CurrentWaitDeadline)
				{
					bWakeThread = true;
				}
			}
		}

		if (UNLIKELY(bAlreadyShutDown))
		{
			Event->Trigger(sizeof(FTaskEventBase));
		}
		else if (bStartThread)
		{
			StartThread();
		}
		else if (bWakeThread)
		{
			WakeEvent.Notify();
		}
	}

	void Shutdown()
	{
		{
			TUniqueLock Lock(Mutex);
			bShutdown = true;
		}

		WakeEvent.Notify();

		TUniqueLock ThreadLock(ThreadMutex);

		if (Thread.IsValid())
		{
			Thread->Join();
			Thread.Reset();
		}

		TArray<TRefCountPtr<FTaskBase>> ToTrigger;
		{
			TUniqueLock Lock(Mutex);
			PopDueEventsNoLock(ToTrigger);
			bThreadRunning = false;
		}

		TriggerEvents(ToTrigger);
	}

private:
	void StartThread()
	{
		TUniqueLock ThreadLock(ThreadMutex);

		{
			bool bAlreadyShutDown = false;
			TArray<TRefCountPtr<FTaskBase>> ToTrigger;
			{
				TUniqueLock Lock(Mutex);
				if (UNLIKELY(bShutdown))
				{
					bAlreadyShutDown = true;
					PopDueEventsNoLock(ToTrigger);
					bThreadRunning = false;
				}
			}

			if (UNLIKELY(bAlreadyShutDown))
			{
				TriggerEvents(ToTrigger);
				return;
			}
		}

		if (Thread.IsValid())
		{
			Thread->Join();
		}

		Thread = MakeUnique<FThread>(
			TEXT("TimedTaskEvents"),
			[this] { ThreadMain(); },
			[this] { SingleThreadTick(); },
			0 /* StackSize */,
			TPri_Highest);
	}

	void ThreadMain()
	{
		FMonotonicTimePoint IdleDeadline = FMonotonicTimePoint::Infinity();

		for (;;)
		{
			{
				TArray<TRefCountPtr<FTaskBase>> ToTrigger;
				{
					TUniqueLock Lock(Mutex);
					PopDueEventsNoLock(ToTrigger);
				}
				TriggerEvents(ToTrigger);
			}

			FEventCountToken WakeToken;
			FMonotonicTimePoint WaitDeadline;

			{
				TUniqueLock Lock(Mutex);

				if (Heap.IsEmpty())
				{
					const FMonotonicTimePoint Now = FMonotonicTimePoint::Now();
					if (IdleDeadline.IsInfinity())
					{
						IdleDeadline = Now + ThreadIdleTimeout;
					}

					if (bShutdown || IdleDeadline <= Now)
					{
						bThreadRunning = false;
						break;
					}

					WaitDeadline = CurrentWaitDeadline = IdleDeadline;
				}
				else
				{
					IdleDeadline = FMonotonicTimePoint::Infinity();

					if (UNLIKELY(bShutdown))
					{
						continue;
					}

					WaitDeadline = CurrentWaitDeadline = Heap[0].Deadline;
				}

				// Prepare while holding the lock to avoid missing a change to the top of the heap.
				WakeToken = WakeEvent.PrepareWait();
			}

			WakeEvent.WaitUntil(WakeToken, WaitDeadline);
		}
	}

	void SingleThreadTick()
	{
		TArray<TRefCountPtr<FTaskBase>> ToTrigger;
		{
			TUniqueLock Lock(Mutex);
			PopDueEventsNoLock(ToTrigger);
		}
		TriggerEvents(ToTrigger);
	}

	// Pops events that are past their deadline as well as events at the top of the heap that were triggered early.
	// Pops everything on shutdown.
	void PopDueEventsNoLock(TArray<TRefCountPtr<FTaskBase>>& OutEvents)
	{
		const FMonotonicTimePoint Now = FMonotonicTimePoint::Now();
		while (!Heap.IsEmpty() && (bShutdown || Heap[0].Deadline <= Now || Heap[0].Event->IsCompleted()))
		{
			Algo::HeapPop(Heap);
			FTimedEvent TimedEvent = Heap.Pop(EAllowShrinking::No);
			OutEvents.Emplace(MoveTemp(TimedEvent.Event));
		}
	}

	static void TriggerEvents(TArray<TRefCountPtr<FTaskBase>>& Events)
	{
		if (Events.IsEmpty())
		{
			return;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(Tasks::TriggerTimedTaskEvents);

		for (const TRefCountPtr<FTaskBase>& Event : Events)
		{
			Event->Trigger(sizeof(FTaskEventBase));
		}
	}

	/** Delay before shutting down the thread when it is idle. */
	static constexpr FMonotonicTimeSpan ThreadIdleTimeout = FMonotonicTimeSpan::FromSeconds(15 * 60);

	TArray<FTimedEvent> Heap;
	FMonotonicTimePoint CurrentWaitDeadline;
	bool bThreadRunning = false;
	bool bShutdown = false;
	FMutex Mutex;

	FEventCount WakeEvent;

	TUniquePtr<FThread> Thread;
	FMutex ThreadMutex; // When locked together with Mutex, this must be locked first.
};

void ScheduleTimedTaskEvent(TNotNull<FTaskBase*> Event, FMonotonicTimePoint Deadline)
{
	if (Deadline <= FMonotonicTimePoint::Now())
	{
		Event->Trigger(sizeof(FTaskEventBase));
		return;
	}

	FTimedTaskEventQueue::Get().Schedule(Event, Deadline);
}

void ShutDownTimedTaskEvents()
{
	FTimedTaskEventQueue::Get().Shutdown();
}

} // UE::Tasks::Private
