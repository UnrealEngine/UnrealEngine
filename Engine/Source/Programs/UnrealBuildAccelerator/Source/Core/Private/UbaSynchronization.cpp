// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaSynchronization.h"
#include "UbaParkingLot.h"
#include "UbaPlatform.h"
#include "UbaStringBuffer.h"
#include "UbaTimer.h"
#if PLATFORM_LINUX
#include <time.h>
#endif

namespace uba
{
	bool CriticalSection::TryEnter()
	{
		const u32 currentThreadId = GetCurrentThreadIdU32();
		u32 currentState = state.load(std::memory_order_relaxed);

		// Try to acquire the lock if it was unlocked, even if there are waiting threads.
		// Acquiring the lock despite the waiting threads means that this lock is not FIFO and thus not fair.
		if (!(currentState & lockCountMask))
		{
			if (state.compare_exchange_strong(currentState, currentState | (1 << lockCountShift), std::memory_order_acquire, std::memory_order_relaxed))
			{
				UBA_ASSERT(threadId.load(std::memory_order_relaxed) == 0);
				threadId.store(currentThreadId, std::memory_order_relaxed);
				return true;
			}
		}

		// Lock recursively if this is the thread that holds the lock.
		if (threadId.load(std::memory_order_relaxed) == currentThreadId)
		{
			state.fetch_add(1 << lockCountShift, std::memory_order_relaxed);
			return true;
		}

		return false;
	}

	void CriticalSection::Enter()
	{
		const u32 currentThreadId = GetCurrentThreadIdU32();
		u32 currentState = state.load(std::memory_order_relaxed);

		// Try to acquire the lock if it was unlocked, even if there are waiting threads.
		// Acquiring the lock despite the waiting threads means that this lock is not FIFO and thus not fair.
		if (!(currentState & lockCountMask))
		{
			if (state.compare_exchange_weak(currentState, currentState | (1 << lockCountShift), std::memory_order_acquire, std::memory_order_relaxed))
			{
				UBA_ASSERT(threadId.load(std::memory_order_relaxed) == 0);
				threadId.store(currentThreadId, std::memory_order_relaxed);
				return;
			}
		}

		// Lock recursively if this is the thread that holds the lock.
		if (threadId.load(std::memory_order_relaxed) == currentThreadId)
		{
			state.fetch_add(1 << lockCountShift, std::memory_order_relaxed);
			return;
		}

		EnterSlow(currentState, currentThreadId);
	}

	void CriticalSection::EnterSlow(u32 currentState, u32 currentThreadId)
	{
		constexpr u32 spinLimit = 40;
		u32 spinCount = 0;
		for (;;)
		{
			// Try to acquire the lock if it was unlocked, even if there are waiting threads.
			// Acquiring the lock despite the waiting threads means that this lock is not FIFO and thus not fair.
			if (!(currentState & lockCountMask))
			{
				if (state.compare_exchange_weak(currentState, currentState | (1 << lockCountShift), std::memory_order_acquire, std::memory_order_relaxed))
				{
					UBA_ASSERT(threadId.load(std::memory_order_relaxed) == 0);
					threadId.store(currentThreadId, std::memory_order_relaxed);
					return;
				}
				continue;
			}

			// Spin up to the spin limit while there are no waiting threads.
			if (!(currentState & mayHaveWaitingLockFlag) && spinCount < spinLimit)
			{
				YieldInSpinWait();
				++spinCount;
				currentState = state.load(std::memory_order_relaxed);
				continue;
			}

			// Store that there are waiting threads. Restart if the state has changed since it was loaded.
			if (!(currentState & mayHaveWaitingLockFlag))
			{
				if (!state.compare_exchange_weak(currentState, currentState | mayHaveWaitingLockFlag, std::memory_order_relaxed))
				{
					continue;
				}
				currentState |= mayHaveWaitingLockFlag;
			}

			// Wait if the state has not changed. Either way, loop back and try to acquire the lock after trying to wait.
			ParkingLot::Wait(&state, [this, currentState] { return state.load(std::memory_order_relaxed) == currentState; }, nullptr);
			currentState = state.load(std::memory_order_relaxed);
		}
	}

