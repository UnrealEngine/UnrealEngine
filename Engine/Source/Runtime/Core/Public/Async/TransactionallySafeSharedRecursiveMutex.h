// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/SharedRecursiveMutex.h"
#include "AutoRTFM.h"
#include "Templates/SharedPointerFwd.h"

#if UE_AUTORTFM
#include "AutoRTFM/OpenWrapper.h"
#include "Templates/SharedPointer.h"
#endif

namespace UE
{

#if UE_AUTORTFM

// A transactionally-safe shared lock that supports recursive locking and works in the following novel ways:
// - In the open (non-transactional):
//   - Take the lock like before. Simple!
//   - Free the lock like before too.
// - In the closed (transactional):
//   - During locking we query `TransactionalLockCount`:
//	   - 0 means we haven't taken the lock within our transaction nest and need to acquire the lock.
//     - Otherwise we already have the lock (and are preventing non-transactional code seeing any
//       modifications we've made while holding the lock), so just bump `TransactionalLockCount`.
//     - We also register an on-abort handler to release the lock should we abort (but we need to
//       query `TransactionalLockCount` even there because we could be aborting an inner transaction
//       and the parent transaction still wants to have the lock held!).
//   - During unlocking we defer doing the unlock until the transaction commits.
//
// Thus with this approach we will hold this lock for the *entirety* of the transactional nest should
// we take the lock during the transaction, thus preventing non-transactional code from seeing any
// modifications we should make.
//
// If we are within a transaction, we pessimise our shared lock to a full lock. Note: that it should
// potentially be possible to have shared locks work correctly, but serious care will have to be taken to
// ensure that we don't have:
//   Open Thread     Closed Thread
//   -----------     SharedLock
//   -----------     SharedUnlock
//   Lock            -------------
//   Unlock          -------------
//   -----------     SharedLock      <- Invalid because the transaction can potentially observe side
//                                      effects of the open-threads writes!
struct FTransactionallySafeSharedRecursiveMutexDefinition
{
	FTransactionallySafeSharedRecursiveMutexDefinition() : State(UE::Private::TransactionallySafeMutexPool::New<FState>())
	{
	}

	~FTransactionallySafeSharedRecursiveMutexDefinition()
	{
		// Normally, State should never be null, but test "Locked Mutex In Destructed Object" expects
		// that we can memzero a mutex safely. This doesn't crash, but leaks the mutex's State pointer.
		if (State)
		{
			State->ReleaseOnCommit();
			State = nullptr;
		}
	}

	void LockShared(Core::Private::FSharedRecursiveMutexLink& Link)
	{
		if (!AutoRTFM::IsIdle())
		{
			// Transactionally pessimise LockShared -> Lock.
			LockWithinTransaction();
		}
		else
		{
			State->Mutex.LockShared(Link);
			ensure(0 == State->TransactionalLockCount);
		}
	}

	void UnlockShared(Core::Private::FSharedRecursiveMutexLink& Link)
	{
		if (!AutoRTFM::IsIdle())
		{
			// Transactionally pessimise UnlockShared -> Unlock.
			UnlockWithinTransaction();
		}
		else
		{
			ensure(0 == State->TransactionalLockCount);
			State->Mutex.UnlockShared(Link);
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
			ensure(0 == State->TransactionalLockCount);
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
			ensure(0 == State->TransactionalLockCount);
			State->Mutex.Unlock();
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
	AUTORTFM_OPEN [[nodiscard]] bool IsLocked() const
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
	 *   until the transaction fully succeeds or rolls back. Because of this, IsLockedShared may
	 *   return true even after the mutex has been fully unlocked.
	 */
	AUTORTFM_OPEN [[nodiscard]] bool IsLockShared() const
	{
		return State->Mutex.IsLockShared();
	}

private:
	UE_NONCOPYABLE(FTransactionallySafeSharedRecursiveMutexDefinition)

	void LockWithinTransaction()
	{
		if (AutoRTFM::IsClosed())
		{
			// We explicitly extend the lifetime of `State` here, in case `this` lives on the
			// stack and ends up being overwritten before the on-abort is hit.
			State->Acquire();

			UE_AUTORTFM_OPEN
			{
				State->LockTransactionalLock();
			};

			UE_AUTORTFM_ONABORT(State = this->State)
			{
				State->UnlockTransactionalLock();
			};

			State->ReleaseOnCommit();
		}
		else
		{
			State->LockTransactionalLock();
		}
	}

	void UnlockWithinTransaction()
	{
		if (AutoRTFM::IsClosed())
		{
			// We explicitly extend the lifetime of `State` here, in case `this` lives on the
			// stack and ends up being overwritten before the on-commit is hit.
			State->Acquire();

			UE_AUTORTFM_ONCOMMIT(State = this->State)
			{
				State->UnlockTransactionalLock();
				State->ReleaseImmediately();
			};
		}
		else
		{
			State->UnlockTransactionalLock();
		}
	}

	struct FState final
	{
		::UE::FSharedRecursiveMutex Mutex;
		uint32 TransactionalLockCount = 0;
		uint32 RefCount = 1;

		FState() = default;
		~FState()
		{
			checkSlow(RefCount == 0);
			ensure(0 == TransactionalLockCount);
		}

		AUTORTFM_DISABLE void LockTransactionalLock()
		{
			// The transactional system which can increment TransactionalLockCount
			// is always single-threaded, thus this is safe to check without atomicity.
			if (0 == TransactionalLockCount)
			{
				Mutex.Lock();
			}

			TransactionalLockCount += 1;
		}

		AUTORTFM_DISABLE void UnlockTransactionalLock()
		{
			ensure(TransactionalLockCount > 0);

			TransactionalLockCount -= 1;
			if (TransactionalLockCount == 0)
			{
				Mutex.Unlock();
			}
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
				UE::Private::TransactionallySafeMutexPool::Delete(this);
			}
		}
	};

	FState* State = nullptr;
};

using FTransactionallySafeSharedRecursiveMutex = ::UE::FTransactionallySafeSharedRecursiveMutexDefinition;

template <>
class TSharedLock<FTransactionallySafeSharedRecursiveMutex> final
{
public:
	TSharedLock(const TSharedLock&) = delete;
	TSharedLock& operator=(const TSharedLock&) = delete;

	[[nodiscard]] inline explicit TSharedLock(FTransactionallySafeSharedRecursiveMutex& Lock)
		: Mutex(Lock)
	{
		Mutex.LockShared(Link);
	}

	inline ~TSharedLock()
	{
		Mutex.UnlockShared(Link);
	}

private:
	FTransactionallySafeSharedRecursiveMutex& Mutex;
	Core::Private::FSharedRecursiveMutexLink Link;
};

#else
using FTransactionallySafeSharedRecursiveMutex = ::UE::FSharedRecursiveMutex;
#endif

}  // namespace UE
