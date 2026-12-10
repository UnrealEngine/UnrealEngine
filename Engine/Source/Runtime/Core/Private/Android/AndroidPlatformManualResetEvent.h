// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Defines.h"
#include "CoreTypes.h"
#include "Misc/MonotonicTime.h"

#include <atomic>

namespace UE::HAL::Private
{

/**
 * A manual reset event that supports only one thread waiting and one thread notifying at a time.
 *
 * Only one waiting thread may call Reset() or the Wait() functions.
 * Only one notifying thread may call Notify() once until the event is reset.
 */
class AUTORTFM_DISABLE FAndroidManualResetEvent
{
public:
	FAndroidManualResetEvent() = default;
	FAndroidManualResetEvent(const FAndroidManualResetEvent&) = delete;
	FAndroidManualResetEvent& operator=(const FAndroidManualResetEvent&) = delete;

	/**
	 * Resets the event to permit another Wait/Notify cycle.
	 *
	 * Must only be called by the waiting thread, and only when there is no possibility of waking
	 * occurring concurrently with the reset.
	 */
	inline void Reset()
	{
		State.store(0, std::memory_order_relaxed);
	}

	/**
	 * Polls whether the event is in the notified state.
	 *
	 * @return True if notified, otherwise false.
	 */
	inline bool Poll()
	{
		return !!State.load(std::memory_order_acquire);
	}

	/**
	 * Waits for Notify() to be called.
	 *
	 * Notify() may be called prior to Wait(), and this will return immediately in that case.
	 */
	inline void Wait()
	{
		if (!State.load(std::memory_order_acquire))
		{
			WaitSlow();
		}
	}

	/**
	 * Waits for the wait time for Notify() to be called.
	 *
	 * Notify() may be called prior to WaitFor(), and this will return immediately in that case.
	 *
	 * @param WaitTime   Relative time after which waiting is canceled and the thread wakes.
	 * @return True if Notify() was called before the wait time elapsed, otherwise false.
	 */
	inline bool WaitFor(FMonotonicTimeSpan WaitTime)
	{
		return State.load(std::memory_order_acquire) || WaitForSlow(WaitTime);
	}

	/**
	 * Waits until the wait time for Notify() to be called.
	 *
	 * Notify() may be called prior to WaitUntil(), and this will return immediately in that case.
	 *
	 * @param WaitTime   Absolute time after which waiting is canceled and the thread wakes.
	 * @return True if Notify() was called before the wait time elapsed, otherwise false.
	 */
	inline bool WaitUntil(FMonotonicTimePoint WaitTime)
	{
		return State.load(std::memory_order_acquire) || WaitUntilSlow(WaitTime);
	}

	/**
	 * Notifies the waiting thread.
	 *
	 * Notify() may be called prior to one of the wait functions, and the eventual wait call will
	 * return immediately when that occurs.
	 */
	void Notify();

private:
	void WaitSlow();
	bool WaitForSlow(FMonotonicTimeSpan WaitTime);
	bool WaitUntilSlow(FMonotonicTimePoint WaitTime);

	// 0 = Reset, 1 = Notified
	std::atomic<uint32> State = 0;
};

} // UE::HAL::Private

namespace UE { using FPlatformManualResetEvent = UE::HAL::Private::FAndroidManualResetEvent; }
