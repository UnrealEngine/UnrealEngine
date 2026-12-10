// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TimerManagerMigration.h"
#include "TimerManager.h"
#include "Algo/HeapPush.h"
#include "Algo/HeapRemoveAt.h"
#include "Engine/World.h"
#include "UObject/RemoteExecutor.h"
#include "UObject/UObjectMigrationContext.h"

DEFINE_LOG_CATEGORY_STATIC(LogTimerManagerMigration, Display, All);

/**
 * Return whether a timer of this status holds a time remaining in ExpireTime rather than an absolute expiry time.
 *
 * A timer that is not running is not measured against FTimerManager::InternalTime. Timers travel as a time remaining
 * because the clocks either side of a migration are unrelated, so these statuses need no conversion in either direction.
 */
static bool IsExpireTimeRelative(const ETimerStatus Status)
{
	return Status == ETimerStatus::Paused || Status == ETimerStatus::Pending;
}

FAutoConsoleCommandWithWorld CVarTimerManagerMigrationStats(TEXT("TimerManagerMigration.Stats"), TEXT(""), FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
{
	if (World)
	{
		FTimerManager& TimerManager = World->GetTimerManager();
		FTimerManagerMigrationStats::PrintToLog(TimerManager);
	}
}));

void FTimerManagerMigrationAccessor::Serialize(FTimerManager& TimerManager, FArchive& Ar, UObject* MigrationOwner, const FTimerHandle& LocalHandle)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	TimerManager.Migration.TimerSerialize(Ar, MigrationOwner, LocalHandle);
#endif
}

void FTimerManagerMigrationAccessor::PostMigrate(FTimerManager& TimerManager, const FUObjectMigrationContext& MigrationContext, UObject* MigrationOwner, FTimerHandle& LocalHandle, TDelegate<void(), FNotThreadSafeNotCheckedDelegateUserPolicy> const& Delegate)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	TimerManager.Migration.TimerPostMigrate(MigrationContext, MigrationOwner, LocalHandle, Delegate);
#endif
}

void FTimerManagerMigrationStats::PrintToLog(const FTimerManager& TimerManager)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	UE_LOGF(LogTimerManagerMigration, Display, "SerializedTimers: %d", TimerManager.Migration.SerializedTimers.Num());
	UE_LOGF(LogTimerManagerMigration, Display, "BorrowedObjectsToClear: %d", TimerManager.Migration.BorrowedObjectsToClear.Num());
	UE_LOGF(LogTimerManagerMigration, Display, "BorrowedObjectToTimers: %d", TimerManager.Migration.BorrowedObjectToTimers.Num());
	UE_LOGF(LogTimerManagerMigration, Display, "BorrowedTimers: %d", TimerManager.Migration.BorrowedTimers.Num());
	for (const TPair<FTimerHandle, FTimerHandle>& Pair : TimerManager.Migration.BorrowedTimers)
	{
		UE_LOGF(LogTimerManagerMigration, Display, "  %ls -> %ls", *Pair.Key.ToString(), *Pair.Value.ToString());
	}
	UE_LOGF(LogTimerManagerMigration, Display, "BorrowedObjects: %d", TimerManager.Migration.BorrowedObjects.Num());
#endif
}

FTimerManagerMigration::FTimerManagerMigration(FTimerManager* InTimerManager) :
	TimerManager(InTimerManager)
{

}

bool FTimerManagerMigration::BorrowedSetTimer(const void* MigrationOwner, FTimerHandle& OutHandle, const float Rate, const FTimerManagerTimerParameters& Parameters)
{
	// Only set timers on timer handles associated with borrowed objects that have been registered with calls to TimerPostMigrate().
	if (!BorrowedObjects.Contains(MigrationOwner))
	{
		return false;
	}

	FTimerHandle UpdateLocalHandle;

#if UE_WITH_DSTM
	UpdateLocalHandle = TimerManager->GenerateReservedHandleForTransaction();
#endif

	const float FirstDelay = Parameters.FirstDelay > 0.0f ? Parameters.FirstDelay : Rate;

	FTimerData* TimerData = TimerManager->FindTimer(UpdateLocalHandle);
	if (ensure(TimerData))
	{
		TimerData->Status = ETimerStatus::Active;
		TimerData->Rate = Rate;
		TimerData->bLoop = Parameters.bLoop;
		TimerData->bMaxOncePerFrame = Parameters.bMaxOncePerFrame;
		TimerData->ExpireTime = TimerManager->InternalTime + FirstDelay;
	}

	RegisterBorrowedTimer(MigrationOwner, UpdateLocalHandle, FTimerHandle());

	UE_LOGF(LogTimerManagerMigration, Log, "Setting timer %ls on borrowed handle", *UpdateLocalHandle.ToString());

	OutHandle = UpdateLocalHandle;
	
	return true;
}

