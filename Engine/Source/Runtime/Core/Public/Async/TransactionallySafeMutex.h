// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/ExternalMutex.h"
#include "AutoRTFM/AutoRTFM.h"
#include <atomic>

namespace UE
{

// A transactionally safe mutex that works in the following novel ways:
// - In the open (non-transactional):
//   - Take the lock like before. Simple!
//   - Free the lock like before too.
// - In the closed (transactional):
//   - We flip the internal transactional state between two bits `IsLockedWithinTransactionFlag` and
// 	   `IsUnlockedWithinTransactionFlag`. These let us keep track of what the last action taken with
// 	   the mutex was within the transaction.
//
// Thus with this approach we will hold this lock for the *entirety* of the transactional nest should
// we take the lock during the transaction, thus preventing non-transactional code from seeing any
// modifications we should make.
class FTransactionallySafeMutex final
{
public:
	constexpr FTransactionallySafeMutex() = default;

	// Construct in a locked state. Avoids an expensive compare-and-swap at creation time.
	inline explicit FTransactionallySafeMutex(UE::FAcquireLock Tag)
	{
		FExternalMutex(State, Tag);
	}

	inline ~FTransactionallySafeMutex()
	{
		if (AutoRTFM::IsOnCurrentTransactionStack(this))
		{
			// We'll have either 0 (we've destructed a mutex but never locked it), or 1 of each
			// on-abort and on-commit handlers.
			AutoRTFM::PopAllOnAbortHandlers(this);
			AutoRTFM::PopAllOnCommitHandlers(this);
		}
	}

	UE_NONCOPYABLE(FTransactionallySafeMutex);

	inline bool IsLocked() const
	{
		if (AutoRTFM::IsTransactional())
		{
			return AutoRTFM::Open([this]
			{
				if (FExternalMutex(State).IsLocked())
				{
					return !IsTransactionallyUnlocked();
				}

				return false;
			});
		}
		else if (HasLockTransactionallyHeldDuringCommittingOrAborting())
		{
			return !IsTransactionallyUnlocked();
		}
		else
		{
			return FExternalMutex(State).IsLocked();
		}
	}
	
	inline bool TryLock()
	{
		if (AutoRTFM::IsTransactional())
		{
			return AutoRTFM::Open([this]
			{
				if (!DoesTransactionHoldLock())
				{
					if (!FExternalMutex(State).TryLock())
					{
						return false;
					}

					// If we get here, it means we've taken the lock for the *first* time within the
					// transaction. We need to thus register the on-abort and on-commit handlers to
					// correctly undo the transactionality of our locking.
					const AutoRTFM::EContextStatus Status = AutoRTFM::Close([this]
					{
						DoOnAbortHandlerInClosed();
						DoOnCommitHandlerInClosed();
					});

					check(Status == AutoRTFM::EContextStatus::OnTrack);
				}

				RecordPreviousStateAndSetTransactionalLockMode(ETransactionalLockMode::TransactionallyLocked);

				return true;
			});
		}
		else if (HasLockTransactionallyHeldDuringCommittingOrAborting())
		{
			SetTransactionalLockMode(ETransactionalLockMode::TransactionallyLocked);
			return true;
		}
		else
		{
			const bool bResult = FExternalMutex(State).TryLock();
			ensure(!bResult || !DoesTransactionHoldLock());
			return bResult;
		}
	}

	inline void Lock()
	{
		if (AutoRTFM::IsTransactional())
		{
			AutoRTFM::Open([this]
			{
				if (!DoesTransactionHoldLock())
				{
					FExternalMutex(State).Lock();

					const AutoRTFM::EContextStatus Status = AutoRTFM::Close([this]
					{
						DoOnAbortHandlerInClosed();
						DoOnCommitHandlerInClosed();
					});

					check(Status == AutoRTFM::EContextStatus::OnTrack);
				}

				RecordPreviousStateAndSetTransactionalLockMode(ETransactionalLockMode::TransactionallyLocked);
			});
		}
		else if (HasLockTransactionallyHeldDuringCommittingOrAborting())
		{
			SetTransactionalLockMode(ETransactionalLockMode::TransactionallyLocked);
		}
		else
		{
			FExternalMutex(State).Lock();
			ensure(!DoesTransactionHoldLock());
		}
	}

