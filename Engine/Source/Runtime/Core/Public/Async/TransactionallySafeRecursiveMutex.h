// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/RecursiveMutex.h"
#include "AutoRTFM.h"

#if UE_AUTORTFM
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
// - In the open (non-transactional): lock and unlock the underlying mutex directly.
// - In the closed (transactional):
//   - We track the net lock depth (Lock() calls minus Unlock() calls) for the transaction nest in
//     `TransactionalLockCount`, which is instrumented memory and is therefore rolled back
//     automatically on abort (including nested/partial aborts).
//   - The first time the net depth becomes positive we take the underlying lock once and register a
//     single on-abort handler and a single on-commit handler. The lock then remains held for the
//     *entirety* of the transaction nest, so non-transactional code cannot observe any modifications
//     made while holding it. Subsequent Lock()/Unlock()s within the nest just adjust the counter, so
//     repeatedly locking/unlocking the same mutex is cheap (no per-call handler enqueues).
//   - On commit we reconcile the underlying mutex's lock depth to (depth at transaction start + net):
//     having physically locked it once, we apply the remaining delta with further Lock()/Unlock()
//     calls. On abort we simply undo that single physical acquire; the counter rolls back on its own.
//   - This supports recursive locking and unbalanced locking (a Lock()/Unlock() imbalance that
//     crosses the transaction boundary, in either direction), including combinations of the two.
// - Inside a commit/abort handler the same transactional path runs; deferred handlers execute
//   immediately in that phase, which naturally balances lock/unlock performed from within a handler.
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
			State->Mutex.Unlock();
		}
	}

	[[nodiscard]] bool TryLock()
	{
		if (!AutoRTFM::IsIdle())
		{
			return TryLockWithinTransaction();
		}

		return State->Mutex.TryLock();
	}

	template <typename... ArgsType>
		requires UE::Private::CAllowsTryLockShared<LockType, ArgsType&&...>
	[[nodiscard]] bool TryLockShared(ArgsType&&... Args)
	{
		if (!AutoRTFM::IsIdle())
		{
			return TryLockWithinTransaction();
		}

		return State->Mutex.TryLockShared(std::forward<ArgsType>(Args)...);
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

	// Runs the given member function in the closed, so that its writes to `*State` are instrumented
	// and rolled back on abort. Used when we are transactional but currently running in the open.
	template <bool (TTransactionallySafeMutex::*Functor)()>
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

	void LockWithinTransaction()
	{
		if (AutoRTFM::IsClosed() || AutoRTFM::IsCommittingOrAborting())
		{
			LockTransactionally();
		}
		else
		{
			InTheClosed<&TTransactionallySafeMutex::LockTransactionally>();
		}
	}

	void UnlockWithinTransaction()
	{
		if (AutoRTFM::IsClosed() || AutoRTFM::IsCommittingOrAborting())
		{
			UnlockTransactionally();
		}
		else
		{
			InTheClosed<&TTransactionallySafeMutex::UnlockTransactionally>();
		}
	}

	[[nodiscard]] bool TryLockWithinTransaction()
	{
		if (AutoRTFM::IsClosed() || AutoRTFM::IsCommittingOrAborting())
		{
			return TryLockTransactionally();
		}

		return InTheClosed<&TTransactionallySafeMutex::TryLockTransactionally>();
	}

	// Acquires the lock in a transactionally-safe way.
	bool LockTransactionally()
	{
		check(AutoRTFM::IsClosed() || AutoRTFM::IsCommittingOrAborting());

		State->TransactionalLockCount += 1;

		if (State->bTransactionallyLocked)
		{
			// The underlying lock is already held for this transaction nest.
			return true;
		}

		if (State->TransactionalLockCount <= 0)
		{
			// The net depth is still zero or negative, so we are rebalancing a lock that was held
			// before the transaction; the underlying lock stays held and the change is deferred.
			return true;
		}

		// The net depth just became positive for the first time: physically take the underlying lock
		// once (for the duration of the nest) and register the handlers that reconcile it on
		// commit / release it on abort.
		State->MutexLock();
		SetTransactionallyLockedAndRegisterHandlers();
		return true;
	}

	// Releases the lock in a transactionally-safe way. The actual change to the underlying lock is
	// deferred to the registered on-commit / on-abort handlers.
	bool UnlockTransactionally()
	{
		check(AutoRTFM::IsClosed() || AutoRTFM::IsCommittingOrAborting());

		State->TransactionalLockCount -= 1;
		MaybeRegisterCommitHandler();
		return true;
	}

	[[nodiscard]] bool TryLockTransactionally()
	{
		check(AutoRTFM::IsClosed() || AutoRTFM::IsCommittingOrAborting());

		if (State->TransactionalLockCount > 0)
		{
			// We already hold the lock within this transaction nest; TryLock does not recurse.
			return false;
		}

		if (State->bTransactionallyLocked)
		{
			// The underlying lock is already held for this nest; emulate a successful lock.
			State->TransactionalLockCount += 1;
			MaybeRegisterCommitHandler();
			return true;
		}

		if (State->TransactionalLockCount < 0)
		{
			// The lock was held before the transaction and net-released within it; emulate a
			// successful lock by rebalancing the count without touching the underlying lock.
			State->TransactionalLockCount += 1;
			MaybeRegisterCommitHandler();
			return true;
		}

		// Net depth is zero and the underlying lock is not held by this transaction: attempt to take
		// it. For a recursive underlying lock already held by this thread (e.g. taken before the
		// transaction), this recurses and succeeds, just like Lock().
		if (!State->MutexTryLock())
		{
			return false;
		}

		State->TransactionalLockCount += 1;
		SetTransactionallyLockedAndRegisterHandlers();
		return true;
	}

	// Called when the underlying lock is physically taken for the first time within a transaction
	// nest. Marks `bTransactionallyLocked`, registers the on-commit reconcile handler, and registers
	// an on-abort handler that undoes the single physical acquire.
	void SetTransactionallyLockedAndRegisterHandlers()
	{
		ensure(!State->bTransactionallyLocked);
		State->bTransactionallyLocked = true;

		MaybeRegisterCommitHandler();

		// We explicitly extend the lifetime of `State` here (via FCaptureWithReference), in case
		// `this` lives on the stack and ends up being overwritten before the handler is hit.
		UE_AUTORTFM_ONABORT(State = FCaptureWithReference(this->State))
		{
			// We only ever physically took the underlying lock once, so undo exactly that.
			State->MutexUnlock();
			State->ResetTransactionState();
		};
	}

	// Registers a single on-commit handler (if one hasn't been registered for this transaction nest)
	// that reconciles the underlying lock's depth to (depth at transaction start + net depth change).
	void MaybeRegisterCommitHandler()
	{
		if (State->bRegisteredCommitHandler)
		{
			return;
		}
		State->bRegisteredCommitHandler = true;

		// We explicitly extend the lifetime of `State` here (via FCaptureWithReference), in case
		// `this` lives on the stack and ends up being overwritten before the handler is hit.
		UE_AUTORTFM_ONCOMMIT(State = FCaptureWithReference(this->State))
		{
			// We physically took the underlying lock exactly once iff bTransactionallyLocked, so the
			// remaining delta needed to reach the net depth change is `TransactionalLockCount - 1` in
			// that case, otherwise `TransactionalLockCount` (the lock was held before the transaction
			// and we only rebalanced it).
			int32 Delta = State->TransactionalLockCount - (State->bTransactionallyLocked ? 1 : 0);
			for (; Delta > 0; --Delta)
			{
				State->MutexLock();
			}
			for (; Delta < 0; ++Delta)
			{
				State->MutexUnlock();
			}
			State->ResetTransactionState();
		};
	}

	struct FState final
	{
		LockType Mutex;
		uint32 RefCount = 1;
		// Net Lock() minus Unlock() calls performed against this mutex within the current transaction
		// nest. May be negative (more unlocks than locks, i.e. releasing a lock held before the
		// transaction) or greater than one (recursive locking). Rolled back automatically on abort.
		int32 TransactionalLockCount = 0;
		// True if the underlying lock has been physically taken (once) for the duration of the nest.
		bool bTransactionallyLocked = false;
		// True if the on-commit reconcile handler has been registered for this transaction nest.
		bool bRegisteredCommitHandler = false;

		FState() = default;

		AUTORTFM_DISABLE ~FState()
		{
			checkSlow(RefCount == 0);
			ensure(0 == TransactionalLockCount);
			ensure(!bTransactionallyLocked);
			ensure(!bRegisteredCommitHandler);
		}

		UE_NONCOPYABLE(FState)

		AUTORTFM_DISABLE void ResetTransactionState()
		{
			TransactionalLockCount = 0;
			bTransactionallyLocked = false;
			bRegisteredCommitHandler = false;
		}

		AUTORTFM_OPEN void MutexLock()
		{
			Mutex.Lock();
		}

		AUTORTFM_OPEN bool MutexTryLock()
		{
			return Mutex.TryLock();
		}

		AUTORTFM_OPEN void MutexUnlock()
		{
			Mutex.Unlock();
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