bool FTimerManagerMigration::BorrowedPauseTimer(const FTimerHandle LocalHandle)
{
	if (!IsBorrowedTimer(LocalHandle))
	{
		return false;
	}

	// When pausing a borrowed timer, just change it's state directly. This is neccessary because
	// a borrowed timer is left out of many state tracking data structures in the timer manager
	// which make a direct call to PauseTimer() ensure and assert.

	FTimerData* TimerData = TimerManager->FindTimer(LocalHandle);
	if (ensure(TimerData))
	{
		// Mirror PauseTimer: it pauses pending timers as well as active ones, and only converts an absolute
		// ExpireTime, a pending timer already holding the time remaining that Paused expects.
		if (TimerData->Status == ETimerStatus::Active || TimerData->Status == ETimerStatus::Pending)
		{
			if (!IsExpireTimeRelative(TimerData->Status))
			{
				TimerData->ExpireTime -= TimerManager->InternalTime;
			}

			TimerData->Status = ETimerStatus::Paused;
		}
	}

	return true;
}

bool FTimerManagerMigration::BorrowedUnPauseTimer(const FTimerHandle LocalHandle)
{
	if (!IsBorrowedTimer(LocalHandle))
	{
		return false;
	}

	// When unpausing a borrowed timer, just change it's state directly. This is neccessary because
	// a borrowed timer is left out of many state tracking data structures in the timer manager
	// which make a direct call to PauseTimer() ensure and assert.

	FTimerData* TimerData = TimerManager->FindTimer(LocalHandle);
	if (ensure(TimerData))
	{
		// Mirror UnPauseTimer: it resumes into Pending rather than Active before the manager's first tick of the
		// frame, and Pending keeps the time remaining that Paused was already holding.
		if (TimerData->Status == ETimerStatus::Paused)
		{
			const ETimerStatus ResumedStatus = TimerManager->HasBeenTickedThisFrame() ? ETimerStatus::Active : ETimerStatus::Pending;

			if (!IsExpireTimeRelative(ResumedStatus))
			{
				TimerData->ExpireTime += TimerManager->InternalTime;
			}

			TimerData->Status = ResumedStatus;
		}
	}

	return true;
}

bool FTimerManagerMigration::BorrowedClearTimer(const FTimerHandle LocalHandle)
{
	// NOTE: This function doesn't stop FTimerManager::ClearTimer() from invalidating the handle being cleared
	// 		 as that happens outside the call to FTimerManager::InternalClearTimer(), regardless of there being 
	//		 a valid timer associated with that handle.

	if (!IsBorrowedTimer(LocalHandle))
	{
		return false;
	}

	// Don't call DeregisterBorrowedTimer() here because we still need the internal state in order to
	// serialize and migrate changes back to the owning server!
	//
	// Leave the timer in place, in the state InternalClearTimer leaves an owned active one in, so that a cleared
	// borrowed timer reads through FindTimer the same as a cleared owned one. Nothing reaps it on this server -
	// a borrowed timer is in none of the manager's containers - and TimerSerialize turns the status into an
	// invalidated handle so the owning server performs the clear. Use InternalFindTimer so that clearing an
	// already-cleared borrowed timer stays a no-op instead of tripping the ensure.
	FTimerData* TimerData = TimerManager->InternalFindTimer(LocalHandle);
	if (ensure(TimerData))
	{
		TimerData->Status = ETimerStatus::ActivePendingRemoval;
	}

	return true;
}

void FTimerManagerMigration::BorrowedClearAllTimers(const void* MigrationOwner)
{
	TSet<FTimerHandle>* BorrowedTimerHandles = BorrowedObjectToTimers.Find(MigrationOwner);
	if (BorrowedTimerHandles == nullptr)
	{
		return;
	}

	for (FTimerHandle& LocalHandle : *BorrowedTimerHandles)
	{
		ensure(LocalHandle.IsValid());
		FTimerHandle TempHandle = LocalHandle;
		TimerManager->ClearTimer(TempHandle);
		BorrowedObjectsToClear.Add(LocalHandle);
	}
}

