// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "AutoRTFM.h"

#if UE_AUTORTFM
#include "CoreGlobals.h"
#include "Async/TransactionallySafeMutexPool.h"
#include "Misc/AssertionMacros.h"
#include "Misc/GeneratedTypeName.h"

#include <atomic>
#endif

namespace UE
{

#if UE_AUTORTFM

// A transactionally safe mutex that works in the following novel ways:
// - In the open (non-transactional):
//   - Take the lock like before. Simple!
//   - Free the lock like before too.
// - In the closed (transactional):
//   - Unlock() decrements `TransactionalLockCount`.
//     If the nest has no handlers yet, this thread held the mutex before the transaction.
//     Unlock() then registers an on-commit handler for the deferred unlock, unless a lock rebalances it.
//     It also registers an on-abort handler that clears ownership.
//   - During locking we query `TransactionalLockCount`:
//     * -1 means the transaction performed an Unlock() before the lock, so the underlying mutex 
//       must have been locked prior to the start of the transaction. `TransactionalLockCount` is
//       incremented to 0, and a lock is emulated (i.e. TryLock() will return `true` without
//       touching the underlying mutex).
//     * 0 means the underlying mutex will be locked if it hasn't been already (tracked by 
//       `bTransactionallyLocked`). Once the underlying mutex is locked, it remains locked for the
//       entire duration of the transaction. This is done as a transactional abort will likely undo
//       the writes to memory that is guarded by the mutex, so the lock needs be held until the
//       transaction is either fully committed or aborted. When the underlying mutex is locked an
//       on-abort handler and on-commit handler are registered to unlock the underlying mutex if
//       necessary.
//
// Thus with this approach we will hold this lock for the *entirety* of the transactional nest should
// we take the lock during the transaction, thus preventing non-transactional code from seeing any
// modifications we should make.
//
// OwnerNestId identifies the nest holding the underlying mutex.
// Other nests acquire the mutex and hold it until they end.
//
// Prefer TUniqueLock or TDynamicUniqueLock as the lock type for this mutex.
struct FTransactionallySafeMutex final
{
	FTransactionallySafeMutex() : State(UE::Private::TransactionallySafeMutexPool::New<FState>())
	{
	}

	// Construct in a locked state.
	inline explicit FTransactionallySafeMutex(UE::FAcquireLock Tag) : State(UE::Private::TransactionallySafeMutexPool::New<FState>(Tag))
	{
	}

	~FTransactionallySafeMutex()
	{
		// Normally, State should never be null, but test "Locked Mutex In Destructed Object" expects
		// that we can memzero a mutex safely. This doesn't crash, but leaks the mutex's State pointer.
		if (State)
		{
			State->ReleaseOnCommit();
			State = nullptr;
		}
	}

	void Lock()
	{
		if (AutoRTFM::IsClosed())
		{
			LockTransactionally<EAllowRetry::Yes>();
		}
		else if (AutoRTFM::IsCommittingOrAborting())
		{
			LockTransactionally<EAllowRetry::No>();
		}
		else if (AutoRTFM::IsTransactional())
		{
			InTheClosed<&FTransactionallySafeMutex::LockTransactionally<EAllowRetry::No>>();
		}
		else
		{
			// Non-transactional path. Call Lock() on the mutex directly.
			State->MutexLock();
		}
	}

	[[nodiscard]] inline bool TryLock()
	{
		if (AutoRTFM::IsClosed() || AutoRTFM::IsCommittingOrAborting())
		{
			return TryLockTransactionally();
		}
		else if (AutoRTFM::IsTransactional())
		{
			return InTheClosed<&FTransactionallySafeMutex::TryLockTransactionally>();
		}
		else
		{
			// Non-transactional path. Call TryLock() on the mutex directly.
			return State->Mutex.TryLock();
		}
	}

	void Unlock()
	{
		if (AutoRTFM::IsClosed() || AutoRTFM::IsCommittingOrAborting())
		{
			UnlockTransactionally();
		}
		else if (AutoRTFM::IsTransactional())
		{
			InTheClosed<&FTransactionallySafeMutex::UnlockTransactionally>();
		}
		else
		{
			State->MutexUnlock();
		}
	}

