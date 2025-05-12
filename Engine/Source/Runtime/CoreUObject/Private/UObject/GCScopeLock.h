// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	Garbage Collection scope lock. 
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ScopeLock.h"
#include "Async/ManualResetEvent.h"
#include "Async/SharedMutex.h"
#include "Async/SharedLock.h"
#include "Async/UniqueLock.h"

#include <atomic>

/**
* Garbage Collection synchronization objects
* Will not lock other threads if GC is not running.
* Has the ability to only lock for GC if no other locks are present.
*/
class FGCCSyncObject
{
	/** Shared mutex for thread safe operations */
	UE::FSharedMutex SharedMutex;
	/** Event used to block non-game threads when GC is running */
	UE::FManualResetEvent GCUnlockedEvent;
	/** True if GC wants to run but is blocked by some other thread \
	    This flag is not automatically enforced on the async threads, instead
			threads have to manually implement support for it. */
	std::atomic<bool> GCWantsToRunCounter = false;


public:
	FGCCSyncObject() = default;

	/** Creates the singleton object */
	static void Create();

	/** Gets the singleton object */
	static FGCCSyncObject& Get();

	/** Lock on non-game thread. Will block if GC is running.
	    Returns true if a matching call to UnlockAsyncUnconditional is be required.
	*/
	bool LockAsync()
	{
		if (!IsInGameThread())
		{
			// Wait until GC is done if it was running when entering this function
			while (true)
			{
				if (SharedMutex.IsLocked())
				{
					// Using an event instead of just doing LockShared() because we want oversubscription
					GCUnlockedEvent.Wait();
				}
				if (SharedMutex.TryLockShared())
				{
					return true;
				}
			}
		}

		return false;
	}

	/** Attempt async Lock **/
	bool TryLockAsync()
	{
		if (!IsInGameThread())
		{
			if (SharedMutex.TryLockShared())
			{
				return true;
			}

			return false;
		}

		return true;
	}

	/** Release lock from non-game thread */
	void UnlockAsync()
	{
		if (!IsInGameThread())
		{
			SharedMutex.UnlockShared();
		}
	}

	/** Release lock unconditionally when you know you already have a lock */
	void UnlockAsyncUnconditional()
	{
		SharedMutex.UnlockShared();
	}

	/** Lock for GC. Will block if any other thread has locked. */
	void GCLock()
	{
		// Signal other threads that GC wants to run
		SetGCIsWaiting();

		SharedMutex.Lock();
		GCUnlockedEvent.Reset();
		// At this point GC can run so remove the signal that it's waiting
		FPlatformMisc::MemoryBarrier();
		ResetGCIsWaiting();
	}
	/** Checks if any async thread has a lock */
	bool IsAsyncLocked() const
	{
		return SharedMutex.IsLockShared();
	}
	/** Checks if GC has a lock */
	bool IsGCLocked() const
	{
		return SharedMutex.IsLocked();
	}
	/** Lock for GC. Will not block and return false if any other thread has already locked. */
	bool TryGCLock()
	{
		if (SharedMutex.TryLock())
		{
			GCUnlockedEvent.Reset();
			return true;
		}

		return false;
	}

	/** Unlock GC */
	void GCUnlock()
	{
		SharedMutex.Unlock();
		GCUnlockedEvent.Notify();
	}

	/** Manually mark GC state as 'waiting to run' */
	void SetGCIsWaiting()
	{
		GCWantsToRunCounter.store(true, std::memory_order_relaxed);
	}

	/** Manually reset GC 'waiting to run' state*/
	void ResetGCIsWaiting()
	{
		GCWantsToRunCounter.store(false, std::memory_order_relaxed);
	}

	/** True if GC wants to run on the game thread but is maybe blocked by some other thread */
	FORCEINLINE bool IsGCWaiting() const
	{
		return GCWantsToRunCounter.load(std::memory_order_relaxed);
	}
};
