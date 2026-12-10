// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Tasks/Task.h"

/**
 * A background task whose result is handed back through a slot the game thread polls.
 *
 * Standalone Slate apps do not pump the game thread's task queue, so a worker cannot marshal its
 * result with AsyncTask(ENamedThreads::GameThread, ...) -- it would compile and never run. The
 * worker publishes here instead and an active timer drains it.
 *
 * Drain does not clear the task handle: a slot may hold a finished worker's result while the next
 * worker is already running, and clearing it there would report the new worker as idle.
 */
template <typename TResult>
class TPolledTaskSlot
{
public:
	/** A worker is running. A finished worker whose result is still undrained is not in flight. */
	bool IsInFlight() const
	{
		return Task.IsValid() && !Task.IsCompleted();
	}

	/**
	 * A worker is running, or one has finished and its result has not been picked up.
	 *
	 * @return what callers should poll: stopping on IsInFlight alone drops a result published
	 *         between the drain and the check.
	 */
	bool IsBusy() const
	{
		if (IsInFlight())
		{
			return true;
		}
		FScopeLock Lock(&SlotLock);
		return PendingResult.IsValid();
	}

	void SetTask(UE::Tasks::FTask InTask)
	{
		Task = MoveTemp(InTask);
	}

	/**
	 * Called from the worker.
	 *
	 * A later result replaces an undrained earlier one, which is only safe because every caller
	 * runs one worker at a time: the search filter supersedes by epoch, the container export
	 * refuses a second request while one is in flight.
	 */
	void Publish(TSharedPtr<TResult> Result)
	{
		FScopeLock Lock(&SlotLock);
		PendingResult = MoveTemp(Result);
	}

	/** Called from the game thread. @return null when nothing has been published since the last drain. */
	TSharedPtr<TResult> Drain()
	{
		FScopeLock Lock(&SlotLock);
		TSharedPtr<TResult> Picked = MoveTemp(PendingResult);
		PendingResult.Reset();
		return Picked;
	}

	/** Releases the task handle. Callers that gate relaunching on IsInFlight do not need this. */
	void ResetTask()
	{
		Task = UE::Tasks::FTask();
	}

	/**
	 * Blocks until the worker finishes; safe when none is running.
	 *
	 * Shutdown needs this: a worker reading data the owner is about to drop has to be joined, not
	 * just observed as finished.
	 */
	void Wait()
	{
		if (Task.IsValid())
		{
			Task.Wait();
		}
	}

private:
	UE::Tasks::FTask Task;
	mutable FCriticalSection SlotLock;
	TSharedPtr<TResult> PendingResult;
};
