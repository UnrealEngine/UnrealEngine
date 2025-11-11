// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaDefinitions.h"

#if UBA_USE_NATIVE_MAC_SEMAPHORES

#include <dispatch/dispatch.h>

namespace uba
{
	class EventDispatchSemaphore
	{
	public:
		EventDispatchSemaphore()
		{
		}

		EventDispatchSemaphore(EventResetType resetType)
		{
			Create(resetType);
		}

		~EventDispatchSemaphore()
		{
			Destroy();
		}

		void Create(EventResetType resetType)
		{
			m_waiters = 0;
			m_setLatch = 0;
			//m_autoCredit = 0; // Union
			m_resetType = resetType;
			m_gate = dispatch_semaphore_create(0);
		}

		void Destroy()
		{
			if (m_gate)
			{
				//dispatch_release(m_gate);
				m_gate = 0;
			}
		}

		bool IsSet(u64 timeoutMs = ~0u)
		{
			if (m_resetType == EventResetType_Auto)
			{
				if (m_autoCredit.exchange(0, std::memory_order_acq_rel) == 1) // Fast-path: consume pending credit if present.
					return true;

				m_waiters.fetch_add(1, std::memory_order_acq_rel); // Register as a waiter.

				if (m_autoCredit.exchange(0, std::memory_order_acq_rel) == 1) // Re-check after registration to close the set-during-entry race.
				{
					m_waiters.fetch_sub(1, std::memory_order_acq_rel);
					return true;
				}

				bool res = WaitDispatch(m_gate, timeoutMs);
				m_waiters.fetch_sub(1, std::memory_order_acq_rel); // We were either signaled or timed out. Adjust waiter count.
				return res;
			}
			else // ManualReset
			{
				if (m_setLatch.load(std::memory_order_acquire)) // Fast-path: already latched open.
					return true;

				m_waiters.fetch_add(1, std::memory_order_acq_rel); // Register as a waiter first…

				if (m_setLatch.load(std::memory_order_acquire)) // …then re-check latch to avoid missing a concurrent Set().
				{
					m_waiters.fetch_sub(1, std::memory_order_acq_rel);
					return true;
				}

				bool res = WaitDispatch(m_gate, timeoutMs); // Block. On success, Set() will have drained waiters for us.

				if (!res) // Timed out or error: remove our registration.
					m_waiters.fetch_sub(1, std::memory_order_acq_rel); 

				return res;
			}
		}

		// Set the event:
		//  - AutoReset: deliver exactly one credit (wake one waiter or latch for next).
		//  - ManualReset: latch open and wake all currently registered waiters exactly once.
		void Set()
		{
			if (m_resetType == EventResetType_Auto)
			{
				// First, try to create a pending credit if none exists.
				int expected = 0;
				if (m_autoCredit.compare_exchange_strong(expected, 1, std::memory_order_acq_rel, std::memory_order_acquire))
				{
					if (m_waiters.load(std::memory_order_acquire) > 0) // If waiters exist, transfer the credit to exactly one waiter now.
					{
						m_autoCredit.store(0, std::memory_order_release); // Move credit to the queue; ensure no double-credit remains.
						dispatch_semaphore_signal(m_gate);
					}
				}
				// If a credit already existed, collapse extra Set() calls (no-op).
			}
			else
			{
				// ManualReset: latch and wake all currently registered waiters.
				int was = m_setLatch.exchange(1, std::memory_order_acq_rel);

				if (was == 1) // already set
					return;

				// Snapshot and drain current waiters exactly once.
				int n = m_waiters.exchange(0, std::memory_order_acq_rel);
				for (int i = 0; i < n; ++i)
					dispatch_semaphore_signal(m_gate);
			}
		}

		void Reset()
		{
			UBA_ASSERT(m_waiters.load() == 0);
			m_setLatch.store(0, std::memory_order_release);
			//m_autoCredit.store(0, std::memory_order_release); // union
		}

		EventResetType GetResetType()
		{
			return m_resetType;
		}

		EventDispatchSemaphore* next = nullptr;
	
	private:

		static bool WaitDispatch(dispatch_semaphore_t sem, u64 timeoutMs)
		{
			if (timeoutMs == ~0u)
				timeoutMs = 24llu * 60 * 60 * 1000; // 24 hours (FOREVER can cause sigill)
			u64 timeoutNs = timeoutMs * 1'000'000ull;
			dispatch_time_t t = dispatch_time(DISPATCH_TIME_NOW, timeoutNs);
			return dispatch_semaphore_wait(sem, t) == 0;
		}

		EventResetType m_resetType;
		dispatch_semaphore_t m_gate = 0;
		Atomic<int> m_waiters;    // >= 0
		union
		{
			Atomic<int> m_setLatch;   // 0/1
			Atomic<int> m_autoCredit; // 0/1
		};
	};
}

#endif
