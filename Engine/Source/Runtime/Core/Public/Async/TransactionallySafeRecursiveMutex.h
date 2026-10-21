// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/RecursiveMutex.h"
#include "AutoRTFM.h"

#if UE_AUTORTFM
#include "CoreGlobals.h"
#include "Async/TransactionallySafeMutexPool.h"
#include "Misc/AssertionMacros.h"
#endif

namespace UE
{

#if UE_AUTORTFM

namespace Private
{

template <typename MutexType, typename... ArgsType>
concept CAllowsLockShared = requires(MutexType& M, ArgsType&&... Args)
{
	M.LockShared(std::forward<ArgsType>(Args)...);
};

template <typename MutexType, typename... ArgsType>
concept CAllowsUnlockShared = requires(MutexType& M, ArgsType&&... Args)
{
	M.UnlockShared(std::forward<ArgsType>(Args)...);
};

template <typename MutexType, typename... ArgsType>
concept CAllowsTryLockShared = requires(MutexType& M, ArgsType&&... Args)
{
	{ M.TryLockShared(std::forward<ArgsType>(Args)...) } -> std::same_as<bool>;
};

template <typename MutexType>
concept CAllowsIsLocked = requires(MutexType& M)
{
	{ M.IsLocked() } -> std::same_as<bool>;
};

template <typename MutexType>
concept CAllowsIsLockShared = requires(MutexType& M)
{
	{ M.IsLockShared() } -> std::same_as<bool>;
};

}  // namespace Private

// A transactionally-safe mutex wrapper that works in the following ways:
// - In the open (non-transactional):
//   - Take the lock like before. Simple!
//   - Free the lock like before too.
// - In the closed (transactional):
//   - During locking we query `bTransactionallyLocked`:
//     - False means we haven't taken the lock within our transaction nest and need to acquire the
//       lock, registering the on-abort and on-commit handlers that will release it.
//     - Otherwise we already have the lock (and are preventing non-transactional code seeing any
//       modifications we've made while holding the lock), so there is nothing to do.
//   - During unlocking we do nothing: those handlers release the lock when the nest ends.
//   - Registering the handlers once per nest, rather than once per Lock()/Unlock() call, is what
//     makes repeatedly locking and unlocking the same mutex inside a transaction cheap.
//   - In an open region, or inside an on-commit / on-abort handler, we lock and unlock immediately.
//     An abort does not release these; the caller is responsible for the unlock.
//
// Thus with this approach we will hold this lock for the *entirety* of the transactional nest should
// we take the lock during the transaction, thus preventing non-transactional code from seeing any
// modifications we should make.
//
// Unbalanced Lock()/Unlock() that crosses the transaction boundary (e.g. lock-within/unlock-outside,
// or lock-outside/unlock-within) and mixed open/closed locking are NOT supported.
//
// If the underlying LockType supports shared locking, shared locks are pessimised to exclusive locks
// within a transaction. Note: it should potentially be possible to have shared locks work correctly,
// but serious care will have to be taken to ensure that we don't have:
//   Open Thread     Closed Thread
//   -----------     SharedLock
//   -----------     SharedUnlock
//   Lock            -------------
//   Unlock          -------------
//   -----------     SharedLock      <- Invalid because the transaction can potentially observe side
//                                      effects of the open-thread's writes!
//
// Prefer TUniqueLock/TDynamicUniqueLock and, if LockType supports shared locking, TSharedLock/TDynamicSharedLock as the lock types for this mutex.
template <typename LockType>
struct TTransactionallySafeMutex
{
	TTransactionallySafeMutex()
	{
		if constexpr (sizeof(FState) <= UE::Private::TransactionallySafeMutexPool::PooledObjectSize)
		{
			State = UE::Private::TransactionallySafeMutexPool::New<FState>();
		}
		else
		{
			State = new FState();
		}
	}

	~TTransactionallySafeMutex()
	{
		// Normally, State should never be null, but test "Locked Mutex In Destructed Object" expects
		// that we can memzero a mutex safely. This doesn't crash, but leaks the mutex's State pointer.
		if (State)
		{
			State->ReleaseOnCommit();
			State = nullptr;
		}
	}