	void CriticalSection::Leave()
	{
		u32 currentState = state.load(std::memory_order_relaxed);
		UBA_ASSERT(currentState & lockCountMask);
		UBA_ASSERT(threadId.load(std::memory_order_relaxed) == GetCurrentThreadIdU32());

		if ((currentState & lockCountMask) == (1 << lockCountShift))
		{
			// Remove the association with this thread before unlocking.
			threadId.store(0, std::memory_order_relaxed);

			// Unlock immediately to allow other threads to acquire the lock while this thread looks for a thread to wake.
			const u32 lastState = state.fetch_sub(1 << lockCountShift, std::memory_order_release);

			// Wake one exclusive waiter if there are waiting threads.
			if (lastState & mayHaveWaitingLockFlag)
			{
				WakeWaitingThread();
			}
		}
		else
		{
			// This is recursively locked. Decrement the lock count.
			state.fetch_sub(1 << lockCountShift, std::memory_order_relaxed);
		}
	}

	void CriticalSection::WakeWaitingThread()
	{
		ParkingLot::WakeOne(&state, [this](ParkingLot::WakeState wakeState) -> u64
		{
			if (!wakeState.hasWaitingThreads)
			{
				state.fetch_and(~mayHaveWaitingLockFlag, std::memory_order_relaxed);
			}
			return 0;
		});
	}

	inline const void* ReaderWriterLock::GetLockAddress() const
	{
		return &state;
	}

	inline const void* ReaderWriterLock::GetReadLockAddress() const
	{
		// Read locks need a distinct address from exclusive locks to allow threads waiting for exclusive ownership
		// to be woken up without waking any threads waiting for read ownership.
		return (const u8*)&state + 1;
	}

	UBA_NOINLINE void ReaderWriterLock::EnterSlow()
	{
		constexpr u32 spinLimit = 40;
		u32 spinCount = 0;
		for (u32 currentState = state.load(std::memory_order_relaxed);;)
		{
			// Try to acquire the lock if it was unlocked, even if there are waiting threads.
			// Acquiring the lock despite the waiting threads means that this lock is not FIFO and thus not fair.
			if (!(currentState & (isLockedFlag | readLockCountMask)))
			{
				if (state.compare_exchange_weak(currentState, currentState | isLockedFlag, std::memory_order_acquire, std::memory_order_relaxed))
				{
					return;
				}
				continue;
			}

			// Spin up to the spin limit while there are no waiting threads.
			if (!(currentState & mayHaveWaitingLockFlag) && spinCount < spinLimit)
			{
				YieldInSpinWait();
				++spinCount;
				currentState = state.load(std::memory_order_relaxed);
				continue;
			}

			// Store that there are waiting threads. Restart if the state has changed since it was loaded.
			if (!(currentState & mayHaveWaitingLockFlag))
			{
				if (!state.compare_exchange_weak(currentState, currentState | mayHaveWaitingLockFlag, std::memory_order_relaxed))
				{
					continue;
				}
			}

			// Wait if the state has not changed. Either way, loop back and try to acquire the lock after trying to wait.
			ParkingLot::Wait(GetLockAddress(), [this]
			{
				const u32 newState = state.load(std::memory_order_relaxed);
				return (newState & (isLockedFlag | readLockCountMask)) && (newState & mayHaveWaitingLockFlag);
			}, nullptr);
			currentState = state.load(std::memory_order_relaxed);
		}
	}

	UBA_NOINLINE void ReaderWriterLock::EnterReadSlow() const
	{
		constexpr u32 spinLimit = 40;
		u32 spinCount = 0;
		for (u32 currentState = state.load(std::memory_order_relaxed);;)
		{
			// Try to acquire the lock if it is unlocked and there are no waiting threads.
			if (!(currentState & (isLockedFlag | mayHaveWaitingLockFlag)))
			{
				if (state.compare_exchange_weak(currentState, currentState + (1 << readLockCountShift), std::memory_order_acquire, std::memory_order_relaxed))
				{
					return;
				}
				continue;
			}

			// Spin up to the spin limit while there are no waiting threads.
			if (!(currentState & mayHaveWaitingLockFlag) && spinCount < spinLimit)
			{
				YieldInSpinWait();
				++spinCount;
				currentState = state.load(std::memory_order_relaxed);
				continue;
			}

			// Store that there are waiting threads. Restart if the state has changed since it was loaded.
			if (!(currentState & mayHaveWaitingReadLockFlag))
			{
				if (!state.compare_exchange_weak(currentState, currentState | mayHaveWaitingReadLockFlag, std::memory_order_relaxed))
				{
					continue;
				}
				currentState |= mayHaveWaitingReadLockFlag;
			}

			// Wait if the state has not changed. Either way, loop back and try to acquire the lock after trying to wait.
			ParkingLot::Wait(GetReadLockAddress(), [this, currentState]
			{
				return state.load(std::memory_order_relaxed) == currentState;
			}, nullptr);
			currentState = state.load(std::memory_order_relaxed);
		}
	}

