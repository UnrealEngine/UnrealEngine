// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "AutoRTFM/AutoRTFM.h"
#include "Templates/SharedPointer.h"

#if UE_AUTORTFM

// this was initially copied from wrapping critical section in a transactionally safe way

// A transactionally safe mutex that works in the following novel ways:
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
struct FTransactionallySafeMutexDefinition final
{
	// Always open because the constructor arguments will create the underlying critical section.
	UE_AUTORTFM_ALWAYS_OPEN
	FTransactionallySafeMutexDefinition() : State(MakeShared<FState>())
	{
		if (AutoRTFM::IsTransactional())
		{
			const AutoRTFM::EContextStatus Status = AutoRTFM::Close([this]
				{
					AutoRTFM::PushOnAbortHandler(this, [this]
						{
							this->~FTransactionallySafeMutexDefinition();
						});
				});

			ensure(AutoRTFM::EContextStatus::OnTrack == Status);
		}
	}

	~FTransactionallySafeMutexDefinition()
	{
		if (AutoRTFM::IsTransactional())
		{
			const AutoRTFM::EContextStatus Status = AutoRTFM::Close([this]
				{
					AutoRTFM::PopOnAbortHandler(this);

					// We explicitly copy the state here for the case that `this` was stack
					// allocated and has already died before the on-commit is hit.
					AutoRTFM::OnCommit([State = this->State]
						{
							ensure(0 == State->TransactionalLockCount);
						});
				});

			ensure(AutoRTFM::EContextStatus::OnTrack == Status);
		}

		// As the State was constructed in the open, it must be released in the open.
		AutoRTFM::Open([&] { State = nullptr; });
	}

	void Lock()
	{
		if (AutoRTFM::IsTransactional() || AutoRTFM::IsCommittingOrAborting())
		{
			// Memory validation disabled as this is hot code.
			UE_AUTORTFM_OPEN_NO_VALIDATION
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
			AutoRTFM::OnAbort([State = this->State]
				{
					ensure(0 != State->TransactionalLockCount);

					State->TransactionalLockCount -= 1;

					if (0 == State->TransactionalLockCount)
					{
						State->Mutex.Unlock();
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
			AutoRTFM::OnCommit([State = this->State]
				{
					ensure(0 != State->TransactionalLockCount);

					State->TransactionalLockCount -= 1;

					if (0 == State->TransactionalLockCount)
					{
						State->Mutex.Unlock();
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
	bool IsLocked() const
	{
		return State->Mutex.IsLocked();
	}

private:
	UE_NONCOPYABLE(FTransactionallySafeMutexDefinition)

	struct FState final
	{
		UE::FMutex Mutex;
		uint32 TransactionalLockCount = 0;
	};

	TSharedPtr<FState> State;
};

using FTransactionallySafeMutex = FTransactionallySafeMutexDefinition;

#else
using FTransactionallySafeMutex = UE::FMutex;
#endif // UE_AUTORTFM
