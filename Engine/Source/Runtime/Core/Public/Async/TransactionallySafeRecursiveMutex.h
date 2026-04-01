// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"
#include "Async/RecursiveMutex.h"

#if UE_AUTORTFM
#include "Async/TransactionallySafeMutexPool.h"
#include "AutoRTFM/OpenWrapper.h"
#include "Templates/SharedPointer.h"
#endif

namespace UE
{

#if UE_AUTORTFM

// A transactionally safe recursive mutex that works in the following novel ways:
// - In the open (non-transactional):
//   - Take the lock like before. Simple!
//   - Free the lock like before too.
// - In the closed (transactional):
//   - During locking we query `TransactionalLockCount`:
//     - 0 means we haven't taken the lock within our transaction nest and need to acquire the lock.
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
struct FTransactionallySafeRecursiveMutexDefinition final
{
	FTransactionallySafeRecursiveMutexDefinition() : State(UE::Private::TransactionallySafeMutexPool::New<FState>())
	{
	}

	~FTransactionallySafeRecursiveMutexDefinition()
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
		if (AutoRTFM::IsIdle())
		{
			State->Mutex.Lock();
			ensure(0 == State->TransactionalLockCount);
		}
		else if (AutoRTFM::IsClosed())
		{
			UE_AUTORTFM_OPEN
			{
				// We explicitly extend the lifetime of `State` here, in case `this` lives on the
				// stack and ends up being overwritten before the on-abort is hit.
				State->Acquire();
				State->LockTransactionalLock();
			};

			AutoRTFM::OnAbort([State = this->State]
			{
				// Undo the lock if the transaction is aborted.
				State->UnlockTransactionalLock();
			});

			State->ReleaseOnComplete();
		}
		else
		{
			// We're inside a transaction, but not in the closed.
			State->LockTransactionalLock();
		}
	}

	void Unlock()
	{
		if (AutoRTFM::IsIdle())
		{
			ensure(0 == State->TransactionalLockCount);
			State->Mutex.Unlock();
		}
		else if (AutoRTFM::IsClosed())
		{
			UE_AUTORTFM_OPEN
			{
				// We explicitly extend the lifetime of `State` here, in case `this` lives on the
				// stack and ends up being overwritten before the on-commit is hit.
				State->Acquire();
			};

			AutoRTFM::OnCommit([State = this->State]
			{
				// We don't want to actually unlock the transactional mutex until the transaction reaches commit.
				State->UnlockTransactionalLock();
			});

			State->ReleaseOnComplete();
		}
		else
		{
			// We're inside a transaction, but not in the closed.
			State->UnlockTransactionalLock();
		}
	}

	[[nodiscard]] bool TryLock()
	{
		if (AutoRTFM::IsIdle())
		{
			ensure(0 == State->TransactionalLockCount);
			return State->Mutex.TryLock();
		}
		else
		{
			// TODO: implement transactional TryLock. #jira SOL-8303
			return false;
		}
	}

private:
	UE_NONCOPYABLE(FTransactionallySafeRecursiveMutexDefinition)

	struct FState final
	{
		FState() = default;
		~FState()
		{
			ensure(0 == TransactionalLockCount);
			checkSlow(0 == RefCount);
		}

		UE::FRecursiveMutex Mutex;
		uint32 TransactionalLockCount = 0;
		uint32 RefCount = 1;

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

		AUTORTFM_DISABLE void Acquire()
		{
			RefCount += 1;
		}

		void ReleaseOnComplete()
		{
			checkSlow(RefCount > 0);

			if (AutoRTFM::IsClosed())
			{
				AutoRTFM::OnComplete([this]
				{
					ReleaseImmediately();
				});
			}
			else
			{
				ReleaseImmediately();
			}
		}

		void ReleaseOnCommit()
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

using FTransactionallySafeRecursiveMutex = ::UE::FTransactionallySafeRecursiveMutexDefinition;

#else
using FTransactionallySafeRecursiveMutex = ::UE::FRecursiveMutex;
#endif

} // namespace UE
