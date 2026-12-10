// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Fundamental/Oversubscription.h"
#include "Async/ParkingLot.h"
#include "AutoRTFM.h"

namespace UE
{

/**
 * A one-byte portable condition variable. Gives the same decent performance everywhere.
 *
 * Waiting and notifying are coordinated through the lock that the waiter passes to Wait. Any state
 * that a waiter blocks on must be modified only while that lock is held, otherwise a notify can be
 * lost: a waiter that evaluated the state before it changed will park after the notify has already
 * been delivered, and nothing will wake it.
 *
 * A return from Wait does not mean the awaited condition holds. Always re-check it in a loop:
 *
 *     TUniqueLock Lock(Mutex);
 *     while (!IsReady())
 *     {
 *         ConditionVariable.Wait(Lock);
 *     }
 *
 * Two things can return a waiter with the condition still false. A waiter reacquires the lock only
 * after it has been woken, so another thread can take the lock in that gap and consume whatever the
 * notify was announcing. Notifying without holding the lock also allows a thread that starts waiting
 * between the notify and the wake to be woken by it, because a wake targets whichever threads are
 * parked at the instant it runs and carries nothing to identify which notify it came from.
 */
class FConditionVariable final
{
public:
	constexpr FConditionVariable() = default;

	FConditionVariable(const FConditionVariable&) = delete;
	FConditionVariable& operator=(const FConditionVariable&) = delete;

	/**
	 * Wakes at most one waiting thread.
	 *
	 * May be called with or without the waiters' lock held. Holding it costs the woken thread a
	 * block on that lock before it can return, but is the only way to guarantee that a thread which
	 * begins waiting after this call is not woken by it.
	 */
	void NotifyOne()
	{
		if (bMayHaveWaiters)
		{
			AutoRTFM::UnreachableIfClosed();
			UE_AUTORTFM_OPEN
			{
				ParkingLot::WakeOne(
					&bMayHaveWaiters,
					[this] (ParkingLot::FWakeState WakeState) -> uint64
					{
						if (!WakeState.bHasWaitingThreads)
							bMayHaveWaiters = false;
						return 0;
					});
			};
		}
	}

	/**
	 * Wakes every waiting thread.
	 *
	 * Carries the same locking trade-off as NotifyOne.
	 */
	void NotifyAll()
	{
		if (bMayHaveWaiters)
		{
			bMayHaveWaiters = false;
			AutoRTFM::UnreachableIfClosed();
			UE_AUTORTFM_OPEN
			{
				ParkingLot::WakeAll(&bMayHaveWaiters);
			};
		}
	}

	/**
	 * Blocks until another thread notifies this condition variable.
	 *
	 * Lock must be held on entry. It is released while blocked and reacquired before returning, so
	 * the awaited condition must be re-checked after every return. See the class comment.
	 */
	template<typename TLock>
	void Wait(TLock& Lock)
	{
		{
			LowLevelTasks::FOversubscriptionScope _;
			AutoRTFM::UnreachableIfClosed();
			UE_AUTORTFM_OPEN
			{
				ParkingLot::Wait(
					&bMayHaveWaiters,
					[this] () -> bool
					{
						bMayHaveWaiters = true;
						return true;
					},
					[&Lock] ()
					{
						Lock.Unlock();
					});
			};
		}
		Lock.Lock();
	}

	/**
	 * Blocks until another thread notifies this condition variable or the wait time elapses.
	 *
	 * Lock must be held on entry. It is released while blocked and reacquired before returning.
	 *
	 * @param WaitTime   Relative time after which waiting is canceled and the thread wakes.
	 * @return True if a notify woke this thread, false if the wait time elapsed. The awaited
	 *         condition must be re-checked either way, because true does not mean it holds and
	 *         false does not mean it fails to hold.
	 */
	template<typename TLock>
	bool WaitFor(TLock& Lock, FMonotonicTimeSpan WaitTime)
	{
		ParkingLot::FWaitState WaitState;
		{
			LowLevelTasks::FOversubscriptionScope _(WaitTime > FMonotonicTimeSpan::Zero());
			AutoRTFM::UnreachableIfClosed();
			UE_AUTORTFM_OPEN
			{
				WaitState = ParkingLot::WaitFor(
					&bMayHaveWaiters,
					[this] () -> bool
					{
						bMayHaveWaiters = true;
						return true;
					},
					[&Lock] ()
					{
						Lock.Unlock();
					},
					WaitTime);
			};
		}
		Lock.Lock();
		return WaitState.bDidWake;
	}

	/**
	 * Blocks until another thread notifies this condition variable or the wait time is reached.
	 *
	 * Lock must be held on entry. It is released while blocked and reacquired before returning.
	 *
	 * @param WaitTime   Absolute time after which waiting is canceled and the thread wakes.
	 * @return True if a notify woke this thread, false if the wait time was reached. The awaited
	 *         condition must be re-checked either way, because true does not mean it holds and
	 *         false does not mean it fails to hold.
	 */
	template<typename TLock>
	bool WaitUntil(TLock& Lock, FMonotonicTimePoint WaitTime)
	{
		ParkingLot::FWaitState WaitState;
		{
			LowLevelTasks::FOversubscriptionScope _(WaitTime > FMonotonicTimePoint::Now());
			AutoRTFM::UnreachableIfClosed();
			UE_AUTORTFM_OPEN
			{
				WaitState = ParkingLot::WaitUntil(
					&bMayHaveWaiters,
					[this] () -> bool
					{
						bMayHaveWaiters = true;
						return true;
					},
					[&Lock] ()
					{
						Lock.Unlock();
					},
					WaitTime);
			};
		}
		Lock.Lock();
		return WaitState.bDidWake;
	}

private:
	std::atomic<bool> bMayHaveWaiters = false;
};

} // namespace UE
