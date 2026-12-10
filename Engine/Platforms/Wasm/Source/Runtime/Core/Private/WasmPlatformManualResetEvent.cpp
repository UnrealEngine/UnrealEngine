// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WasmPlatformManualResetEvent.h"

#include <climits>
#include <emscripten/threading.h>
#include <errno.h>
#include <limits>

namespace UE::HAL::Private
{

/**
 * Waits while the state is 0 until woken or until the wait time elapses.
 *
 * The wait may return early, such as from a wake that was meant for an earlier event at the same address,
 * which requires the caller to check the state and wait again if necessary.
 *
 * Builds without threads link a wait that returns immediately, which makes a wait on an event that is not
 * notified spin until its wait time elapses. Nothing else can run to notify the event in those builds.
 *
 * @param WaitTime   Relative time after which waiting is canceled. Must be greater than zero.
 * @return True if the wait time elapsed, otherwise false.
 */
inline static bool WasmWaitOnStateFor(std::atomic<uint32>& State, FMonotonicTimeSpan WaitTime)
{
	// The wait converts its timeout to nanoseconds as int64. Wait without a timeout, which is requested by
	// infinity, when the wait time is infinite or large enough to be at risk of overflowing that conversion.
	constexpr double MaxWaitMs = double(std::numeric_limits<int64>::max() / 2'000'000);
	const double RawWaitMs = WaitTime.ToMilliseconds();
	const double WaitMs = RawWaitMs < MaxWaitMs ? RawWaitMs : std::numeric_limits<double>::infinity();
	return emscripten_futex_wait(&State, 0, WaitMs) == -ETIMEDOUT;
}

FORCENOINLINE void FWasmManualResetEvent::WaitSlow()
{
	for (;;)
	{
		if (State.load(std::memory_order_acquire))
		{
			return;
		}
		emscripten_futex_wait(&State, 0, std::numeric_limits<double>::infinity());
	}
}

FORCENOINLINE bool FWasmManualResetEvent::WaitForSlow(FMonotonicTimeSpan WaitTime)
{
	// A negative timeout must not reach the wait because it is treated as no timeout.
	bool bNotified = !!State.load(std::memory_order_acquire);
	if (bNotified || WaitTime <= FMonotonicTimeSpan::Zero())
	{
		return bNotified;
	}

	const bool bTimedOut = WasmWaitOnStateFor(State, WaitTime);
	bNotified = !!State.load(std::memory_order_acquire);
	if (LIKELY(bNotified || bTimedOut))
	{
		return bNotified;
	}

	// Handle a spurious wake by waiting until the wait time has elapsed one more time because WaitUntilSlow
	// handles spurious wakes in a loop and avoids exceeding the originally requested wake time by more than
	// the typical variation due to scheduling imprecision.
	return WaitUntilSlow(FMonotonicTimePoint::Now() + WaitTime);
}

FORCENOINLINE bool FWasmManualResetEvent::WaitUntilSlow(FMonotonicTimePoint WaitTime)
{
	// The wait takes a relative timeout, which is calculated again after every wake that leaves the state at 0.
	for (;;)
	{
		if (State.load(std::memory_order_acquire))
		{
			return true;
		}

		const FMonotonicTimeSpan WaitSpan = WaitTime - FMonotonicTimePoint::Now();
		if (WaitSpan <= FMonotonicTimeSpan::Zero())
		{
			return false;
		}

		if (WasmWaitOnStateFor(State, WaitSpan))
		{
			return !!State.load(std::memory_order_acquire);
		}
	}
}

void FWasmManualResetEvent::Notify()
{
	if (State.exchange(1, std::memory_order_release) == 0)
	{
		// Waking an address never accesses memory at that address, which makes it safe for the waiting
		// thread to destroy the event as soon as it observes the notified state.
		emscripten_futex_wake(&State, INT_MAX);
	}
}

} // UE::HAL::Private