void FTimerManagerMigration::TimerSerialize(FArchive& Ar, UObject* MigrationOwner, const FTimerHandle& LocalHandle)
{
	if (MigrationOwner == nullptr)
	{
		UE_LOGF(LogTimerManagerMigration, Error, "SerializeTimerHandle: Invalid owner pointer.");
		return;
	}
	
	TArray<FSerializedRemoteTimer>& ObjectSerializedTimers = SerializedTimers.FindOrAdd(MigrationOwner);

	FSerializedRemoteTimer SerializedRemoteTimer;

	if (Ar.IsSaving())
	{
		bool bShouldSerializeHandle = false;
		if (!BorrowedObjects.Contains(MigrationOwner))
		{
			// Always serialized handles on objects that aren't borrowed.
			bShouldSerializeHandle = true;
		}
		else
		{
			// Check that the owner object and timer handle passed into TimerSerialize() match a borrowed object
			// and timer handle that was recorded with TimerSerialize() and TimerPostMigrate() when received by
			// this server. This specifically catches cases where SetTimer() is called on borrowed timer handle 
			// with a delegate that either has no bound object (e.g. a lambda) or a bound object that differs
			// from the borrowed object.
			//
			// All timer handles should be checked except those that have never been initialized or used.
			if (LocalHandle.GetIndex() > 0 || LocalHandle.GetSerialNumber() > 0)
			{
				if (TSet<FTimerHandle>* BorrowedTimerHandles = BorrowedObjectToTimers.Find(MigrationOwner))
				{
					FTimerHandle TempActiveLocalHandle = CreateTempValidHandle(LocalHandle);
					bShouldSerializeHandle = BorrowedTimerHandles->Contains(TempActiveLocalHandle);
				}

				UE_CLOGF(!bShouldSerializeHandle, LogTimerManagerMigration, Error, "Timer handle %ls is not associated internally with object. Serializing timer as an invalid timer.", *LocalHandle.ToString());
			}
		}

		FTimerHandle LocalHandleToUse = bShouldSerializeHandle ? LocalHandle : FTimerHandle();

		// Check that the local handle still refers to a timer. Calls to ClearTimer() normally invalidate the source timer handle
		// so LocalHandle would be invalid, but calls to ClearAllTimers() won't invalidate it, and neither does a timer expiring
		// or being cleared while active. FTimerHandle::IsValid only reports whether the handle was ever set, so the lookup is
		// what establishes that the timer is still there, and only a handle that resolves may go out as a live one.
		FTimerHandle ValidatedLocalHandle = LocalHandleToUse;
		if (BorrowedObjectsToClear.Contains(LocalHandle) || TimerManager->FindTimer(ValidatedLocalHandle) == nullptr)
		{
			ValidatedLocalHandle.Invalidate();
		}

		SerializedRemoteTimer.RemoteHandle = ValidatedLocalHandle;

		if (!GetBorrowedTimerOwnerHandle(LocalHandleToUse, SerializedRemoteTimer.OwnerHandle))
		{
			if (UE::RemoteObject::Handle::IsOwned(MigrationOwner))
			{
				UE_CLOGF(LocalHandleToUse.IsValid(), LogTimerManagerMigration, Log, "TimerSerialize: Assuming timer is owned by the local server. LocalHandle=%ls ValidatedLocalHandle=%ls",
						 *LocalHandleToUse.ToString(),
						 *ValidatedLocalHandle.ToString());

				SerializedRemoteTimer.OwnerHandle = ValidatedLocalHandle;
			}
		}

		// If a timer is not valid then it is either uninitialized and never been used or was invalidated. In both cases
		// the timer data doesn't need to be serialized because it's not needed by the receiving end.
		if (const FTimerData* TimerDataPtr = TimerManager->FindTimer(ValidatedLocalHandle))
		{
			const FTimerData& TimerData = *TimerDataPtr;

			// Since each server might have a different value for TimerManager->InternalTime we can't just serialize out the
			// exact value of TimerData.ExpireTime. Instead, we subtract InternalTime where neccessary and just send the time
			// remaining.
			//
			// REMEMBER: The server that owns the timer also owns it's time remaining and will ignore any time remaining values
			// from returned loaned timers. This means that if a paused timer is loaned out, has X seconds remaining, and is
			// unpaused on a remote server, it will still have X seconds remaining when returning an unpaused.
			SerializedRemoteTimer.TimeRemaining = TimerData.ExpireTime;
			if (!IsExpireTimeRelative(TimerData.Status))
			{
				SerializedRemoteTimer.TimeRemaining -= TimerManager->InternalTime;
			}

			SerializedRemoteTimer.TimerData.Status = static_cast<uint8>(TimerData.Status);
			SerializedRemoteTimer.TimerData.Rate = TimerData.Rate;
			SerializedRemoteTimer.TimerData.bLoop = TimerData.bLoop;
			SerializedRemoteTimer.TimerData.bMaxOncePerFrame = TimerData.bMaxOncePerFrame;
		}

		Ar << SerializedRemoteTimer;

		UE_LOGF(LogTimerManagerMigration, Log, "TimerSerialize: Writing MigrationOwner=%ls LocalHandle=%ls ValidatedLocalHandle=%ls RemoteHandle=%ls OwnerHandle=%ls TimerStatus=%d TimerRemaining=%f",
				*GetNameSafe(MigrationOwner),
				*LocalHandle.ToString(),
				*ValidatedLocalHandle.ToString(),
				*SerializedRemoteTimer.RemoteHandle.ToString(),
				*SerializedRemoteTimer.OwnerHandle.ToString(),
				static_cast<uint32>(SerializedRemoteTimer.TimerData.Status),
				SerializedRemoteTimer.TimeRemaining);
	}
	else if (Ar.IsLoading())
	{
		Ar << SerializedRemoteTimer;
		
		UE_LOGF(LogTimerManagerMigration, Log, "TimerSerialize: Reading MigrationOwner=%ls LocalHandle=%ls RemoteHandle=%ls TimerStatus=%d",
				*GetNameSafe(MigrationOwner),
				*LocalHandle.ToString(),
				*SerializedRemoteTimer.RemoteHandle.ToString(),
				static_cast<uint32>(SerializedRemoteTimer.TimerData.Status));
	}
	
	// Queue up the remote timer for processing in PostMigrate() by ProcessRemoteTimerHandle().
	ObjectSerializedTimers.Add(MoveTemp(SerializedRemoteTimer));
}