	template <typename... ArgsType>
		requires UE::Private::CAllowsLockShared<LockType, ArgsType&&...>
	void LockShared(ArgsType&&... Args)
	{
		if (!AutoRTFM::IsIdle())
		{
			// Transactionally pessimise LockShared -> Lock.
			LockWithinTransaction();
		}
		else
		{
			State->Mutex.LockShared(std::forward<ArgsType>(Args)...);
			ensure(State->NoTransactionalLockHeld());
		}
	}

	template <typename... ArgsType>
		requires UE::Private::CAllowsUnlockShared<LockType, ArgsType&&...>
	void UnlockShared(ArgsType&&... Args)
	{
		if (!AutoRTFM::IsIdle())
		{
			// Transactionally pessimise UnlockShared -> Unlock.
			UnlockWithinTransaction();
		}
		else
		{
			ensure(State->NoTransactionalLockHeld());
			State->Mutex.UnlockShared(std::forward<ArgsType>(Args)...);
		}
	}

	void Lock()
	{
		if (!AutoRTFM::IsIdle())
		{
			LockWithinTransaction();
		}
		else
		{
			State->Mutex.Lock();
			ensure(State->NoTransactionalLockHeld());
		}
	}

	void Unlock()
	{
		if (!AutoRTFM::IsIdle())
		{
			UnlockWithinTransaction();
		}
		else
		{
			ensure(State->NoTransactionalLockHeld());
			State->Mutex.Unlock();
		}
	}

	[[nodiscard]] bool TryLock()
	{
		if (!AutoRTFM::IsIdle())
		{
			return TryLockWithinTransaction();
		}

		const bool bResult = State->Mutex.TryLock();
		ensure(!bResult || State->NoTransactionalLockHeld());
		return bResult;
	}

