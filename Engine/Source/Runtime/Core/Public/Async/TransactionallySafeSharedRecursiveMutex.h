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
	FTransactionallySafeSharedRecursiveMutexDefinition() : State(MakeShared<FState>())
	{
	}

	void LockShared(Core::Private::FSharedRecursiveMutexLink& Link)
	{
		if (AutoRTFM::IsTransactional() || AutoRTFM::IsCommittingOrAborting())
		{
			// Transactionally pessimise LockShared -> Lock.
			Lock();
		}
		else
		{
			State->Mutex.LockShared(Link);
			ensure(0 == State->TransactionalLockCount);
		}
	}

	void UnlockShared(Core::Private::FSharedRecursiveMutexLink& Link)
	{
		if (AutoRTFM::IsTransactional() || AutoRTFM::IsCommittingOrAborting())
		{
			// Transactionally pessimise UnlockShared -> Unlock.
			Unlock();
		}
		else
		{
			ensure(0 == State->TransactionalLockCount);
			State->Mutex.UnlockShared(Link);
		}
	}

	void Lock()
	{
		if (AutoRTFM::IsTransactional() || AutoRTFM::IsCommittingOrAborting())
		{
			UE_AUTORTFM_OPEN
			{
				// The transactional system which can increment TransactionalLockCount
				// is always single-threaded, thus this is safe to check without atomicity.
				if (0 == State->TransactionalLockCount)
				{
					State->Mutex.Lock();
				}

				State->TransactionalLockCount += 1;
			};

			// We explicitly copy the state here for the case that `this` was stack
			// allocated and has already died before the on-abort is hit.
			AutoRTFM::OnAbort([State = AutoRTFM::TOpenWrapper{this->State}]
			{
				ensure(0 != State.Object->TransactionalLockCount);

				State.Object->TransactionalLockCount -= 1;

				if (0 == State.Object->TransactionalLockCount)
				{
					State.Object->Mutex.Unlock();
				}
			});
		}
		else
		{
			State->Mutex.Lock();
			ensure(0 == State->TransactionalLockCount);
		}
	}

	void Unlock()
	{
		if (AutoRTFM::IsTransactional() || AutoRTFM::IsCommittingOrAborting())
		{
			// We explicitly copy the state here for the case that `this` was stack
			// allocated and has already died before the on-commit is hit.
			AutoRTFM::OnCommit([State = AutoRTFM::TOpenWrapper{this->State}]
			{
				ensure(0 != State.Object->TransactionalLockCount);

				State.Object->TransactionalLockCount -= 1;

				if (0 == State.Object->TransactionalLockCount)
				{
					State.Object->Mutex.Unlock();
				}
			});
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

	struct FState final
	{
		::UE::FSharedRecursiveMutex Mutex;
		uint32 TransactionalLockCount = 0;

		FState() = default;
		
		~FState()
		{
			ensure(0 == TransactionalLockCount);
		}
	};

	TSharedPtr<FState> State;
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
