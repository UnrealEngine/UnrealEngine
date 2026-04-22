// Copyright Epic Games, Inc. All Rights Reserved.

#if !PLATFORM_WINDOWS

namespace uba
{
	u64 GetMonoticTimeNs();

	template<typename Timespec>
	inline u64 ToNanoSeconds(const Timespec& ts)
	{
		return u64(ts.tv_sec)*1'000'000'000 + ts.tv_nsec;
	}

	template<typename Timespec>
	inline Timespec ToTimeSpecFromNano(u64 nanoSeconds)
	{
		Timespec ts;
		ts.tv_sec = nanoSeconds / 1'000'000'000;
		ts.tv_nsec = nanoSeconds % 1'000'000'000;
		return ts;
	}

	struct EventPThread : EventHeader
	{
		EventPThread() = default;
		~EventPThread() { Destroy(); }

		bool Create(EventResetType rt, bool shared = false)
		{
			static_assert(Atomic<u32>::is_always_lock_free, "atomic<T> not lock free, can't work in shared mem");
			static_assert(Atomic<TriggerType>::is_always_lock_free, "atomic<T> not lock free, can't work in shared mem");
			static_assert(Atomic<bool>::is_always_lock_free, "atomic<T> not lock free, can't work in shared mem");

			UBA_ASSERTF(!m_initialized, "Can't create already created Event");
			m_resetType.value = rt;
			m_shared = shared;

			pthread_mutexattr_t attrmutex;
			if (pthread_mutexattr_init(&attrmutex) != 0)
			{
				UBA_ASSERTF(false, "pthread_mutexattr_init failed");
				return false;
			}

			if (shared)
			{
				if (pthread_mutexattr_setpshared(&attrmutex, PTHREAD_PROCESS_SHARED) != 0)
				{
					UBA_ASSERTF(false, "pthread_mutexattr_setpshared failed");
					return false;
				}
				#if PLATFORM_LINUX
				if (pthread_mutexattr_setrobust(&attrmutex, PTHREAD_MUTEX_ROBUST) != 0)
				{
					UBA_ASSERTF(false, "pthread_mutexattr_setrobust failed");
					return false;
				}
				#endif
			}

			if (pthread_mutex_init(&m_mutex, &attrmutex) != 0)
			{
				UBA_ASSERTF(false, "pthread_mutex_init failed");
				return false;
			}
			pthread_mutexattr_destroy(&attrmutex);

			pthread_condattr_t attrcond;
			if (pthread_condattr_init(&attrcond) != 0)
			{
				UBA_ASSERTF(false, "pthread_condattr_init failed");
				return false;
			}

			#if PLATFORM_LINUX
			if (pthread_condattr_setclock(&attrcond, CLOCK_MONOTONIC) != 0)
			{
				UBA_ASSERTF(false, "pthread_condattr_setclock failed");
				return false;
			}
			#endif

			if (shared)
			{
				if (pthread_condattr_setpshared(&attrcond, PTHREAD_PROCESS_SHARED) != 0)
				{
					UBA_ASSERTF(false, "pthread_condattr_setpshared failed");
					return false;
				}
			}

			if (pthread_cond_init(&m_condition, &attrcond) != 0)
			{
				UBA_ASSERTF(false, "pthread_cond_init failed");
				pthread_mutex_destroy(&m_mutex);
				return false;
			}
			pthread_condattr_destroy(&attrcond);

			m_triggered = TriggerType_None;
			m_initialized = true;
			return true;
		}

		void Destroy()
		{
			if (!m_initialized)
				return;

			LockEventMutex();
			m_resetType.value = EventResetType_Manual;
			UnlockEventMutex();
			Set();

			LockEventMutex();
			m_initialized = false;

			if (m_shared)
			{
				// Bound the wait for in-flight waiters to exit pthread_cond_wait. For
				// process-shared events m_waitingThreads lives in shared memory and the
				// peer process may have been SIGKILL'd while inside cond_wait — in that
				// case the counter will never drop to 0 and a naive spin loop hangs.
				const int kMaxSpinMs = 100;
				for (int elapsedMs = 0; m_waitingThreads && elapsedMs < kMaxSpinMs; ++elapsedMs)
				{
					UnlockEventMutex();
					struct timespec ts = { 0, 1'000'000 }; // 1ms
					nanosleep(&ts, nullptr);
					LockEventMutex();
				}

				// If a waiter is still registered (cross-process peer SIGKILL'd inside
				// pthread_cond_wait), pthread_cond_destroy would also hang — glibc waits
				// on the condvar's internal wrefs futex which the dead process can never
				// decrement. Skip the pthread destroys and zero the state so the next
				// Create() reinitializes cleanly. Kernel-side resources are released
				// when the shared memory is unmapped.
				if (m_waitingThreads)
				{
					UnlockEventMutex();
					memset(&m_condition, 0, sizeof(m_condition));
					memset(&m_mutex, 0, sizeof(m_mutex));
					m_waitingThreads = 0;
					return;
				}
			}
			else
			{
				// Local event: all waiters are threads in this process. They can still
				// decrement m_waitingThreads, so spin until they drain. A non-zero count
				// here indicates a caller bug (destroying an event with a live waiter) —
				// don't zero the memory, a live thread is still blocked on the kernel
				// futex that references m_mutex/m_condition.
				while (m_waitingThreads)
				{
					UnlockEventMutex();
					LockEventMutex();
				}
			}

			pthread_cond_destroy(&m_condition);
			UnlockEventMutex();
			pthread_mutex_destroy(&m_mutex);
		}