void FTimerManagerMigration::TimerPostMigrate(const FUObjectMigrationContext& MigrationContext, UObject* MigrationOwner, FTimerHandle& LocalHandle, TDelegate<void(), FNotThreadSafeNotCheckedDelegateUserPolicy> const& Delegate)
{
	if (MigrationOwner == nullptr)
	{
		UE_LOGF(LogTimerManagerMigration, Error, "TimerPostMigrate: Invalid migration owner pointer.");
		return;
	}

	TArray<FSerializedRemoteTimer>* ObjectSerializedTimers = SerializedTimers.Find(MigrationOwner);
	if (ObjectSerializedTimers == nullptr)
	{
		UE_LOGF(LogTimerManagerMigration, Error, "TimerPostMigrate: No serialized timers found for %ls", *MigrationOwner->GetName());
		return;
	}

	if (ObjectSerializedTimers->IsEmpty())
	{
		UE_LOGF(LogTimerManagerMigration, Error, "TimerPostMigrate: Serialized timer queue for %ls is empty", *MigrationOwner->GetName());
		return;
	}

	FSerializedRemoteTimer SerializedRemoteTimer = (*ObjectSerializedTimers)[0];
	ObjectSerializedTimers->RemoveAt(0);

	if (ObjectSerializedTimers->IsEmpty())
	{
		SerializedTimers.Remove(MigrationOwner);
	}

	const FTimerHandle RemoteHandle = SerializedRemoteTimer.RemoteHandle;
	const FTimerHandle OwnerHandle = SerializedRemoteTimer.OwnerHandle;

	if (MigrationContext.MigrationSide == EObjectMigrationSide::Send)
	{
		EObjectMigrationSendType SendType = MigrationContext.GetObjectMigrationSendType(MigrationOwner);

		UE_LOGF(LogTimerManagerMigration, Log, "TimerPostMigrate: Send LocalHandle=%ls RemoteHandle=%ls OwnerHandle=%ls MigrationOwner=%ls SendType=%ls",
				*LocalHandle.ToString(),
				*RemoteHandle.ToString(),
				*OwnerHandle.ToString(),
				*MigrationOwner->GetName(),
				ToString(SendType));

		switch (SendType)
		{
			case EObjectMigrationSendType::Loan:
				ProcessRemoteTimerHandle_Send_Loan(MigrationOwner, LocalHandle, SerializedRemoteTimer);
				break;
			case EObjectMigrationSendType::ReturnBorrowed:
				ProcessRemoteTimerHandle_Send_ReturnBorrowed(MigrationOwner, LocalHandle);
				break;
			case EObjectMigrationSendType::ReassignOwnership:
				ProcessRemoteTimerHandle_Send_ReassignOwnership(MigrationOwner, LocalHandle);
				break;
			case EObjectMigrationSendType::ReassignBorrowed:
				ProcessRemoteTimerHandle_Send_ReassignBorrowed(MigrationOwner, LocalHandle);
				break;
			default:
				ensure(0);
		}
	}
	else if (MigrationContext.MigrationSide == EObjectMigrationSide::Receive)
	{
		EObjectMigrationRecvType RecvType = MigrationContext.GetObjectMigrationRecvType(MigrationOwner);

		UE_LOGF(LogTimerManagerMigration, Log, "TimerPostMigrate: Recv LocalHandle=%ls RemoteHandle=%ls OwnerHandle=%ls MigrationOwner=%ls RecvType=%ls",
				*LocalHandle.ToString(),
				*RemoteHandle.ToString(),
				*OwnerHandle.ToString(),
				*MigrationOwner->GetName(),
				ToString(RecvType));

		FTimerHandle UpdatedLocalHandle;

		// IMPORTANT: When receiving a timer handle, it's assumed the local timer handle is in an undefined state so don't pass it
		//			  into the functions below. The reason it's undefined could be that it's not been initialized (i.e. receiving it
		//			  for the first time), or the value may have changed when loaned out to another server.

		switch (RecvType)
		{
			case EObjectMigrationRecvType::Borrowed:
				UpdatedLocalHandle = ProcessRemoteTimerHandle_Recv_Borrowed(MigrationOwner, SerializedRemoteTimer);
				break;
			case EObjectMigrationRecvType::ReturnedLoan:
				UpdatedLocalHandle = ProcessRemoteTimerHandle_Recv_ReturnedLoan(SerializedRemoteTimer, Delegate);
				break;
			case EObjectMigrationRecvType::AssignedOwnership:
				UpdatedLocalHandle = ProcessRemoteTimerHandle_Recv_AssignedOwnership(SerializedRemoteTimer, Delegate);
				break;
			default:
				ensure(0);
		};

		// Update the value of the local timer handle.
		LocalHandle = UpdatedLocalHandle;
	}
}

void FTimerManagerMigration::ProcessRemoteTimerHandle_Send_Loan(const void* MigrationOwner, const FTimerHandle LocalHandle, const FSerializedRemoteTimer& RemoteTimer)
{

}

void FTimerManagerMigration::ProcessRemoteTimerHandle_Send_ReturnBorrowed(const void* MigrationOwner, const FTimerHandle LocalHandle)
{
	BorrowedObjects.Remove(MigrationOwner);

	// Always deregister a borrowed timer, even if it's invalid.
	DeregisterBorrowedTimer(MigrationOwner, LocalHandle);

	if (!LocalHandle.IsValid())
	{
		return;
	}

	AutoRTFM::OnCommit([this, LocalHandle]()
	{
		// A timer cleared earlier in this transaction is ActivePendingRemoval and needs removal.
		FTimerData* TimerData = TimerManager->InternalFindTimer(LocalHandle);
		if (ensureMsgf(TimerData, TEXT("Cannot find timer handle %ls"), *LocalHandle.ToString()))
		{
			UnregisterDepartingTimer(LocalHandle, *TimerData);
			TimerManager->RemoveTimer(LocalHandle);
		}
	});
}

