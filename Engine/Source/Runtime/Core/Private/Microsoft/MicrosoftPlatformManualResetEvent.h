// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/MonotonicTime.h"

#include <atomic>

namespace UE::HAL::Private
{

/** @see FGenericPlatformManualResetEvent */
class FMicrosoftManualResetEvent
{
public:
	FMicrosoftManualResetEvent() = default;
	FMicrosoftManualResetEvent(const FMicrosoftManualResetEvent&) = delete;
	FMicrosoftManualResetEvent& operator=(const FMicrosoftManualResetEvent&) = delete;

	inline void Reset()
	{
		bWait.store(true, std::memory_order_relaxed);
	}

	inline bool Poll()
	{
		return !bWait.load(std::memory_order_acquire);
	}

	inline void Wait()
	{
		if (bWait.load(std::memory_order_acquire))
		{
			WaitSlow();
		}
	}

	inline bool WaitFor(FMonotonicTimeSpan WaitTime)
	{
		return !bWait.load(std::memory_order_acquire) || WaitForSlow(WaitTime);
	}

	inline bool WaitUntil(FMonotonicTimePoint WaitTime)
	{
		return !bWait.load(std::memory_order_acquire) || WaitUntilSlow(WaitTime);
	}

	void Notify();

private:
	void WaitSlow();
	bool WaitForSlow(FMonotonicTimeSpan WaitTime);
	bool WaitUntilSlow(FMonotonicTimePoint WaitTime);

	std::atomic<bool> bWait = true;
};

} // UE::HAL::Private