		void Set()
		{
			if (!m_initialized)
				return;
			LockEventMutex();

			if (m_resetType.value == EventResetType_Manual)
			{
				m_triggered = TriggerType_All;
				if (pthread_cond_broadcast(&m_condition) != 0)
					UBA_ASSERTF(false, "pthread_cond_broadcast failed");
			}
			else
			{
				m_triggered = TriggerType_One;
				if (pthread_cond_signal(&m_condition) != 0)  // may release multiple threads anyhow!
					UBA_ASSERTF(false, "pthread_cond_signal failed");
			}

			UnlockEventMutex();
		}

		void Reset()
		{
			if (!m_initialized)
				return;
			LockEventMutex();
			m_triggered = TriggerType_None;
			UnlockEventMutex();
		}

		bool IsCreated()
		{
			return m_initialized;
		}

		bool IsSet(u32 timeoutMs = ~0u)
		{
			if (!m_initialized)
				return false;

			u64 startTimeNs = 0;

			// We need to know the start time if we're going to do a timed wait.
			if ((timeoutMs > 0) && (timeoutMs != ~0u))  // not polling and not infinite wait.
				startTimeNs = GetMonoticTimeNs();

			u64 timeoutNs = u64(timeoutMs) * 1'000'000;

			#if UBA_TEST_WAIT_QUALITY
			u32 loop = 0;
			bool timedOut = false;
			u64 initialStartTimeNs = startTimeNs;
			u64 initialTimeoutNs = timeoutNs;
			auto qg = MakeGuard([&]()
				{
					if (startTimeNs && timedOut)
					{
						u64 overtimeNs = GetMonoticTimeNs() - initialStartTimeNs - initialTimeoutNs;
						printf("Loops: %u TimeOut: %ums Over-wait: %lluus\n", loop, timeoutMs, overtimeNs/1000);
					}
				});
			#endif

			LockEventMutex();
			auto unlock = MakeGuard([this]() { UnlockEventMutex(); });

			// loop in case we fall through the Condition signal but someone else claims the event.
			do
			{
				if (m_triggered == TriggerType_One)
				{
					m_triggered = TriggerType_None;
					return true;
				}

				if (m_triggered == TriggerType_All)
				{
					return true;
				}

				// No event signalled yet.
				if (timeoutNs != 0)  // not just polling, wait on the condition variable.
				{
					++m_waitingThreads;
					if (timeoutMs == ~0u) // infinite wait?
					{
						if (pthread_cond_wait(&m_condition, &m_mutex) != 0)  // unlocks Mutex while blocking...
							UBA_ASSERTF(false, "pthread_cond_wait failed");
					}
					else  // timed wait.
					{
						#if PLATFORM_MAC
						auto timeout = ToTimeSpecFromNano<timespec>(timeoutNs);
						int rc = pthread_cond_timedwait_relative_np(&m_condition, &m_mutex, &timeout); // unlocks Mutex while blocking...
						UBA_ASSERTF((rc == 0) || (rc == ETIMEDOUT), "pthread_cond_timedwait_relative_np failed"); (void)rc;
						#else
						auto timeout = ToTimeSpecFromNano<timespec>(startTimeNs + timeoutNs);
						int rc = pthread_cond_timedwait(&m_condition, &m_mutex, &timeout); // unlocks Mutex while blocking...
						UBA_ASSERTF((rc == 0) || (rc == ETIMEDOUT), "pthread_cond_timedwait failed"); (void)rc;
						#endif
						#if UBA_TEST_WAIT_QUALITY
						++loop;
						#endif

						u64 nowNs = GetMonoticTimeNs();
						u64 diffNs = nowNs - startTimeNs;

						timeoutNs = diffNs >= timeoutNs ? 0 : (timeoutNs - diffNs);
						startTimeNs = nowNs;
					}
					--m_waitingThreads;
					UBA_ASSERTF(m_waitingThreads >= 0, "m_waitingThreads less than 0");
				}

			} while (timeoutNs != 0);

			#if UBA_TEST_WAIT_QUALITY
			timedOut = true;
			#endif
			return false;
		}

	private:
		enum TriggerType : u8 { TriggerType_None, TriggerType_One, TriggerType_All };

		Atomic<bool> m_initialized;
		Atomic<TriggerType> m_triggered;
		bool m_shared = false;
		// 1 byte of padding here (m_waitingThreads is u32-aligned)
		Atomic<u32> m_waitingThreads;
		pthread_mutex_t m_mutex;
		pthread_cond_t m_condition;

		void LockEventMutex()
		{
			int res = pthread_mutex_lock(&m_mutex);(void)res;
			UBA_ASSERTF(res == 0, "pthread_mutex_lock failed (error code %i)", res);
		}

		void UnlockEventMutex()
		{
			int res = pthread_mutex_unlock(&m_mutex);
			UBA_ASSERTF(res == 0, "pthread_mutex_unlock failed (error code %i)", res);
		}
	};
}

#endif