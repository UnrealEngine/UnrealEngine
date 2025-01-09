// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include <atomic>

#define UE_API CORE_API

namespace UE
{

/**
 * A four-byte shared mutex that is not fair and does not support recursive locking.
 *
 * Prefer FMutex when shared locking is not required.
 * All new shared locks will wait when any thread is waiting to take an exclusive lock.
 * An exclusive lock and a shared lock may not be simultaneously held by the same thread.
 */
class FSharedMutex final
{
public:
	constexpr FSharedMutex() = default;

	FSharedMutex(const FSharedMutex&) = delete;
	FSharedMutex& operator=(const FSharedMutex&) = delete;

	inline bool TryLock()
	{
		uint32 Expected = State.load(std::memory_order_relaxed);
		return !(Expected & (IsLockedFlag | SharedLockCountMask)) &&
			State.compare_exchange_strong(Expected, Expected | IsLockedFlag,
				std::memory_order_acquire, std::memory_order_relaxed);
	}

	inline void Lock()
	{
		uint32 Expected = 0;
		if (LIKELY(State.compare_exchange_weak(Expected, IsLockedFlag, std::memory_order_acquire, std::memory_order_relaxed)))
		{
			return;
		}
		LockSlow();
	}

	inline void Unlock()
	{
		uint32 Expected = IsLockedFlag;
		if (LIKELY(State.compare_exchange_weak(Expected, 0, std::memory_order_release, std::memory_order_relaxed)))
		{
			return;
		}
		UnlockSlow();
	}

	inline bool TryLockShared()
	{
		uint32 Expected = State.load(std::memory_order_relaxed);
		return !(Expected & (IsLockedFlag | HasWaitingLockFlag)) &&
			State.compare_exchange_strong(Expected, Expected + (1 << SharedLockCountShift),
				std::memory_order_acquire, std::memory_order_relaxed);
	}

	inline void LockShared()
	{
		uint32 Expected = State.load(std::memory_order_relaxed);
		if (LIKELY(!(Expected & (IsLockedFlag | HasWaitingLockFlag)) &&
			State.compare_exchange_weak(Expected, Expected + (1 << SharedLockCountShift),
				std::memory_order_acquire, std::memory_order_relaxed)))
		{
			return;
		}
		LockSharedSlow();
	}

	inline void UnlockShared()
	{
		const uint32 LastState = State.fetch_sub(1 << SharedLockCountShift, std::memory_order_release);
		checkSlow(LastState & SharedLockCountMask);
		constexpr uint32 WakeState = HasWaitingLockFlag | (1 << SharedLockCountShift);
		if (LIKELY((LastState & ~HasWaitingSharedLockFlag) != WakeState))
		{
			return;
		}
		UnlockSharedSlow();
	}

private:
	UE_API void LockSlow();
	UE_API void UnlockSlow();
	UE_API void LockSharedSlow();
	UE_API void UnlockSharedSlow();

	const void* GetLockAddress() const;
	const void* GetSharedLockAddress() const;

	static constexpr uint32 IsLockedFlag = 1 << 0;
	static constexpr uint32 HasWaitingLockFlag = 1 << 1;
	static constexpr uint32 HasWaitingSharedLockFlag = 1 << 2;
	static constexpr uint32 SharedLockCountShift = 3;
	static constexpr uint32 SharedLockCountMask = 0xffff'fff8;

	std::atomic<uint32> State = 0;
};

} // UE

#undef UE_API