	/** 
	 * This method may give surprising results and should be used with caution!
	 * 
	 * - You cannot safely use this function to determine whether Lock() will block.
	 *   You may be in race with another thread which is also trying to lock the mutex.
	 * 
	 * - If a Mutex is locked by the AutoRTFM thread, it will not fully release the mutex
	 *   until the transaction fully succeeds or rolls back. Because of this, IsLocked may
	 *   return true even after the mutex has been fully unlocked.
	 */
	[[nodiscard]] bool IsLocked() const
	{
		return State->MutexIsLocked();
	}

private:
	UE_NONCOPYABLE(FTransactionallySafeMutex)

	// Runs the given member function in the closed, so that its writes to `*State` are instrumented
	// and rolled back on abort. Used when we are transactional but currently running in the open.
	template <bool (FTransactionallySafeMutex::*Functor)()>
	bool InTheClosed()
	{
		bool Result = false;
		AutoRTFM::ETransactionStatus Status = AutoRTFM::Close([this, &Result]
		{
			Result = (this->*Functor)();
		});
		check(Status == AutoRTFM::ETransactionStatus::Executing);
		return Result;
	}

	bool TryLockTransactionally()
	{
		check(AutoRTFM::IsClosed() || AutoRTFM::IsCommittingOrAborting());

		if (!State->IsOwnedByCurrentThread())
		{
			// Acquire the underlying mutex before changing transaction state.
			if (!State->MutexTryLock<FState::ETrySpin::No>())
			{
				return false;
			}
			ensure(State->TransactionalLockCount == 0 && !State->bTransactionallyLocked);
			State->TransactionalLockCount++;
			SetTransactionallyLockedAndRegisterHandlers();
			return true;
		}

		ensure(State->TransactionalLockCount >= -1 && State->TransactionalLockCount <= 1);

		if (State->TransactionalLockCount > 0)
		{
			return false; // Attempting double-lock within transaction.
		}

		if (State->bTransactionallyLocked)
		{
			// Underlying mutex has already been locked for the duration of the transaction.
			State->TransactionalLockCount++;
			return true;
		}

		if (State->TransactionalLockCount < 0)
		{
			// The mutex was locked before the transaction and unlocked inside the transaction.
			// As unlock is deferred, bump the lock counter and return true to emulate the lock.
			State->TransactionalLockCount++;
			return true;
		}

		// Attempt to lock the underlying mutex.
		if (!State->MutexTryLock<FState::ETrySpin::No>())
		{
			return false;
		}

		// First time the mutex has been locked during the transaction.
		// Increment the lock count, mark the transactionally locked flag and register 
		// on-commit and on-abort handlers.
		State->TransactionalLockCount++;
		SetTransactionallyLockedAndRegisterHandlers();
		return true;
	};

	// A caller's Lock() in the closed may retry the transaction nest, including inside a
	// caller-authored Close() from the open. Internal Close() for open re-entry and
	// commit/abort handlers must block instead.
	enum class EAllowRetry : bool
	{
		Yes = true,
		No = false,
	};