	// Linux GetTime() is CLOCK_REALTIME; a wall clock step must not shorten or extend a timed wait
	static u64 GetMonotonicMs()
	{
		#if PLATFORM_LINUX
		timespec ts;
		clock_gettime(CLOCK_MONOTONIC, &ts);
		return u64(ts.tv_sec) * 1'000 + u64(ts.tv_nsec) / 1'000'000;
		#else
		return TimeToMs(GetTime());
		#endif
	}

	UBA_NOINLINE bool ReaderWriterLock::TryEnterReadSlow(u32 timeoutMs) const
	{
		const u64 endTime = GetMonotonicMs() + timeoutMs;
		for (u32 currentState = state.load(std::memory_order_relaxed);;)
		{
			// Try to acquire the lock if it is unlocked and there are no waiting threads.
			if (!(currentState & (isLockedFlag | mayHaveWaitingLockFlag)))
			{
				if (state.compare_exchange_weak(currentState, currentState + (1 << readLockCountShift), std::memory_order_acquire, std::memory_order_relaxed))
				{
					return true;
				}
				continue;
			}

			const u64 now = GetMonotonicMs();
			if (now >= endTime)
			{
				return false; // A mayHaveWaitingReadLockFlag left behind only costs the next Leave an empty wake
			}

			// Store that there are waiting threads. Restart if the state has changed since it was loaded.
			if (!(currentState & mayHaveWaitingReadLockFlag))
			{
				if (!state.compare_exchange_weak(currentState, currentState | mayHaveWaitingReadLockFlag, std::memory_order_relaxed))
				{
					continue;
				}
				currentState |= mayHaveWaitingReadLockFlag;
			}

			// Wait if the state has not changed. Either way, loop back and try to acquire the lock after trying to wait.
			ParkingLot::WaitFor(GetReadLockAddress(), [this, currentState]
			{
				return state.load(std::memory_order_relaxed) == currentState;
			}, nullptr, u32(endTime - now));
			currentState = state.load(std::memory_order_relaxed);
		}
	}

	UBA_NOINLINE void ReaderWriterLock::WakeWaitingThread() const
	{
		ParkingLot::WakeOne(GetLockAddress(), [this](ParkingLot::WakeState wakeState) -> u64
		{
			if (!wakeState.didWake)
			{
				// Keep the flag until no thread wakes, otherwise read locks may win before
				// an exclusive lock has a chance.
				state.fetch_and(~mayHaveWaitingLockFlag, std::memory_order_relaxed);
			}
			return 0;
		});
	}

	UBA_NOINLINE void ReaderWriterLock::WakeWaitingThreads(u32 lastState)
	{
		if (lastState & mayHaveWaitingLockFlag)
		{
			// Wake one thread that is waiting to acquire an exclusive lock.
			bool didWake = false;
			ParkingLot::WakeOne(GetLockAddress(), [this, &didWake](ParkingLot::WakeState wakeState) -> u64
			{
				if (!wakeState.didWake)
				{
					// Keep the flag until no thread wakes, otherwise read locks may win before
					// an exclusive lock has a chance.
					state.fetch_and(~mayHaveWaitingLockFlag, std::memory_order_relaxed);
				}
				didWake = wakeState.didWake;
				return 0;
			});
			if (didWake)
			{
				return;
			}

			// Reload the state if there were no read waiters because new
			// ones may have registered themselves since lastState was read.
			if (!(lastState & mayHaveWaitingReadLockFlag))
			{
				lastState = state.load(std::memory_order_relaxed);
			}
		}

		if (lastState & mayHaveWaitingReadLockFlag)
		{
			// Wake every thread that is waiting to acquire a read lock.
			// The awoken threads might race against other exclusive locks.
			if (state.fetch_and(~mayHaveWaitingReadLockFlag, std::memory_order_relaxed) & mayHaveWaitingReadLockFlag)
			{
				ParkingLot::WakeAll(GetReadLockAddress());
			}
		}
	}

	#if UBA_TRACK_CONTENTION

	List<ContentionTracker>& GetContentionTrackerList()
	{
		static List<ContentionTracker> trackers;
		return trackers;
	}


	ContentionTracker& GetContentionTracker(const char* file, u64 line)
	{
		static Futex rwl;
		ScopedFutex l(rwl);
		ContentionTracker& ct = GetContentionTrackerList().emplace_back();
		ct.file = file;
		ct.line = line;
		return ct;
	}
	#endif
}