void FTimerManagerMigration::ProcessRemoteTimerHandle_Send_ReassignOwnership(const void* MigrationOwner, const FTimerHandle LocalHandle)
{
	// Always deregister a borrowed timer, even if it's invalid.
	DeregisterBorrowedTimer(MigrationOwner, LocalHandle);

	if (!LocalHandle.IsValid())
	{
		return;
	}

	AutoRTFM::OnCommit([this, LocalHandle]()
	{
		// A timer cleared earlier in this transaction is ActivePendingRemoval and needs removal.
		FTimerData* TimerData = TimerManager->InternalFindTimer(LocalHandle);
		if (ensureMsgf(TimerData, TEXT("Cannot find timer handle %ls"), *LocalHandle.ToString()))
		{
			UnregisterDepartingTimer(LocalHandle, *TimerData);
			TimerManager->RemoveTimer(LocalHandle);
		}
	});
}

void FTimerManagerMigration::ProcessRemoteTimerHandle_Send_ReassignBorrowed(const void* MigrationOwner, const FTimerHandle LocalHandle)
{
	BorrowedObjects.Remove(MigrationOwner);
	
	// Always deregister a borrowed timer, even if it's invalid.
	DeregisterBorrowedTimer(MigrationOwner, LocalHandle);

	if (!LocalHandle.IsValid())
	{
		return;
	}

	AutoRTFM::OnCommit([this, LocalHandle]()
	{
		// A timer cleared earlier in this transaction is ActivePendingRemoval and needs removal.
		FTimerData* TimerData = TimerManager->InternalFindTimer(LocalHandle);
		if (ensureMsgf(TimerData, TEXT("Cannot find timer handle %ls"), *LocalHandle.ToString()))
		{
			UnregisterDepartingTimer(LocalHandle, *TimerData);
			TimerManager->RemoveTimer(LocalHandle);
		}
	});
}

FTimerHandle FTimerManagerMigration::ProcessRemoteTimerHandle_Recv_Borrowed(const void* MigrationOwner, const FSerializedRemoteTimer& SerializedRemoteTimer)
{
	// Always register the borrowed object, even if none of it's handles are valid.
	BorrowedObjects.Add(MigrationOwner);

	// Ignore timers that were invalid (i.e. not set) on the remote server. Check both the remote and owner 
	// handles to truely catch timers that haven't ever been set.
	if (!SerializedRemoteTimer.RemoteHandle.IsValid() && !SerializedRemoteTimer.OwnerHandle.IsValid())
	{
		return FTimerHandle();
	}

	FTimerHandle UpdatedLocalHandle;

#if UE_WITH_DSTM
	UpdatedLocalHandle = TimerManager->GenerateReservedHandleForTransaction();
#endif

	// It's assumed that when borrowing a timer, all of the public timer manager functions
	// that accept a timer handle should work but the timer shouldn't tick and execute.
	//
	// In order to try guarentee that assumption, the timer is added to the internal timers
	// array but not to any of the data structures used to track timer state and state changes
	// (e.g. the active heap, pending arrays and paused arrays).
	//
	// The timer handle on this server for the timer will *NOT* be the same as the timer handle
	// on the remote server.
	SetupTimerData(UpdatedLocalHandle, SerializedRemoteTimer);

	RegisterBorrowedTimer(MigrationOwner, UpdatedLocalHandle, SerializedRemoteTimer.OwnerHandle);

	// If the remote timer handle was cleared, clear the borrowed timer too so that it keeps the clear
	// state when returning back to the owning server.
	if (!SerializedRemoteTimer.RemoteHandle.IsValid())
	{
		TimerManager->ClearTimer(UpdatedLocalHandle);
	}

	UE_LOGF(LogTimerManagerMigration, Log, "ProcessRemoteTimerHandle_Recv_Borrowed: Registering borrowed timer %ls.", *UpdatedLocalHandle.ToString());

	return UpdatedLocalHandle;
}

