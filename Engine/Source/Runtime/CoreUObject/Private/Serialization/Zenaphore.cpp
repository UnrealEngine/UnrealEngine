// Copyright Epic Games, Inc. All Rights Reserved.

#include "Zenaphore.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ScopeLock.h"

FZenaphore::FZenaphore()
{
	Event = FPlatformProcess::GetSynchEventFromPool(true);
}

FZenaphore::~FZenaphore()
{
	FPlatformProcess::ReturnSynchEventToPool(Event);
}

void FZenaphore::NotifyInternal(FZenaphoreWaiterNode* Waiter)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ZenaphoreTrigger);
	check(Waiter);
	FScopeLock Lock(&Mutex);
	Waiter->bTriggered = true;
	Event->Trigger();
}

void FZenaphore::NotifyOne()
{
	for (;;)
	{
		FZenaphoreWaiterNode* Waiter = HeadWaiter.Load();
		if (!Waiter)
		{
			return;
		}
		if (HeadWaiter.CompareExchange(Waiter, Waiter->Next))
		{
			NotifyInternal(Waiter);
			return;
		}
	}
}

void FZenaphore::NotifyAll()
{
	for (;;)
	{
		FZenaphoreWaiterNode* Waiter = HeadWaiter.Load();
		if (!Waiter)
		{
			return;
		}
		if (HeadWaiter.CompareExchange(Waiter, Waiter->Next))
		{
			NotifyInternal(Waiter);
		}
	}
}

FZenaphoreWaiter::~FZenaphoreWaiter()
{
	if (SpinCount)
	{
		// The node is still registered and a notifier may be about to touch it, so it has to be popped and
		// triggered before it goes away. Nothing guarantees another notification will come: a NotifyAll()
		// issued before the node was pushed already returned, e.g. FAsyncLoadingThread2::Stop() racing the
		// loading thread going idle. Notify ourselves; other waiters just get a spurious wakeup. If a notifier
		// already popped the node, WaitInternal() returns as soon as that notifier triggers it.
		Outer.NotifyAll();
		WaitInternal();
	}
}

void FZenaphoreWaiter::WaitInternal()
{
	for (;;)
	{
		Outer.Event->Wait(INT32_MAX, true);
		FScopeLock Lock(&Outer.Mutex);
		if (WaiterNode.bTriggered)
		{
			Outer.Event->Reset();
			return;
		}
	}
}

void FZenaphoreWaiter::Wait()
{
	if (SpinCount == 0)
	{
		FZenaphoreWaiterNode* OldHeadWaiter = nullptr;
		WaiterNode.bTriggered = false;
		WaiterNode.Next = nullptr;
		while (!Outer.HeadWaiter.CompareExchange(OldHeadWaiter, &WaiterNode))
		{
			WaiterNode.Next = OldHeadWaiter;
		}
		++SpinCount;
	}
	else
	{
		WaitInternal();
		SpinCount = 0;
	}
}
