// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/UObjectMigrationContext.h"

#include "Serialization/Archive.h"
#include "UObject/RemoteObjectTransfer.h"
#include "UObject/UObjectThreadContext.h"

bool FUObjectMigrationContext::IsValid() const
{
	return ObjectId.IsValid() && RemoteServerId.IsValid() && OwnerServerId.IsValid() && RequestId.IsValid();
}

EObjectMigrationRecvType FUObjectMigrationContext::GetObjectMigrationRecvType(const UObjectBase* Object) const
{
	return GetObjectMigrationRecvType(FRemoteObjectId { Object });
}

EObjectMigrationRecvType FUObjectMigrationContext::GetObjectMigrationRecvType(FRemoteObjectId InObjectId) const
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	if (!ensureMsgf(IsValid(), TEXT("%hs called on an invalid MigrationContext"), __func__))
	{
		return EObjectMigrationRecvType::Invalid;
	}

	const FRemoteServerId LocalServerId = UE::RemoteObject::GetGlobalServerId();
	const bool bAlreadyOwns = UE::RemoteObject::Handle::IsOwned(InObjectId);

	const bool bPushAssignOwnership = (RequestId == UE::RemoteObject::Transfer::PushMigrationRequestId);
	if (bPushAssignOwnership)
	{
		ensureMsgf(OwnerServerId == LocalServerId,
				   TEXT("%s attempted to push-assign ownership of %s to %s but the receiving server of that request is actually %s"),
				   *RemoteServerId.ToString(), *ObjectId.ToString(), *OwnerServerId.ToString(), *LocalServerId.ToString());

		if (bAlreadyOwns)
		{
			// We were pushed an object that we already owned, so the loan has been returned to us
			return EObjectMigrationRecvType::ReturnedLoan;
		}

		// We were pushed an object that we do not already own, so we must assume ownership of it
		return EObjectMigrationRecvType::AssignedOwnership;
	}

	const bool bReturnLoan = (OwnerServerId == LocalServerId);
	if (bReturnLoan)
	{
		ensureMsgf(bAlreadyOwns,
				   TEXT("Remote Server %s sent obj %s and assumed %s owns it (but it doesn't)"),
				   *RemoteServerId.ToString(), *InObjectId.ToString(), *LocalServerId.ToString());

		// A request we must have made (a non-push) has been fulfilled that returned a loaned object back to us
		return EObjectMigrationRecvType::ReturnedLoan;
	}

	// We received an object we requested and ownership is not involved, so we are just borrowing it
	return EObjectMigrationRecvType::Borrowed;
#else
	return EObjectMigrationRecvType::Invalid;
#endif
}

EObjectMigrationSendType FUObjectMigrationContext::GetObjectMigrationSendType(const UObjectBase* Object) const
{
	return GetObjectMigrationSendType(FRemoteObjectId { Object });
}

EObjectMigrationSendType FUObjectMigrationContext::GetObjectMigrationSendType(FRemoteObjectId InObjectId) const
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	if (!ensureMsgf(IsValid(), TEXT("%hs passed an invalid MigrationContext"), __func__))
	{
		return EObjectMigrationSendType::Invalid;
	}

	const FRemoteServerId LocalServerId = UE::RemoteObject::GetGlobalServerId();
	const bool bCurrentlyOwns = UE::RemoteObject::Handle::IsOwned(InObjectId);

	const bool bPushAssignOwnership = (RequestId == UE::RemoteObject::Transfer::PushMigrationRequestId);
	if (bPushAssignOwnership)
	{
		ensureMsgf(OwnerServerId == RemoteServerId,
				   TEXT("Server %s attempted to push Object %s to Server %s which is not the Owner (%s is the owner)"),
				   *LocalServerId.ToString(), *ObjectId.ToString(), *RemoteServerId.ToString(), *OwnerServerId.ToString());

		if (bCurrentlyOwns)
		{
			// We have ownership of this object and are pushing it to the destination (reassigning the ownership)
			return EObjectMigrationSendType::ReassignOwnership;
		}

		// Send an object we don't own back to the owning server.  The fact that it was a push is irrelevant in the outcome.
		return EObjectMigrationSendType::ReturnBorrowed;
	}

	const bool bReturnBorrowed = (OwnerServerId == RemoteServerId);
	if (bReturnBorrowed)
	{
		ensureMsgf(!bCurrentlyOwns,
				   TEXT("Server %s is sending a non-push migration request for Object %s to Server %s but it actually owns the Object (this should have been a push)"),
				   *LocalServerId.ToString(), *InObjectId.ToString(), *RemoteServerId.ToString());

		// Send an object we don't own back to the owning server (it requested the object back).
		return EObjectMigrationSendType::ReturnBorrowed;
	}

	// By default we loan the object to the destination server but ownership does not change
	return EObjectMigrationSendType::Loan;
#else
	return EObjectMigrationSendType::Invalid;
#endif
}

const TCHAR* ToString(EObjectMigrationRecvType Value)
{
	switch (Value)
	{
		case EObjectMigrationRecvType::Borrowed:
			return TEXT("Borrowed");

		case EObjectMigrationRecvType::ReturnedLoan:
			return TEXT("ReturnedLoan");

		case EObjectMigrationRecvType::AssignedOwnership:
			return TEXT("AssignedOwnership");

		default:
			return TEXT("Invalid");
	}
}

const TCHAR* ToString(EObjectMigrationSendType Value)
{
	switch (Value)
	{
		case EObjectMigrationSendType::Loan:
			return TEXT("Loan");

		case EObjectMigrationSendType::ReturnBorrowed:
			return TEXT("ReturnBorrowed");

		case EObjectMigrationSendType::ReassignOwnership:
			return TEXT("ReassignOwnership");

		default:
			return TEXT("Invalid");
	}
}