FTimerHandle FTimerManagerMigration::ProcessRemoteTimerHandle_Recv_ReturnedLoan(const FSerializedRemoteTimer& SerializedRemoteTimer, TDelegate<void(), FNotThreadSafeNotCheckedDelegateUserPolicy> const& Delegate)
{
	ETimerStatus CastRemoteStatus = static_cast<ETimerStatus>(SerializedRemoteTimer.TimerData.Status);

	// Neither handle valid means the sending server had no timer to describe, so there is nothing to reconcile. The
	// status must not be consulted in that case: TimerSerialize leaves the snapshot zeroed, which reads back as
	// Pending rather than as an absence.
	if (!SerializedRemoteTimer.OwnerHandle.IsValid() && !SerializedRemoteTimer.RemoteHandle.IsValid())
	{
		return FTimerHandle();
	}

	// Check for ClearTimer() being called on a loaned valid timer.
	if (SerializedRemoteTimer.OwnerHandle.IsValid() && !SerializedRemoteTimer.RemoteHandle.IsValid())
	{
		UE_LOGF(LogTimerManagerMigration, Log, "ProcessRemoteTimerHandle_Recv_ReturnedLoan: Clearing local timer %ls", *SerializedRemoteTimer.OwnerHandle.ToString());
		FTimerHandle TempLocalHandle = SerializedRemoteTimer.OwnerHandle;
		TimerManager->ClearTimer(TempLocalHandle);
		return FTimerHandle();
	}

	// Check for SetTimer() being called on a loaned invalid timer.
	else if (!SerializedRemoteTimer.OwnerHandle.IsValid() && SerializedRemoteTimer.RemoteHandle.IsValid())
	{
		FTimerHandle UpdatedLocalHandle;

#if UE_WITH_DSTM
		UpdatedLocalHandle = TimerManager->GenerateReservedHandleForTransaction();

		AutoRTFM::OnCommit([this, UpdatedLocalHandle, SerializedRemoteTimer, Delegate]()
		{
			FTimerData* TimerData = SetupTimerData(UpdatedLocalHandle, SerializedRemoteTimer);
			if (!ensureMsgf(TimerData, TEXT("Recv_ReturnedLoan: reserved timer %ls no longer resolves at commit time."), *UpdatedLocalHandle.ToString()))
			{
				return;
			}

			TimerData->bRequiresDelegate = true;
			TimerData->TimerDelegate = Delegate;

			// Mirror AddTimer: a timer with no ObjectToTimers entry is invisible to ClearAllTimersForObject.
			if (const void* TimerIndicesByObjectKey = TimerData->TimerDelegate.GetBoundObject())
			{
				TimerData->TimerIndicesByObjectKey = TimerIndicesByObjectKey;
				TimerManager->AddObjectToTimers(UpdatedLocalHandle, TimerIndicesByObjectKey);
			}

			RegisterReceivedTimer(UpdatedLocalHandle, *TimerData);

			UE_LOGF(LogTimerManagerMigration, Log, "ProcessRemoteTimerHandle_Recv_ReturnedLoan: Registering new timer %ls with %d status and %f time remaining for remote timer %ls",
				*UpdatedLocalHandle.ToString(), 
				SerializedRemoteTimer.TimerData.Status,
				SerializedRemoteTimer.TimeRemaining,
				*SerializedRemoteTimer.RemoteHandle.ToString());
		});
#endif

		return UpdatedLocalHandle;
	}

	// Check for PauseTimer() being called on the loaned timer.
	else if (CastRemoteStatus  == ETimerStatus::Paused)
	{
		FTimerData* TimerData = TimerManager->FindTimer(SerializedRemoteTimer.OwnerHandle);
		if (!ensure(TimerData))
		{
			return FTimerHandle();
		}

		// Hand each status to PauseTimer as it stands. It already handles all three, and its executing branch is the
		// only thing that clears CurrentlyExecutingTimer for a timer Tick is part way through.
		//
		// ActivePendingRemoval is excluded on purpose: PauseTimer would add it to the paused set without taking it
		// off the active heap, leaving it in both. It is a cleared timer that Tick is about to reap anyway.
		if (TimerData->Status == ETimerStatus::Active
			|| TimerData->Status == ETimerStatus::Executing
			|| TimerData->Status == ETimerStatus::Pending)
		{
			UE_LOGF(LogTimerManagerMigration, Log, "ProcessRemoteTimerHandle_Recv_ReturnedLoan: Pausing timer %ls", *SerializedRemoteTimer.OwnerHandle.ToString());
			TimerManager->PauseTimer(SerializedRemoteTimer.OwnerHandle);
		}
		else
		{
			UE_LOGF(LogTimerManagerMigration, Log, "ProcessRemoteTimerHandle_Recv_ReturnedLoan: Not pausing timer %ls because the local status is %d", 
					*SerializedRemoteTimer.OwnerHandle.ToString(), 
					static_cast<uint8>(TimerData->Status));
		}

		return SerializedRemoteTimer.OwnerHandle;
	}

	// Check for UnPauseTimer() being called on the loaned timer. Mimic UnPauseTimer for Pending Timers.
	else if (CastRemoteStatus == ETimerStatus::Active || CastRemoteStatus == ETimerStatus::Pending)
	{
		FTimerData* TimerData = TimerManager->FindTimer(SerializedRemoteTimer.OwnerHandle);
		if (!ensure(TimerData))
		{
			return FTimerHandle();
		}

		if (TimerData->Status == ETimerStatus::Paused)
		{
			// Resume through UnPauseTimer rather than by copying the status that arrived, because whether the
			// timer belongs in the active heap or the pending set is a question about this server's own tick.
			UE_LOGF(LogTimerManagerMigration, Log, "ProcessRemoteTimerHandle_Recv_ReturnedLoan: Resuming timer %ls", *SerializedRemoteTimer.OwnerHandle.ToString());
			TimerManager->UnPauseTimer(SerializedRemoteTimer.OwnerHandle);
		}
		else
		{
			UE_LOGF(LogTimerManagerMigration, Log, "ProcessRemoteTimerHandle_Recv_ReturnedLoan: No state change to running timer %ls", *SerializedRemoteTimer.OwnerHandle.ToString());
		}

		return SerializedRemoteTimer.OwnerHandle;
	}

	UE_LOGF(LogTimerManagerMigration, Log, "ProcessRemoteTimerHandle_Recv_ReturnedLoan: No state change for timer %ls (RemoteStatus=%d)", *SerializedRemoteTimer.OwnerHandle.ToString(), SerializedRemoteTimer.TimerData.Status);

	return SerializedRemoteTimer.OwnerHandle;
}