	template <EAllowRetry AllowRetry>
	bool LockTransactionally()
	{
		check(AutoRTFM::IsClosed() || AutoRTFM::IsCommittingOrAborting());

		if (!State->IsOwnedByCurrentThread())
		{
			// A closed Lock() retries after a short spin to avoid deadlocks with other held mutexes.
			// Close() from open code and handlers cannot retry their caller, so they wait.
			// Change transaction state only after acquiring the mutex.
			if constexpr (AllowRetry == EAllowRetry::Yes)
			{
				if (UNLIKELY(!State->MutexTryLock<FState::ETrySpin::Yes>()))
				{
					check(AutoRTFM::IsClosed());
					AutoRTFM::OnRetry([]
					{
						UE_LOGF(LogCore, Display, "`%ls` is locked which is causing Verse to abort and retry to prevent deadlocks.", GetGeneratedTypeName<FTransactionallySafeMutex>());
					});
					AutoRTFM::CascadingRetryTransaction();
				}
			}
			else
			{
				State->MutexLock();
			}
			ensure(State->TransactionalLockCount == 0 && !State->bTransactionallyLocked);
			State->TransactionalLockCount++;
			SetTransactionallyLockedAndRegisterHandlers();
			return true;
		}

		ensure(State->TransactionalLockCount >= -1 && State->TransactionalLockCount <= 0);

		State->TransactionalLockCount++;

		if (State->bTransactionallyLocked)
		{
			// Underlying mutex has already been locked for the duration of the transaction.
			return true;
		}

		if (State->TransactionalLockCount == 0)
		{
			// The mutex was locked before the transaction and unlocked inside the transaction.
			return true;
		}

		// First time the mutex has been locked during the transaction.
		if constexpr (AllowRetry == EAllowRetry::Yes)
		{
			if (UNLIKELY(!State->MutexTryLock<FState::ETrySpin::Yes>()))
			{
				// Undo our transactional lock bump before retrying the entire nest.
				State->TransactionalLockCount--;
				check(AutoRTFM::IsClosed());
				AutoRTFM::OnRetry([]
				{
					UE_LOGF(LogCore, Display, "`%ls` is locked which is causing Verse to abort and retry to prevent deadlocks.", GetGeneratedTypeName<FTransactionallySafeMutex>());
				});
				AutoRTFM::CascadingRetryTransaction();
			}
		}
		else
		{
			// Internal Close() for open re-entry and commit/abort handlers block here;
			// a caller-authored Close() uses the closed Lock() path above.
			State->MutexLock();
		}

		// Mark the transactionally locked flag and register on-commit and on-abort handlers.
		SetTransactionallyLockedAndRegisterHandlers();
		return true;
	}

	// Releases the mutex in a transactionally-safe way. Assumes we are either in the closed or
	// are mid-commit/mid-abort.
	bool UnlockTransactionally()
	{
		check(AutoRTFM::IsClosed() || AutoRTFM::IsCommittingOrAborting());

#if DO_GUARD_SLOW
		// Diagnostic only: reading the owner costs a nest ID lookup on every Unlock().
		if (State->IsOwnedByAnotherThread())
		{
			ensureMsgf(false, TEXT("Unlock() within a transaction of a mutex that another thread's transaction holds"));
			return true;
		}
#endif

		ensure(State->TransactionalLockCount >= 0 && State->TransactionalLockCount <= 1);

		State->TransactionalLockCount--;

		// No handlers yet means this nest has not locked the mutex, so this thread held it before the transaction.
		if (!State->bRegisteredCommitHandler)
		{
			RegisterHeldBeforeTransactionHandlers();
		}
		return true;
	}

	// Registers handlers when Unlock() is the nest's first use of a mutex this thread held before the transaction.
	// The on-commit handler performs the deferred unlock unless a lock rebalances it.
	// The on-abort handler clears ownership, and the thread keeps the mutex.
	void RegisterHeldBeforeTransactionHandlers()
	{
		RegisterCommitHandler();

		// We use a helper class to ensure that the state is still alive when OnAbort runs.
		// An earlier abort handler may have unlocked the mutex, letting another nest take ownership.
		UE_AUTORTFM_ONABORT(State = FCaptureWithReference(this->State))
		{
			State->ClearOwnershipIfOwned();
		};
	}

	// Called when the underlying mutex is locked for the first time within a transaction nest.
	// Sets the bTransactionallyLocked flag, calls MaybeRegisterCommitHandler() and registers an
	// on-abort handler to unlock the underlying mutex.
	void SetTransactionallyLockedAndRegisterHandlers()
	{
		ensure(!State->bTransactionallyLocked);
		State->bTransactionallyLocked = true;

		MaybeRegisterCommitHandler();

		// We use a helper class to ensure that the state is still alive when OnAbort runs.
		UE_AUTORTFM_ONABORT(State = FCaptureWithReference(this->State))
		{
			// Clear transaction state before another thread acquires the mutex.
			State->ResetTransactionState();
			State->MutexUnlock();
		};
	}
	