	inline void Unlock()
	{
		if (AutoRTFM::IsTransactional())
		{
			AutoRTFM::Open([this]
			{
				if (!DoesTransactionHoldLock())
				{
					const AutoRTFM::EContextStatus Status = AutoRTFM::Close([this]
					{
						DoOnCommitHandlerInClosed();
					});

					check(Status == AutoRTFM::EContextStatus::OnTrack);
				}

				RecordPreviousStateAndSetTransactionalLockMode(ETransactionalLockMode::TransactionallyUnlocked);
			});
		}
		else if (HasLockTransactionallyHeldDuringCommittingOrAborting())
		{
			SetTransactionalLockMode(ETransactionalLockMode::TransactionallyUnlocked);
		}
		else
		{
			ensure(!DoesTransactionHoldLock());
			FExternalMutex(State).Unlock();
		}
	}

private:
	// Need `mutable` because `FExternalMutex` only works non-const!
	mutable std::atomic<uint8> State = 0;

	// Since we are going to be writing non-atomically to `State` in the write-log, prior to us
	// doing an atomic write to actually undo the lock, we need to be sure that the atomic will
	// always be lock-free and take no bits beyond the integer backing type!
	static_assert(decltype(State)::is_always_lock_free && (sizeof(decltype(State)) == sizeof(uint8)));
	
	// These are the flags that `FExternalMutex` already reserves for the lock!
	static constexpr uint8 IsLockedFlag = 1 << 0;
	static constexpr uint8 HasWaitingThreadsFlag = 1 << 1;

	// Need 2 extra bits ontop of the 2 that `FExternalMutex` uses, to record what
	// the last transactional action was within the transaction.
	static constexpr uint8 IsLockedWithinTransactionFlag = 1 << 2;
	static constexpr uint8 IsUnlockedWithinTransactionFlag = 1 << 3;

	inline bool IsTransactionallyUnlocked() const
	{
		const uint8 LoadedState = State.load(std::memory_order_consume);
		return (LoadedState & IsUnlockedWithinTransactionFlag);
	}

	inline bool DoesTransactionHoldLock() const
	{
		const uint8 LoadedState = State.load(std::memory_order_consume);
		const bool bTransactionallyLocked = (LoadedState & (IsLockedWithinTransactionFlag | IsUnlockedWithinTransactionFlag));
		ensure(!bTransactionallyLocked || (LoadedState & IsLockedFlag));
		return bTransactionallyLocked;
	}

	inline void DoOnAbortHandlerInClosed()
	{
		check(AutoRTFM::IsClosed());

		AutoRTFM::PushOnAbortHandler(this, [this]
		{
			State.fetch_and(~(IsLockedWithinTransactionFlag | IsUnlockedWithinTransactionFlag), std::memory_order_release);
			FExternalMutex(State).Unlock();
		});
	}

	inline void DoOnCommitHandlerInClosed()
	{
		check(AutoRTFM::IsClosed());

		AutoRTFM::PushOnCommitHandler(this, [this]
		{
			const bool bIsTransactionallyUnlocked = IsTransactionallyUnlocked();

			State.fetch_and(~(IsLockedWithinTransactionFlag | IsUnlockedWithinTransactionFlag), std::memory_order_release);

			if (bIsTransactionallyUnlocked)
			{
				FExternalMutex(State).Unlock();
			}
		});
	}

	enum class ETransactionalLockMode : bool
	{
		TransactionallyLocked = false,
		TransactionallyUnlocked = true,
	};

	inline void SetTransactionalLockMode(ETransactionalLockMode LockMode)
	{
		if (LockMode == ETransactionalLockMode::TransactionallyLocked)
		{
			State |= IsLockedWithinTransactionFlag;
			State &= ~IsUnlockedWithinTransactionFlag;
		}
		else
		{
			State |= IsUnlockedWithinTransactionFlag;
			State &= ~IsLockedWithinTransactionFlag;
		}
	}

	inline void RecordPreviousStateAndSetTransactionalLockMode(ETransactionalLockMode LockMode)
	{
		// Record the state into the write log. If an abort happens we will non-atomically
		// overwrite `State`, removing the transactional flags. This will be followed-up
		// with an atomic write in the on-abort handler to actually do the unlock though,
		// thus ensuring data integrity.
		AutoRTFM::RecordOpenWriteNoMemoryValidation(&State);

		SetTransactionalLockMode(LockMode);
	}

	inline bool HasLockTransactionallyHeldDuringCommittingOrAborting() const
	{
		// When we are running an on-commit / on-abort, we *could* not have run
		// the on-commit / on-abort handlers for the mutex yet, and so if we get
		// here we've got a mutex that is still participating in a transactionally
		// held lock state, and thus we need to access the data as if we are on
		// the transactional codepath.
		return AutoRTFM::IsCommittingOrAborting() && DoesTransactionHoldLock();
	}
};

} // UE

using FTransactionallySafeMutex = UE::FTransactionallySafeMutex;