FTimerHandle FTimerManagerMigration::ProcessRemoteTimerHandle_Recv_AssignedOwnership(const FSerializedRemoteTimer& SerializedRemoteTimer, TDelegate<void(), FNotThreadSafeNotCheckedDelegateUserPolicy> const& Delegate)
{
	FTimerHandle UpdatedLocalHandle = FTimerHandle();

	if (!SerializedRemoteTimer.RemoteHandle.IsValid())
	{
		return UpdatedLocalHandle;
	}

	// When this server acquires ownership of a timer it will be fully injected into the timer manager
	// so that all timer manager public functions that accept a timer handle will work, and the timer
	// will tick and execute. It's assumed the timer will be cleared from the rempote server that is 
	// relinquishing ownership.
	//
	// The timer handle on this server for the timer will *NOT* be the same as the timer handle
	// on the remote server.

#if UE_WITH_DSTM
	UpdatedLocalHandle = TimerManager->GenerateReservedHandleForTransaction();

	AutoRTFM::OnCommit([this, UpdatedLocalHandle, SerializedRemoteTimer, Delegate]()
	{
		FTimerData* TimerData = SetupTimerData(UpdatedLocalHandle, SerializedRemoteTimer);
		if (!ensureMsgf(TimerData, TEXT("Recv_AssignedOwnership: reserved timer %ls no longer resolves at commit time."), *UpdatedLocalHandle.ToString()))
		{
			return;
		}

		TimerData->bRequiresDelegate = true;
		TimerData->TimerDelegate = Delegate;

		// Mirror AddTimer: a timer with no ObjectToTimers entry is invisible to ClearAllTimersForObject.
		if (const void* TimerIndicesByObjectKey = TimerData->TimerDelegate.GetBoundObject())
		{
			TimerData->TimerIndicesByObjectKey = TimerIndicesByObjectKey;
			TimerManager->AddObjectToTimers(UpdatedLocalHandle, TimerIndicesByObjectKey);
		}

		RegisterReceivedTimer(UpdatedLocalHandle, *TimerData);

		UE_LOGF(LogTimerManagerMigration, Log, "ProcessRemoteTimerHandle_Recv_AssignedOwnership: Registering owned timer %ls with %d status and %f time remaining for remote timer %ls",
				*UpdatedLocalHandle.ToString(),
				SerializedRemoteTimer.TimerData.Status,
				SerializedRemoteTimer.TimeRemaining,
				*SerializedRemoteTimer.RemoteHandle.ToString());
	});
#endif

	return UpdatedLocalHandle;
}

void FTimerManagerMigration::RegisterBorrowedTimer(const void* MigrationOwner, FTimerHandle LocalHandle, const FTimerHandle OwnerHandle)
{
	UE_LOGF(LogTimerManagerMigration, Log, "RegisterBorrowedTimer: LocalHandle=%ls OwnerHandle=%ls",
			*LocalHandle.ToString(),
			*OwnerHandle.ToString());
	
	ensure(LocalHandle.IsValid());
	ensure(!BorrowedTimers.Contains(LocalHandle));

	BorrowedTimers.Add(LocalHandle, OwnerHandle);

	TSet<FTimerHandle>& BorrowedTimerHandles = BorrowedObjectToTimers.FindOrAdd(MigrationOwner);
	BorrowedTimerHandles.Add(LocalHandle);
}

void FTimerManagerMigration::DeregisterBorrowedTimer(const void* MigrationOwner, FTimerHandle LocalHandle)
{
	UE_LOGF(LogTimerManagerMigration, Log, "DeregisterBorrowedTimer: LocalHandle=%ls", *LocalHandle.ToString());

	if (IsBorrowedTimer(LocalHandle))
	{
		// Convert the local handle to one that is considered valid. This covers cases where a borrowed handle has
		// been invalidated but still needs to be removed from internal data structures that store the handle as 
		// a valid handle.
		const FTimerHandle TempValidLocalHandle = CreateTempValidHandle(LocalHandle);

		BorrowedTimers.Remove(TempValidLocalHandle);
		BorrowedObjectsToClear.Remove(TempValidLocalHandle);

		TSet<FTimerHandle>* BorrowedTimerHandles = BorrowedObjectToTimers.Find(MigrationOwner);
		if (BorrowedTimerHandles)
		{
			ensure(BorrowedTimerHandles->Contains(TempValidLocalHandle));
			ensure(TempValidLocalHandle.IsValid());
			BorrowedTimerHandles->Remove(TempValidLocalHandle);

			if (BorrowedTimerHandles->Num() == 0)
			{
				BorrowedObjectToTimers.Remove(MigrationOwner);
			}
		}
	}
}