	// Registers the on-commit handler unless this transaction nest has already registered it.
	void MaybeRegisterCommitHandler()
	{
		if (!State->bRegisteredCommitHandler)
		{
			RegisterCommitHandler();
		}
	}

	// Takes ownership and registers an on-commit handler that unlocks the underlying mutex if the transaction unlocked more times than locked.
	// Callers register the on-abort handler that clears ownership.
	void RegisterCommitHandler()
	{
		State->bRegisteredCommitHandler = true;
		State->TakeOwnership();

		// We use a helper class to ensure that the state is still alive when OnCommit runs.
		UE_AUTORTFM_ONCOMMIT(State = FCaptureWithReference(this->State))
		{
			// Unlock if there are excess unlocks or a transactional lock was balanced.
			// Clear transaction state before releasing the mutex.
			const bool bUnlock = State->TransactionalLockCount < 0 ||
				(State->bTransactionallyLocked && State->TransactionalLockCount == 0);
			State->ResetTransactionState();
			if (bUnlock)
			{
				State->MutexUnlock();
			}
		};
	}

	struct FState final
	{
		FState() : bTransactionallyLocked(false), bRegisteredCommitHandler(false) {}

		explicit FState(UE::FAcquireLock Tag) : Mutex(Tag), bTransactionallyLocked(false), bRegisteredCommitHandler(false) {}

		AUTORTFM_DISABLE ~FState()
		{
			ensure(TransactionalLockCount == 0);
			ensure(bTransactionallyLocked == false);
			ensure(bRegisteredCommitHandler == false);
			ensure(OwnerNestId.load(std::memory_order_relaxed) == 0);
			checkSlow(RefCount.load(std::memory_order_relaxed) == 0);
		}

		AUTORTFM_DISABLE void ResetTransactionState()
		{
			TransactionalLockCount = 0;
			bTransactionallyLocked = false;
			bRegisteredCommitHandler = false;
			ClearOwnership();
		}

		AUTORTFM_OPEN bool IsOwnedByCurrentThread() const
		{
			const uint32 Owner = OwnerNestId.load(std::memory_order_relaxed);
			return Owner != 0 && Owner == AutoRTFM::ForTheRuntime::GetCurrentThreadNestId();
		}

		AUTORTFM_OPEN bool IsOwnedByAnotherThread() const
		{
			const uint32 Owner = OwnerNestId.load(std::memory_order_relaxed);
			return Owner != 0 && Owner != AutoRTFM::ForTheRuntime::GetCurrentThreadNestId();
		}

		AUTORTFM_OPEN void TakeOwnership()
		{
			OwnerNestId.store(AutoRTFM::ForTheRuntime::GetCurrentThreadNestId(), std::memory_order_relaxed);
		}

		// Clears ownership in handlers that run while this thread still holds the underlying mutex.
		// No other nest can own the mutex, though an earlier handler may already have cleared ownership.
		AUTORTFM_OPEN void ClearOwnership()
		{
			checkSlow(!IsOwnedByAnotherThread());
			OwnerNestId.store(0, std::memory_order_relaxed);
		}

		// Clears ownership only if this nest still owns the mutex.
		// Compare-exchange failure is valid: another nest may have taken ownership after an earlier handler unlocked the mutex.
		AUTORTFM_OPEN void ClearOwnershipIfOwned()
		{
			uint32 Expected = AutoRTFM::ForTheRuntime::GetCurrentThreadNestId();
			OwnerNestId.compare_exchange_strong(Expected, 0, std::memory_order_relaxed);
		}

		AUTORTFM_OPEN void MutexLock()
		{
			Mutex.Lock();
		}

		enum class ETrySpin : bool
		{
			Yes = true,
			No = false,
		};
		