	template <typename... ArgsType>
		requires UE::Private::CAllowsTryLockShared<LockType, ArgsType&&...>
	[[nodiscard]] bool TryLockShared(ArgsType&&... Args)
	{
		if (!AutoRTFM::IsIdle())
		{
			return TryLockWithinTransaction();
		}

		const bool bResult = State->Mutex.TryLockShared(std::forward<ArgsType>(Args)...);
		ensure(!bResult || State->NoTransactionalLockHeld());
		return bResult;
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
	AUTORTFM_OPEN [[nodiscard]] bool IsLocked() const
		requires UE::Private::CAllowsIsLocked<LockType>
	{
 		return State->Mutex.IsLocked();
	}

	/**
	 * This method may give surprising results and should be used with caution!
	 *
	 * - You cannot safely use this function to determine whether LockShared() will block.
	 *   You may be in race with another thread which is also trying to lock the mutex.
	 *
	 * - If a Mutex is locked by the AutoRTFM thread, it will not fully release the mutex
	 *   until the transaction fully succeeds or rolls back. Because of this, IsLockShared may
	 *   return true even after the mutex has been fully unlocked.
	 */
	AUTORTFM_OPEN [[nodiscard]] bool IsLockShared() const
		requires UE::Private::CAllowsIsLockShared<LockType>
	{
		return State->Mutex.IsLockShared();
	}

private:
	UE_NONCOPYABLE(TTransactionallySafeMutex)

	void LockWithinTransaction()
	{
		if (AutoRTFM::IsClosed())
		{
			// Acquire the underlying lock (if not already held for this transaction nest) and hold it
			// until the nest completes.
			TransactionalAcquire();
			State->PushTransactionalLock();
		}
		else
		{
			// We are either in an open region of a transaction, or running inside a commit/abort
			// handler. There is no transaction to defer the release to, so lock immediately.
			State->LockDirect();
		}
	}

	void UnlockWithinTransaction()
	{
		if (AutoRTFM::IsClosed())
		{
			// The release of the underlying lock is deferred to the on-commit / on-abort handlers
			// registered when the lock was first taken in this transaction nest, so there is nothing
			// to release here.
			State->PopTransactionalLock();
		}
		else
		{
			State->UnlockDirect();
		}
	}

	[[nodiscard]] bool TryLockWithinTransaction()
	{
		if (AutoRTFM::IsClosed())
		{
			if (!TransactionalTryAcquire())
			{
				return false;
			}

			State->PushTransactionalLock();
			return true;
		}

		return State->TryLockDirect();
	}

	// Acquires the underlying lock for the duration of the current transaction nest. Assumes we are
	// running in the closed.
	void TransactionalAcquire()
	{
		// Cheap fast-path: if the underlying lock is already held for this transaction nest, there is
		// nothing to do (this is just a read of an open-written flag).
		if (State->bTransactionallyLocked)
		{
			return;
		}

		// First acquisition within this transaction nest. Take the underlying lock in the open (so the
		// bookkeeping doesn't add to the transaction's instrumented write set), then register the
		// handlers that release it when the nest completes.
		const bool bAcquired = AutoRTFM::Open([&]
		{
			if (State->MutexTryLockWithSpin())
			{
				State->bTransactionallyLocked = true;
				return true;
			}
			else
			{
				return false;
			}
		});

		if (!bAcquired)
		{
			// A caller's closed Lock() (also in a caller-authored Close() from the open)
			// can unwind and retry the entire transaction nest. Open locks and handlers block.
			check(AutoRTFM::IsClosed());
			AutoRTFM::OnRetry([]
			{
				UE_LOGF(LogCore, Display, "A transactionally safe mutex is locked, causing Verse to abort and retry to prevent deadlocks.");
			});
			AutoRTFM::CascadingRetryTransaction();
			return;
		}

		RegisterReleaseHandlers();
	}

	[[nodiscard]] bool TransactionalTryAcquire()
	{
		// For TryLock we only acquire the underlying lock when no one (including ourselves, within
		// this transaction nest) currently holds it.
		if (State->bTransactionallyLocked)
		{
			return false;
		}

		bool bAcquired = false;
		UE_AUTORTFM_OPEN
		{
			if (!State->bTransactionallyLocked && State->Mutex.TryLock())
			{
				State->bTransactionallyLocked = true;
				bAcquired = true;
			}
		};

		if (bAcquired)
		{
			RegisterReleaseHandlers();
		}

		return bAcquired;
	}

	// Registers the single on-abort and on-commit handlers that release the underlying lock when the
	// transaction nest completes. Assumes we are running in the closed.
	void RegisterReleaseHandlers()
	{
		// We explicitly extend the lifetime of `State` here (via FCaptureWithReference), in case
		// `this` lives on the stack and ends up being overwritten before the handler is hit.
		//
		// Both handlers clear `bTransactionallyLocked` before releasing the underlying lock, keeping
		// that write covered by it. Releasing first leaves a window in which another thread holds the
		// lock and reads the flag while this one is still writing it.
		UE_AUTORTFM_ONABORT(State = FCaptureWithReference(this->State))
		{
			// The closed Lock() / Unlock() calls that maintain `TransactionalLockDepth` are rolled
			// back with the transaction's other writes, so an abort has no balance left to check.
			State->bTransactionallyLocked = false;
			State->MutexUnlock();
		};

		UE_AUTORTFM_ONCOMMIT(State = FCaptureWithReference(this->State))
		{
			State->bTransactionallyLocked = false;
			State->MutexUnlock();
		};
	}

	struct FState final
	{
		// FState is sized to fit TransactionallySafeMutexPool::PooledObjectSize; a byte over and every
		// mutex silently allocates from the heap instead.
		LockType Mutex;
		// Closed Lock() calls in the current transaction nest not yet matched by an Unlock(), used
		// only to diagnose unbalanced locking. Written in the closed so that an abort will restore
		// its original state.
		uint32 TransactionalLockDepth = 0;
		// Tracks the number of FState owners. A state is owned by its mutex and by the handler
		// captures registered for a transaction nest, so single digits is the working range.
		uint8 RefCount = 1;
		// True if the underlying lock has been taken for the duration of a transaction nest.
		bool bTransactionallyLocked = false;

		FState() = default;

		AUTORTFM_DISABLE ~FState()
		{
			checkSlow(RefCount == 0);
			ensure(!bTransactionallyLocked);
			if (TransactionalLockDepth > 0)
			{
				ReportUnbalancedLockAtDestruction();
			}
		}

		UE_NONCOPYABLE(FState)

		AUTORTFM_OPEN void MutexLock()
		{
			Mutex.Lock();
		}

		AUTORTFM_OPEN void MutexUnlock()
		{
			Mutex.Unlock();
		}

		// Give a contended closed acquisition a bounded chance before retrying the nest.
		AUTORTFM_OPEN bool MutexTryLockWithSpin()
		{
			const unsigned SpinLimit = UE::Private::TransactionallySafeMutexPool::SpinLimit;
			for (unsigned SpinCount = 0; SpinCount < SpinLimit; ++SpinCount)
			{
				if (Mutex.TryLock())
				{
					return true;
				}
				UE::Private::TransactionallySafeMutexPool::Yield();
			}
			return Mutex.TryLock();
		}

		// Records a Lock() taken in the closed. Deliberately instrumented rather than open: the count
		// is written transactionally so that an abort rolls it back along with everything else the
		// transaction did, which is what keeps a nested abort from stranding a count behind.
		AUTORTFM_ENABLE void PushTransactionalLock()
		{
#if DO_ENSURE
			TransactionalLockDepth += 1;
#endif
		}

		// Records an Unlock() taken in the closed, reporting one that has no matching Lock() within
		// this transaction nest.
		AUTORTFM_ENABLE void PopTransactionalLock()
		{
#if DO_ENSURE
			if (TransactionalLockDepth > 0)
			{
				TransactionalLockDepth -= 1;
			}
			else
			{
				ReportUnbalancedUnlock();
			}
#endif
		}

		// A Lock() left outstanding is caught the same way the count it replaces was: by the checks
		// on the non-transactional paths below, when the mutex is next used outside a transaction,
		// and by ~FState. Deliberately not checked when the nest ends, or a mutex locked and then
		// abandoned within a transaction would report at every commit.
		[[nodiscard]] AUTORTFM_OPEN bool NoTransactionalLockHeld() const
		{
			return !bTransactionallyLocked && 0 == TransactionalLockDepth;
		}

		AUTORTFM_OPEN void ReportUnbalancedUnlock()
		{
			ensureAlwaysMsgf(false, TEXT("Unlock() within a transaction has no matching Lock(). ")
				TEXT("Lock() and Unlock() must be balanced within a transaction nest."));
		}

		AUTORTFM_OPEN void ReportUnbalancedLockAtDestruction()
		{
			ensureAlwaysMsgf(false, TEXT("Mutex destroyed with %u Lock() call(s) taken within a ")
				TEXT("transaction and never unlocked."), TransactionalLockDepth);
		}

		// Immediate lock used when running in an open region of a transaction, or inside a commit /
		// abort handler. While a transaction nest holds the underlying lock there is nothing to take:
		// the nest keeps it until it ends, and the matching UnlockDirect() skips it too. Otherwise
		// this is an ordinary lock, so recursion depth is the underlying lock's to count and to bound.
		AUTORTFM_OPEN void LockDirect()
		{
			if (!bTransactionallyLocked)
			{
				Mutex.Lock();
			}
		}

		AUTORTFM_OPEN void UnlockDirect()
		{
			if (!bTransactionallyLocked)
			{
				Mutex.Unlock();
			}
		}

		AUTORTFM_OPEN bool TryLockDirect()
		{
			return !bTransactionallyLocked && Mutex.TryLock();
		}

		AUTORTFM_ENABLE void Acquire()
		{
			RefCount += 1;
		}

		AUTORTFM_ENABLE void ReleaseOnCommit()
		{
			checkSlow(RefCount > 0);

			AutoRTFM::OnCommit([this]
			{
				ReleaseImmediately();
			});
		}

		AUTORTFM_DISABLE void ReleaseImmediately()
		{
			checkSlow(RefCount > 0);

			RefCount -= 1;
			if (RefCount == 0)
			{
				if constexpr (sizeof(FState) <= UE::Private::TransactionallySafeMutexPool::PooledObjectSize)
				{
					UE::Private::TransactionallySafeMutexPool::Delete(this);
				}
				else
				{
					delete this;
				}
			}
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
	};

	using FCaptureWithReference = typename FState::FCaptureWithReference;

	FState* State = nullptr;
};

using FTransactionallySafeRecursiveMutex = ::UE::TTransactionallySafeMutex<::UE::FRecursiveMutex>;

#else
using FTransactionallySafeRecursiveMutex = ::UE::FRecursiveMutex;
#endif

} // namespace UE