bool FTimerManagerMigration::IsBorrowedTimer(FTimerHandle LocalHandle)
{
	// Convert the local handle to one that is considered valid. This covers cases where a borrowed handle has
	// been invalidated but still needs to know that it was borrowed.
	FTimerHandle TempValidLocalHandle = CreateTempValidHandle(LocalHandle);

	return BorrowedTimers.Contains(TempValidLocalHandle);
}

bool FTimerManagerMigration::GetBorrowedTimerOwnerHandle(FTimerHandle LocalHandle, FTimerHandle& OutOwnerHandle)
{
	// Convert the local handle to one that is considered valid. This covers cases where a borrowed handle has
	// been invalidated but still needs to return the associated owning handle.
	FTimerHandle TempValidLocalHandle = CreateTempValidHandle(LocalHandle);

	FTimerHandle* OwnerHandle = BorrowedTimers.Find(TempValidLocalHandle);
	
	if (OwnerHandle)
	{
		OutOwnerHandle = *OwnerHandle;
		return true;
	}

	return false;
}

FTimerData* FTimerManagerMigration::SetupTimerData(const FTimerHandle Handle, const FSerializedRemoteTimer& RemoteTimer)
{
	FTimerData* TimerData = TimerManager->FindTimer(Handle);
	if (ensure(TimerData))
	{
		TimerData->Status = static_cast<ETimerStatus>(RemoteTimer.TimerData.Status);
		TimerData->Rate = RemoteTimer.TimerData.Rate;
		TimerData->bLoop = RemoteTimer.TimerData.bLoop;
		TimerData->bMaxOncePerFrame = RemoteTimer.TimerData.bMaxOncePerFrame;
		
		// Executing describes a Tick in progress on the sending server. Nothing is executing here, and an Executing
		// status with no matching CurrentlyExecutingTimer is a state the timer manager asserts on.
		if (TimerData->Status == ETimerStatus::Executing)
		{
			TimerData->Status = ETimerStatus::Active;
		}

		TimerData->ExpireTime = RemoteTimer.TimeRemaining;
		if (!IsExpireTimeRelative(TimerData->Status))
		{
			TimerData->ExpireTime += TimerManager->InternalTime;
		}
	}
	return TimerData;
}

void FTimerManagerMigration::RegisterReceivedTimer(const FTimerHandle LocalHandle, FTimerData& TimerData)
{
	switch (TimerData.Status)
	{
		case ETimerStatus::Paused:
			TimerManager->PausedTimerSet.Add(LocalHandle);
			break;

		case ETimerStatus::Pending:
			TimerManager->PendingTimerSet.Add(LocalHandle);
			break;

		case ETimerStatus::Active:
		case ETimerStatus::ActivePendingRemoval:
			// ActivePendingRemoval belongs on the heap like an active timer: it is a timer cleared before it
			// migrated, and the push is what leaves the clear here for Tick to act on.
			TimerManager->ActiveTimerHeap.Add(LocalHandle);
			Algo::HeapPush(TimerManager->ActiveTimerHeap, FTimerHeapOrder(TimerManager->Timers));
			break;

		default:
			// Executing is normalized away by SetupTimerData, and ReservedForTransaction is a slot reservation that
			// should never reach the wire.
			ensureMsgf(false, TEXT("Received timer %ls with a status that cannot be registered (%d)"),
					*LocalHandle.ToString(),
					static_cast<uint8>(TimerData.Status));
			break;
	}
}

void FTimerManagerMigration::UnregisterDepartingTimer(const FTimerHandle LocalHandle, const FTimerData& TimerData)
{
	switch (TimerData.Status)
	{
		case ETimerStatus::Active:
		case ETimerStatus::ActivePendingRemoval:
		{
			// Remove through the heap API. TArray::Remove preserves array order, not heap order.
			const int32 HeapIndex = TimerManager->ActiveTimerHeap.Find(LocalHandle);
			if (HeapIndex != INDEX_NONE)
			{
				Algo::HeapRemoveAt(TimerManager->ActiveTimerHeap, HeapIndex, FTimerHeapOrder(TimerManager->Timers));
				TimerManager->ActiveTimerHeap.Pop(EAllowShrinking::No);
			}
			break;
		}

		case ETimerStatus::Paused:
			TimerManager->PausedTimerSet.Remove(LocalHandle);
			break;

		case ETimerStatus::Pending:
			TimerManager->PendingTimerSet.Remove(LocalHandle);
			break;

		case ETimerStatus::Executing:
			// Tick is part way through this timer and still holds its handle, so leaving it set would point the next
			// lookup at whatever reuses the slot. Only this timer's own execution may be cancelled: a borrowed timer
			// can carry an Executing status while a different timer is the one actually running.
			if (TimerManager->CurrentlyExecutingTimer == LocalHandle)
			{
				TimerManager->CurrentlyExecutingTimer.Invalidate();
			}
			break;

		default:
			break;
	}
}

FTimerHandle FTimerManagerMigration::CreateTempValidHandle(FTimerHandle LocalTimerHandle)
{
	FTimerHandle TempValidHandle;
	TempValidHandle.SetIndexAndSerialNumber(LocalTimerHandle.GetIndex(), LocalTimerHandle.GetSerialNumber());
	return TempValidHandle;
}