		template<ETrySpin TrySpin>
		AUTORTFM_OPEN bool MutexTryLock()
		{
			if (ETrySpin::Yes == TrySpin)
			{
				const unsigned SpinLimit = UE::Private::TransactionallySafeMutexPool::SpinLimit;
				for (unsigned SpinCount = 0; SpinCount < SpinLimit; SpinCount++)
				{
					if (Mutex.TryLock())
					{
						return true;
					}

					UE::Private::TransactionallySafeMutexPool::Yield();
				}
			}

			return Mutex.TryLock();
		}

		AUTORTFM_OPEN void MutexUnlock()
		{
			Mutex.Unlock();
		}

		AUTORTFM_OPEN bool MutexIsLocked()
		{
			return Mutex.IsLocked();
		}

		AUTORTFM_OPEN void Acquire()
		{
			RefCount.fetch_add(1, std::memory_order_relaxed);
		}

		AUTORTFM_OPEN void ReleaseImmediately()
		{
			checkSlow(RefCount.load(std::memory_order_relaxed) > 0);

			if (RefCount.fetch_sub(1, std::memory_order_acq_rel) == 1)
			{
				UE::Private::TransactionallySafeMutexPool::Delete(this);
			}
		}

		void ReleaseOnCommit()
		{
			checkSlow(RefCount.load(std::memory_order_relaxed) > 0);

			AutoRTFM::OnCommit([this]
			{
				ReleaseImmediately();
			});
		}

		// Helper class to allow lambda captures to directly manage state refcounts.
		struct AUTORTFM_OPEN FCaptureWithReference final
		{
			FCaptureWithReference(FState* InState) : State(InState)
			{
				State->Acquire();
			}
			~FCaptureWithReference()
			{
				if (State)
				{
					State->ReleaseImmediately();
				}
			}
			FCaptureWithReference(FCaptureWithReference&& Other)
			{
				// Move semantics: clear the other State to prevent double-release.
				State = Other.State;
				Other.State = nullptr;
			}
			FCaptureWithReference& operator=(FCaptureWithReference&& Other)
			{
				if (LIKELY(State != Other.State))
				{
					if (UNLIKELY(State))
					{
						State->ReleaseImmediately();
					}
					State = Other.State;
					Other.State = nullptr;
				}
				return *this;
			}
			FCaptureWithReference(const FCaptureWithReference& Other)
			{
				// Copy semantics: an extra reference now exists.
				if (LIKELY(Other.State))
				{
					Other.State->Acquire();
				}
				State = Other.State;
			}
			FCaptureWithReference& operator=(const FCaptureWithReference& Other)
			{
				if (LIKELY(Other.State))
				{
					Other.State->Acquire();
				}
				if (UNLIKELY(State))
				{
					State->ReleaseImmediately();
				}
				State = Other.State;
				return *this;
			}
			UE_REWRITE FState* operator->()
			{
				return State;
			}
			FState* State = nullptr;
		};

		// Order members by size to minimise padding.
		// Owning nest ID, or 0. Written in open code so rollback cannot change ownership.
		std::atomic<uint32> OwnerNestId = 0;
		// The underlying mutex.
		UE::FMutex Mutex;
		// Counter for calls to unlock / lock within a transaction:
		// -1: mutex has had one more unlock than lock. (e.g. transaction starts locked)
		//  0: mutex has had the same number of locks as unlocks.
		// +1: mutex has had one more lock than unlock.
		// Other values indicate a double-lock or double-unlock within a transaction.
		int8 TransactionalLockCount = 0;
		// True if the underlying mutex has been locked for the duration of the transaction.
		bool bTransactionallyLocked : 1;
		// True if the on-commit handler has been registered for this transaction nest.
		bool bRegisteredCommitHandler : 1;
		// Reference count for pooled state. Handler captures can release it on different threads.
		std::atomic<uint8> RefCount = 1;
	};

	using FCaptureWithReference = typename FState::FCaptureWithReference;

	FState* State = nullptr;
};

#else
using FTransactionallySafeMutex = FMutex;
#endif // UE_AUTORTFM

} // UE

// Some existing code references FTransactionallySafeMutex without the UE
// namespace prefix. TODO: properly qualify these and remove this.
using FTransactionallySafeMutex = UE::FTransactionallySafeMutex;
