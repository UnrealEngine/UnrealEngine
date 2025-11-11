// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaDefinitions.h"

#if UBA_USE_NATIVE_MAC_SEMAPHORES

#include <dispatch/dispatch.h>

namespace uba
{
	class EventDispatchSemaphore
	{
	public:
		~EventDispatchSemaphore()
		{
			Destroy();
		}

		bool Create(bool manualReset, bool shared = false)
		{
			UBA_ASSERT(!shared);
			UBA_ASSERT(!m_sem);

			m_sem = dispatch_semaphore_create(0);
			UBA_ASSERT(m_sem);
			if (!m_sem)
				return false;

			m_manualReset.store(manualReset, std::memory_order_relaxed);
			m_signaled.store(false, std::memory_order_relaxed);
			return true;
		}

		void Destroy()
		{
			if (!m_sem)
				return;

			// Normalize state
			m_signaled.store(false, std::memory_order_relaxed);

			// Drain any surplus count to 0 so we don't leak resources conceptually
			while (dispatch_semaphore_wait(m_sem, DISPATCH_TIME_NOW) == 0)
			{
				// drain
			}

			// Release semaphore
			dispatch_release(m_sem);

			m_sem = 0;
		}

		void Reset()
		{
			// Clear signaled state (manual reset) and drain surplus tokens (both modes)
			m_signaled.store(false, std::memory_order_release);

			// Bring the underlying semaphore count back to 0
			while (dispatch_semaphore_wait(m_sem, DISPATCH_TIME_NOW) == 0)
			{
				// drain
			}
		}

		bool IsCreated()
		{
			return m_sem != 0;
		}

		void Set()
		{
			if (m_manualReset.load(std::memory_order_acquire))
			{
				m_signaled.store(true, std::memory_order_release);
				while (dispatch_semaphore_signal(m_sem) == 0)
				{
				}
			}
			else
			{
				dispatch_semaphore_signal(m_sem);
			}
		}

		bool IsSet(u32 timeoutMs = ~0u)
		{
			if (m_manualReset.load(std::memory_order_acquire) && m_signaled.load(std::memory_order_acquire))
				return true;

			// Compute dispatch timeout
			dispatch_time_t when;
			if (timeoutMs == ~0u)
				when = DISPATCH_TIME_FOREVER;
			else
				when = dispatch_time(DISPATCH_TIME_NOW,  u64(timeoutMs) * 1000000ull);

			// Wait on the semaphore
			long res = dispatch_semaphore_wait(m_sem, when);
			if (res != 0)
				return false;
			return true;
		}

		bool GetManualReset()
		{
			return m_manualReset.load(std::memory_order_acquire);
		}

		void ResetManualReset(bool mr)
		{
			bool cur = m_manualReset.load(std::memory_order_acquire);
			if (mr == cur)
				return;

			if (mr)
			{
				m_manualReset.store(true, std::memory_order_release);
				m_signaled.store(false, std::memory_order_release);
				while (dispatch_semaphore_wait(m_sem, DISPATCH_TIME_NOW) == 0)
				{
					// drain
				}
			}
			else
			{
				bool wasSignaled = m_signaled.exchange(false, std::memory_order_acq_rel);

				while (dispatch_semaphore_wait(m_sem, DISPATCH_TIME_NOW) == 0) { /* drain */ }
				if (wasSignaled)
					dispatch_semaphore_signal(m_sem);

				m_manualReset.store(false, std::memory_order_release);
			}
		}
	
		EventDispatchSemaphore* next = nullptr;

		dispatch_semaphore_t m_sem = 0;
		Atomic<bool> m_signaled = false;
		Atomic<bool> m_manualReset = false;
	};
}

#endif
