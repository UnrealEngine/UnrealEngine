// Copyright Epic Games, Inc. All Rights Reserved.

#include "Async/SharedMutex.h"

#include "Async/Fundamental/Scheduler.h"
#include "Async/ParkingLot.h"
#include "HAL/PlatformProcess.h"

namespace UE
{

inline const void* FSharedMutex::GetLockAddress() const
{
	return &State;
}

inline const void* FSharedMutex::GetSharedLockAddress() const
{
	// Shared locks need a distinct address from exclusive locks to allow threads waiting for exclusive ownership
	// to be woken up without waking any threads waiting for shared ownership.
	return (const uint8*)&State + 1;
}

void FSharedMutex::LockSlow()
{
	constexpr int32 SpinLimit = 40;
	int32 SpinCount = 0;
	for (uint32 CurrentState = State.load(std::memory_order_relaxed);;)
	{
		// Try to acquire the lock if it was unlocked, even if there are waiting threads.
		// Acquiring the lock despite the waiting threads means that this lock is not FIFO and thus not fair.
		if (!(CurrentState & (IsLockedFlag | SharedLockCountMask)))
		{
			if (State.compare_exchange_weak(CurrentState, CurrentState | IsLockedFlag, std::memory_order_acquire, std::memory_order_relaxed))
			{
				return;
			}
			continue;
		}

		// Spin up to the spin limit while there are no waiting threads.
		if (!(CurrentState & HasWaitingLockFlag) && SpinCount < SpinLimit)
		{
			FPlatformProcess::YieldThread();
			++SpinCount;
			CurrentState = State.load(std::memory_order_relaxed);
			continue;
		}

		// Store that there are waiting threads. Restart if the state has changed since it was loaded.
		if (!(CurrentState & HasWaitingLockFlag))
		{
			if (!State.compare_exchange_weak(CurrentState, CurrentState | HasWaitingLockFlag, std::memory_order_relaxed))
			{
				continue;
			}
			CurrentState |= HasWaitingLockFlag;
		}

		// Do not enter oversubscription during a wait on a mutex since the wait is generally too short
		// for it to matter and it can worsen performance a lot for heavily contended locks.
		LowLevelTasks::Private::FOversubscriptionAllowedScope _(false);

		// Wait if the state has not changed. Either way, loop back and try to acquire the lock trying to wait.
		ParkingLot::Wait(GetLockAddress(), [this, CurrentState] { return State.load(std::memory_order_relaxed) == CurrentState; }, []{});
		CurrentState = State.load(std::memory_order_relaxed);
	}
}

void FSharedMutex::UnlockSlow()
{
	// Unlock immediately to allow other threads to acquire the lock while this thread looks for a thread to wake.
	uint32 CurrentState = State.fetch_and(~IsLockedFlag, std::memory_order_release);
	checkSlow(CurrentState & IsLockedFlag);
	CurrentState &= ~IsLockedFlag;

	if (CurrentState & HasWaitingLockFlag)
	{
		// Wake one thread that is waiting to acquire an exclusive lock.
		ParkingLot::WakeOne(GetLockAddress(), [this](ParkingLot::FWakeState WakeState) -> uint64
		{
			if (!WakeState.bHasWaitingThreads)
			{
				State.fetch_and(~HasWaitingLockFlag, std::memory_order_relaxed);
			}
			return 0;
		});
	}
	else if (CurrentState & HasWaitingSharedLockFlag)
	{
		// Wake every thread that is waiting to acquire a shared lock.
		// The awoken threads might race against other exclusive locks.
		if (State.fetch_and(~HasWaitingSharedLockFlag, std::memory_order_relaxed) & HasWaitingSharedLockFlag)
		{
			ParkingLot::WakeAll(GetSharedLockAddress());
		}
	}
}

void FSharedMutex::LockSharedSlow()
{
	constexpr int32 SpinLimit = 40;
	int32 SpinCount = 0;
	for (uint32 CurrentState = State.load(std::memory_order_relaxed);;)
	{
		// Try to acquire the lock if it is unlocked and there are no waiting threads.
		if (!(CurrentState & (IsLockedFlag | HasWaitingLockFlag)))
		{
			if (State.compare_exchange_weak(CurrentState, CurrentState + (1 << SharedLockCountShift), std::memory_order_acquire, std::memory_order_relaxed))
			{
				return;
			}
			continue;
		}

		// Spin up to the spin limit while there are no waiting threads.
		if (!(CurrentState & HasWaitingLockFlag) && SpinCount < SpinLimit)
		{
			FPlatformProcess::YieldThread();
			++SpinCount;
			CurrentState = State.load(std::memory_order_relaxed);
			continue;
		}

		// Store that there are waiting threads. Restart if the state has changed since it was loaded.
		if (!(CurrentState & HasWaitingSharedLockFlag))
		{
			if (!State.compare_exchange_weak(CurrentState, CurrentState | HasWaitingSharedLockFlag, std::memory_order_relaxed))
			{
				continue;
			}
			CurrentState |= HasWaitingSharedLockFlag;
		}

		// Do not enter oversubscription during a wait on a mutex since the wait is generally too short
		// for it to matter and it can worsen performance a lot for heavily contended locks.
		LowLevelTasks::Private::FOversubscriptionAllowedScope _(false);

		// Wait if the state has not changed. Either way, loop back and try to acquire the lock trying to wait.
		ParkingLot::Wait(GetSharedLockAddress(), [this, CurrentState] { return State.load(std::memory_order_relaxed) == CurrentState; }, []{});
		CurrentState = State.load(std::memory_order_relaxed);
	}
}

void FSharedMutex::UnlockSharedSlow()
{
	// This path is only taken when the last shared lock is released and there is a waiting exclusive lock.
	// Wake one thread that is waiting to acquire an exclusive lock.
	ParkingLot::WakeOne(GetLockAddress(), [this](ParkingLot::FWakeState WakeState) -> uint64
	{
		if (!WakeState.bHasWaitingThreads)
		{
			State.fetch_and(~HasWaitingLockFlag, std::memory_order_relaxed);
		}
		return 0;
	});
}

} // UE
