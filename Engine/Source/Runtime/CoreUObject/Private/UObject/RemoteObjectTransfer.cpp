// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/RemoteObjectTransfer.h"
#include "GenericPlatform/GenericPlatformStackWalk.h"
#include "UObject/RemoteObjectPrivate.h"
#include "UObject/RemoteObjectSerialization.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Class.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "UObject/RemoteObject.h"
#include "UObject/RemoteObjectPrivate.h"
#include "UObject/ObjectHandlePrivate.h"
#include "UObject/UObjectHash.h"
#include "HAL/CriticalSection.h"
#include "AutoRTFM/AutoRTFM.h"
#include "Templates/Atomic.h"

namespace UE::RemoteObject::Transfer
{
const FRemoteServerId DatabaseId(0x3ff);

TDelegate<void(FRemoteTransactionId /*RequestId*/, FRemoteWorkPriority /*RequestPriority*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*CurrentOwnerServerId*/, FRemoteServerId /*DestinationServerId*/)> RequestRemoteObjectDelegate;
TDelegate<void(FRemoteTransactionId /*RequestId*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DestinationServerId*/, FRemoteServerId /*OwnerServerId*/, FRemoteServerId /*PhysicsId*/, FRemoteObjectData& /*ObjectData*/)> RemoteObjectTransferDelegate;
TDelegate<void(FRemoteTransactionId /*RequestId*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DestinationServerId*/)> RemoteObjectDeniedTransferDelegate;

TMulticastDelegate<void(const FRemoteObjectData& /*ObjectData*/, FRemoteServerId /*RemoteServerId*/, EObjectMigrationFlags /*MigrationFlags*/)> OnObjectDataSentDelegate;
TMulticastDelegate<void(const TSet<UObject*>& /*MigratedObjects*/, FRemoteServerId /*RemoteServerId*/, EObjectMigrationFlags /*MigrationFlags*/)> OnObjectsSentDelegate;
TMulticastDelegate<void(const FRemoteObjectData& /*ObjectData*/, FRemoteServerId /*RemoteServerId*/, EObjectMigrationFlags /*MigrationFlags*/)> OnObjectDataReceivedDelegate;
TMulticastDelegate<void(const TArray<UObject*>& /*MigratedObjects*/, FRemoteServerId /*RemoteServerId*/, EObjectMigrationFlags /*MigrationFlags*/)> OnObjectsReceivedDelegate;
TMulticastDelegate<void(FRemoteTransactionId /*RequestId*/, FRemoteObjectId /*ObjectId*/)> OnObjectTouchedDelegate;

TDelegate<void(FRemoteTransactionId /*RequestId*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DatabaseId*/, FRemoteServerId /*OwnerServerId*/, FRemoteServerId /*PhysicsId*/, FRemoteObjectData& /*ObjectData*/)> StoreRemoteObjectDataDelegate;
TDelegate<void(FRemoteTransactionId /*RequestId*/, FRemoteWorkPriority /*RequestPriority*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DatabaseId*/, FRemoteServerId /*DestinationServerId*/)> RestoreRemoteObjectDataDelegate;

UObject* MigrateObjectFromObjectData(FRemoteServerId OwnerServerId, FRemoteServerId PhysicsId, FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId, EObjectMigrationFlags ObjectFlags);

/**
 * Remote object transfer queue. 
 * Queued requests (both send and receive) are processed on the game thread since some systems (like RPCs) that are used for transfering object data are GT-only
 */

class FRemoteObjectRequest
{
public:
	FRemoteTransactionId RequestId;
	FRemoteWorkPriority Priority;

	TArray<FRemoteObjectId> RequiredObjects;
	TArray<FRemoteObjectId> RequiredObjectsCanonicalRoot;

	FRemoteTransactionId GetRequestId() const { return RequestId; }
	FRemoteWorkPriority GetPriority() const { return Priority; }
};

class FRemoteObjectTransferQueue : public FRemoteSubsystem<FRemoteObjectRequest>
{
	// these are objects that we have outstanding requests for (across all requests)
	TArray<FRemoteObjectId> PendingObjectRequests;

public:
	const TCHAR* NameForDebug() final { return TEXT("RemoteObjectTransferQueue"); }

	void BeginRequest() final
	{
	}

	void Tick() final
	{
		using namespace UE::RemoteObject::Private;
		using namespace UE::RemoteObject::Handle;
		using namespace UE::RemoteObject::Serialization;

		check(ActiveRequest->RequiredObjects.Num() == ActiveRequest->RequiredObjectsCanonicalRoot.Num());

		UE_LOG(LogRemoteObject, VeryVerbose, TEXT("\t%d required objs (%d pending requests):"), ActiveRequest->RequiredObjects.Num(), PendingObjectRequests.Num());
		for (int32 RequiredObjectIndex = 0; RequiredObjectIndex < ActiveRequest->RequiredObjects.Num(); RequiredObjectIndex++)
		{
			FRemoteObjectId RequiredObjectId = ActiveRequest->RequiredObjects[RequiredObjectIndex];
			FRemoteObjectId CanonicalObjectId = ActiveRequest->RequiredObjectsCanonicalRoot[RequiredObjectIndex];
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("\t\t%s [root %s] %s"), *RequiredObjectId.ToString(), *CanonicalObjectId.ToString(), Handle::IsRemote(RequiredObjectId) ? TEXT("<remote>") : TEXT("<local>"));
		}

		// send the requests... slowly for now (to avoid straining the network subsystem)
		for (int32 RequiredObjectIndex = 0; RequiredObjectIndex < ActiveRequest->RequiredObjects.Num(); RequiredObjectIndex++)
		{
			if (PendingObjectRequests.Num() >= 5)
			{
				break;
			}

			FRemoteObjectId RequiredObjectId = ActiveRequest->RequiredObjects[RequiredObjectIndex];
			FRemoteObjectId RequiredCanonicalRootObjectId = ActiveRequest->RequiredObjectsCanonicalRoot[RequiredObjectIndex];
			
			FRemoteObjectId ObjectIdToRequest = RequiredCanonicalRootObjectId.IsValid() ? RequiredCanonicalRootObjectId : RequiredObjectId;

			if (Handle::IsRemote(ObjectIdToRequest))
			{
				if (PendingObjectRequests.Find(ObjectIdToRequest) == INDEX_NONE)
				{
					// find the highest priority request that needs this object
					FRemoteObjectRequest* HighestPriorityRequest = ActiveRequest;

					for (int32 RequestIndex = 0; RequestIndex < GetRequestCount(); RequestIndex++)
					{
						FRemoteObjectRequest* ExistingRequest = GetRequestByIndex(RequestIndex);

						bool bFoundObject =
							(ExistingRequest->RequiredObjectsCanonicalRoot.Find(ObjectIdToRequest) != INDEX_NONE) ||
							(ExistingRequest->RequiredObjects.Find(ObjectIdToRequest) != INDEX_NONE);

						if (bFoundObject)
						{
							if (IsHigherPriority(ExistingRequest->Priority, HighestPriorityRequest->Priority))
							{
								HighestPriorityRequest = ExistingRequest;
							}
						}
					}

					FRemoteObjectStub* RemoteObjectStub = FindRemoteObjectStub(ObjectIdToRequest);
					FRemoteServerId CurrentResidentServerId = RemoteObjectStub ? RemoteObjectStub->ResidentServerId : ObjectIdToRequest.GetServerId();

					// send one request
					RequestRemoteObject(
						HighestPriorityRequest->GetRequestId(),
						HighestPriorityRequest->GetPriority(),
						ObjectIdToRequest,
						CurrentResidentServerId,
						GetGlobalServerId());
			
					PendingObjectRequests.Add(ObjectIdToRequest);
				
					UE_LOG(LogRemoteObject, Verbose, TEXT("\tsent request for %s %s (%d pending requests)"), *RequiredObjectId.ToString(), *HighestPriorityRequest->Priority.ToString(), PendingObjectRequests.Num());
				}
			}
			else if (!RequiredCanonicalRootObjectId.IsValid())
			{
				if (UObject* Object = StaticFindObjectFastInternal(RequiredObjectId))
				{
					UObject* const RootObject = FindCanonicalRootObjectForSerialization(Object);
					const FRemoteObjectId CanonicalRootObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(RootObject);
					ActiveRequest->RequiredObjectsCanonicalRoot[RequiredObjectIndex] = CanonicalRootObjectId;
				}
			}
		}
	}

	bool AreDependenciesSatisfied() const final
	{
		for (int32 RequiredObjectIndex = 0; RequiredObjectIndex < ActiveRequest->RequiredObjects.Num(); RequiredObjectIndex++)
		{
			FRemoteObjectId RequiredObjectId = ActiveRequest->RequiredObjects[RequiredObjectIndex];

			if (Handle::IsRemote(RequiredObjectId))
			{
				return false;
			}
		}

		UE_LOG(LogRemoteObject, VeryVerbose, TEXT("\tREADY: all %d required objects are local"), ActiveRequest->RequiredObjects.Num());

		return true;
	}

	void EndRequest(bool bTransactionCommitted) final
	{
	}

	void RequestRemoteObject(FRemoteTransactionId RequestId, FRemoteWorkPriority RequestPriority, FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)
	{
		check(!AutoRTFM::IsClosed());

		// Request an object from remote server
		if (CurrentOwnerServerId != DatabaseId)
		{
			RequestRemoteObjectDelegate.Execute(RequestId, RequestPriority, ObjectId, CurrentOwnerServerId, DestinationServerId);
		}
		else
		{
			RestoreRemoteObjectDataDelegate.Execute(RequestId, RequestPriority, ObjectId, DatabaseId, GetGlobalServerId());
		}
	}

	/**
	* Sends an object to a remote server (adds a send request)
	* @param ObjectId Id of the object being requested
	* @param DestinationServerId Remote server id
	* @param ObjectData Object data to send. Send request takes ownership of the data
	* @return Future that's going to receive the object data
	*/
	void SendRemoteObject(FRemoteTransactionId RequestId, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId, FRemoteServerId OwnerServerId, FRemoteServerId PhysicsId, FRemoteObjectData* ObjectData)
	{
		check(!AutoRTFM::IsClosed());
		RemoteObjectTransferDelegate.Execute(RequestId, ObjectId, DestinationServerId, OwnerServerId, PhysicsId, *ObjectData);
	}

	void SendDeniedRemoteObject(FRemoteTransactionId RequestId, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)
	{
		check(!AutoRTFM::IsClosed());
		RemoteObjectDeniedTransferDelegate.Execute(RequestId, ObjectId, DestinationServerId);
	}

	/**
	* Fullfils receive request
	* @param ObjectId Id of the object that was requested
	* @param Data Object data. Data ownership is transferred to the receive request (if it exists)
	* @return True if a receive request for the specified object exists (and object data ownership was transferred), false otherwise
	*/
	void FulfillReceiveRequest(FRemoteTransactionId RequestId, FRemoteServerId OwnerServerId, FRemoteServerId PhysicsId, FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId, FRemoteObjectData* ObjectData)
	{
		using namespace UE::RemoteObject::Serialization;

		check(!AutoRTFM::IsClosed());

		const int32 PendingRequestIndex = PendingObjectRequests.Find(ObjectId);
		const bool bFoundRequest = (PendingRequestIndex != INDEX_NONE);

		UE_LOG(LogRemoteObject, Verbose, TEXT("     : FulfillReceiveRequest(%s) %s (was requested: %d, owner: %s)"), *RequestId.ToString(), *ObjectId.ToString(), bFoundRequest, *OwnerServerId.ToString());

		const bool bAssignedOwnership = (RequestId == PushMigrationRequestId);
		EObjectMigrationFlags MigrationFlags = bAssignedOwnership ? EObjectMigrationFlags::Acquire : EObjectMigrationFlags::Receive;
		UObject* Result = MigrateObjectFromObjectData(OwnerServerId, PhysicsId, *ObjectData, RemoteServerId, MigrationFlags);
		checkf(UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Result) == ObjectId, TEXT("PeerId:%s requested object %s migration from PeerId:%s but received %s"),
			*GetGlobalServerId().ToString(), *ObjectId.ToString(), *RemoteServerId.ToString(), *UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Result).ToString());
		checkf(OwnerServerId == Handle::GetOwnerServerId(Result), TEXT("Expected owner id %s doesn't match post-deserialize owner: %s"), *OwnerServerId.ToString(), *Handle::GetOwnerServerId(Result).ToString());

		if (bFoundRequest)
		{
			PendingObjectRequests.RemoveAt(PendingRequestIndex);
		}
	}

	void DenyReceiveRequest(FRemoteTransactionId RequestId, FRemoteObjectId ObjectId)
	{
		check(!AutoRTFM::IsClosed());

		const int32 PendingRequestIndex = PendingObjectRequests.Find(ObjectId);
		const bool bFoundRequest = (PendingRequestIndex != INDEX_NONE);

		UE_LOG(LogRemoteObject, Verbose, TEXT("     : DenyReceiveRequest(%s) %s, (was requested: %d)"), *RequestId.ToString(), *ObjectId.ToString(), bFoundRequest);

		if (bFoundRequest)
		{
			PendingObjectRequests.RemoveAt(PendingRequestIndex);
		}
	}
};

FRemoteObjectTransferQueue GTransferQueue;

UObject* MigrateObjectFromObjectData(FRemoteServerId OwnerServerId, FRemoteServerId PhysicsId, FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId, EObjectMigrationFlags MigrationFlags)
{
	using namespace UE::RemoteObject::Serialization;
	check(!AutoRTFM::IsClosed());

	// Notify that object data has been migrated from a remote server
	OnObjectDataReceivedDelegate.Broadcast(ObjectData, RemoteServerId, MigrationFlags);

	TArray<FRemoteObjectId> ReceivedObjectRemoteIds;
	TArray<UObject*> ReceivedObjects;
	int32 RequestedObjectIndex = DeserializeObjectData(ObjectData, ReceivedObjectRemoteIds, ReceivedObjects);

	checkf(ReceivedObjects.Num() > 0, TEXT("PeerId:%s unable to deserialize object data (%d bytes)"), *GetGlobalServerId().ToString(), ObjectData.GetNumBytes());

	if (ReceivedObjects.Num() > 0)
	{
		if (UE_LOG_ACTIVE(LogRemoteObject, VeryVerbose))
		{
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("PeerId:%s deserialized object data (%d bytes)"), *GetGlobalServerId().ToString(), ObjectData.GetNumBytes());
			for(int32 SubObjectIndex = 0; SubObjectIndex < ReceivedObjects.Num(); SubObjectIndex++)
			{
				FRemoteObjectId SubObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(ReceivedObjects[SubObjectIndex]);
				check(ReceivedObjectRemoteIds[SubObjectIndex] == SubObjectId);

				UE_LOG(LogRemoteObject, VeryVerbose, TEXT("         subobject[%2d] : %s %s"),
					SubObjectIndex,
					*SubObjectId.ToString(),
					(SubObjectIndex == RequestedObjectIndex) ? TEXT("<requested>") : TEXT(""));
			}

			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("         <done listing subobjects>"));
		}
	}

#if UE_WITH_REMOTE_OBJECT_HANDLE
	const bool bAssignedOwnership = EnumHasAnyFlags(MigrationFlags, EObjectMigrationFlags::ChangeOwnership);

	FPostMigrateParams PostMigrateParams;
	PostMigrateParams.RequestingServerId = RemoteServerId;
	PostMigrateParams.DestinationServerId = GetGlobalServerId();
	for (UObject* ReceivedObject : ReceivedObjects)
	{
		PostMigrateParams.MigrationFlags = MigrationFlags;

		// Recompute the flags as having only changed ownership if we're being assigned ownership we don't already have
		const bool bAlreadyOwned = UE::RemoteObject::Handle::IsOwned(ReceivedObject);
		if (bAssignedOwnership && bAlreadyOwned)
		{
			EnumRemoveFlags(PostMigrateParams.MigrationFlags, EObjectMigrationFlags::ChangeOwnership);
		}

		ReceivedObject->PostMigrate(PostMigrateParams);
	}
#endif

	// Set the ownership to the correct server id
	for (UObject* ReceivedObject : ReceivedObjects)
	{
		UE::RemoteObject::Handle::ChangeOwnerServerId(ReceivedObject, OwnerServerId);
		UE::RemoteObject::Handle::ChangePhysicsServerId(ReceivedObject, PhysicsId);
	}

	// Notify that objects have been migrated from a remote server
	OnObjectsReceivedDelegate.Broadcast(ReceivedObjects, RemoteServerId, MigrationFlags);

	// do any existing requests require any of the objects in this hierarchy?
	// if so, we can now update the canonical root id
	FRemoteObjectId RootObjectRemoteId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(ReceivedObjects[0]);

	for (int32 RequestIndex = 0; RequestIndex < GTransferQueue.GetRequestCount(); RequestIndex++)
	{
		FRemoteObjectRequest* ExistingRequest = GTransferQueue.GetRequestByIndex(RequestIndex);

		for (FRemoteObjectId SubObjectId : ReceivedObjectRemoteIds)
		{
			const int32 RequiredObjectIndex = ExistingRequest->RequiredObjects.Find(SubObjectId);
			if (RequiredObjectIndex != INDEX_NONE)
			{
				ExistingRequest->RequiredObjectsCanonicalRoot[RequiredObjectIndex] = RootObjectRemoteId;
			}
		}
	}

	return ReceivedObjects[RequestedObjectIndex];
} 

void MigrateObjectFromRemoteServer(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, UObject* DestinationOuter)
{
	UE_LOG(LogRemoteObject, Verbose, TEXT("Aborting transaction, need obj id %s on server %s"),
		*ObjectId.ToString(),
		*CurrentOwnerServerId.ToString());

	checkf(GTransferQueue.ActiveRequest, TEXT("Attempting to access remote object %s but we are outside of a transaction"), *ObjectId.ToString());

	// ensure the request is added in the Open so after we abort it is preserved
	UE_AUTORTFM_OPEN
	{
		// add it to the active request's list of required objects
		if (GTransferQueue.ActiveRequest->RequiredObjects.Find(ObjectId) == INDEX_NONE)
		{
			// does any other existing request also require this object? if so, try to
			// grab the cached canonical id from them
			FRemoteObjectId CanonicalRootObjectId;

			for (int32 RequestIndex = 0; RequestIndex < GTransferQueue.GetRequestCount(); RequestIndex++)
			{
				FRemoteObjectRequest* ExistingRequest = GTransferQueue.GetRequestByIndex(RequestIndex);

				for (int32 RequiredObjectIndex = 0; RequiredObjectIndex < ExistingRequest->RequiredObjects.Num(); RequiredObjectIndex++)
				{
					FRemoteObjectId RequiredObjectId = ExistingRequest->RequiredObjects[RequiredObjectIndex];

					if (ObjectId == RequiredObjectId)
					{
						CanonicalRootObjectId = ExistingRequest->RequiredObjectsCanonicalRoot[RequiredObjectIndex];
						break;
					}
				}
			}

			GTransferQueue.ActiveRequest->RequiredObjects.Add(ObjectId);
			GTransferQueue.ActiveRequest->RequiredObjectsCanonicalRoot.Add(CanonicalRootObjectId);

			OnObjectTouchedDelegate.Broadcast(GTransferQueue.ActiveRequest->RequestId, ObjectId);
		}
		
		if (UE_LOG_ACTIVE(LogRemoteObject, VeryVerbose))
		{
			ANSICHAR HumanReadableString[8192] = { 0 };
			constexpr int32 SkipNumCalls = 5;
			FGenericPlatformStackWalk::StackWalkAndDump(HumanReadableString, sizeof(HumanReadableString), SkipNumCalls);
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("Callstack: %hs"), HumanReadableString);
		}
	};

	// TODO: DO we want to log when we're pulling over an object we've NEVER known about?!
	// 
	// abort so the outer handler can renegotiate object transfers and retry
	UE::RemoteExecutor::AbortTransactionRequiresDependencies(TEXT("object migration"));
}

void TouchResidentObject(UObject* Object)
{
	using namespace UE::RemoteObject::Serialization;

	if (!Object)
	{
		return;
	}

	if (AutoRTFM::IsClosed() && GTransferQueue.ActiveRequest)
	{
		UE_AUTORTFM_OPEN
		{
			const FRemoteObjectId ObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object);

			// add it to the active request's list of required objects
			if (GTransferQueue.ActiveRequest->RequiredObjects.Find(ObjectId) == INDEX_NONE)
			{
				GTransferQueue.ActiveRequest->RequiredObjects.Add(ObjectId);
				
				// NOTE - even though this object is resident, we can't fetch the canonical root
				// object because it could trigger endless recursion into this function which is
				// called when object pointers get resolved
				FRemoteObjectId CanonicalRootObjectId;
				GTransferQueue.ActiveRequest->RequiredObjectsCanonicalRoot.Add(CanonicalRootObjectId);

				OnObjectTouchedDelegate.Broadcast(GTransferQueue.ActiveRequest->RequestId, ObjectId);
			}
		};
	}
}

void MigrateObjectToRemoteServer(FRemoteTransactionId RequestId, UObject* Object, FRemoteServerId DestinationServerId)
{
	FRemoteWorkPriority RootWorkPriority = UE::RemoteExecutor::CreateRootWorkPriority();
	MigrateObjectToRemoteServerWithExplicitPriority(RequestId, RootWorkPriority, Object, DestinationServerId);
}

void MigrateObjectToRemoteServerWithExplicitPriority(FRemoteTransactionId RequestId, FRemoteWorkPriority RequestPriority, UObject* Object, FRemoteServerId DestinationServerId)
{
	using namespace UE::RemoteObject::Serialization;
	using namespace UE::RemoteObject::Private;

	check(!AutoRTFM::IsClosed());

	FRemoteObjectId ObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object);

	UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%s %s) %s is requesting obj %s (%s)"),
		*RequestId.ToString(), 
		*RequestPriority.ToString(), 
		*DestinationServerId.ToString(), 
		*ObjectId.ToString(),
		*Object->GetName());

	// find the canonical root object id to use for arbitration
	UObject* const RootObject = FindCanonicalRootObjectForSerialization(Object);
	const FRemoteObjectId CanonicalRootObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(RootObject);

	// is the object locked?
	const FRemoteObjectRequest* HigherPriorityRequest = nullptr;
	const FRemoteObjectRequest* EqualPriorityRequest = nullptr;
	const FRemoteObjectRequest* LowerPriorityRequest = nullptr;

	const bool bOwnershipChange = (RequestId == PushMigrationRequestId);
	FRemoteServerId OwnerServerId = bOwnershipChange ? DestinationServerId : Handle::GetOwnerServerId(RootObject);
	FRemoteServerId PhysicsId = Handle::GetPhysicsServerId(RootObject);

	UE_LOG(LogRemoteObject, Verbose, 
		TEXT("     : MigrateObjectToRemoteServer(%s) sending obj %s [%s] (root %s, isremote %d, changing owner %d, owner %s)"),
		*RequestId.ToString(),
		*ObjectId.ToString(),
		*Object->GetName(),
		*CanonicalRootObjectId.ToString(),
		Handle::IsRemote(Object),
		bOwnershipChange,
		*OwnerServerId.ToString());

	for (int32 RequestIndex = 0; RequestIndex < GTransferQueue.GetRequestCount(); RequestIndex++)
	{
		FRemoteObjectRequest* ExistingRequest = GTransferQueue.GetRequestByIndex(RequestIndex);

		for (int32 RequiredObjectIndex = 0; RequiredObjectIndex < ExistingRequest->RequiredObjectsCanonicalRoot.Num(); RequiredObjectIndex++)
		{
			FRemoteObjectId RequiredObjectId = ExistingRequest->RequiredObjectsCanonicalRoot[RequiredObjectIndex];

			if (RequiredObjectId == CanonicalRootObjectId)
			{
				// do we give it up, or deny their request?
				bool bIsHigherPriority = IsHigherPriority(ExistingRequest->Priority, RequestPriority);
				bool bIsEqualPriority = IsEqualPriority(ExistingRequest->Priority, RequestPriority);
				bool bIsLowerPriority = IsHigherPriority(RequestPriority, ExistingRequest->Priority);

				if (bIsHigherPriority)
				{
					HigherPriorityRequest = ExistingRequest;
					
					// if we ever find a higher priority request, we can stop looking
					break;
				}
				else if (bIsEqualPriority)
				{
					EqualPriorityRequest = ExistingRequest;
				}
				else if (bIsLowerPriority)
				{
					LowerPriorityRequest = ExistingRequest;
				}
			}
		}
	}

	bool bIsObjectLocked = false;

	if (HigherPriorityRequest != nullptr)
	{
		// we keep our object locked if our priority is higher
		UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%s) DENYING request for our locked %s because our priority is higher: %s vs %s"), *RequestId.ToString(), *ObjectId.ToString(), *HigherPriorityRequest->Priority.ToString(), *RequestPriority.ToString());
		bIsObjectLocked = true;
	}
	else if (EqualPriorityRequest)
	{
		if (GetGlobalServerId() < DestinationServerId)
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%s) DENYING request for our locked %s because priority %s is equal, and our server index is lower: %s vs %s"), *RequestId.ToString(), *ObjectId.ToString(), *EqualPriorityRequest->Priority.ToString(), *GetGlobalServerId().ToString(), *DestinationServerId.ToString());
			bIsObjectLocked = true;
		}
		else
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%s) GRANTING request for our locked %s because priority %s is equal, and our server index is higher: %s vs %s"), *RequestId.ToString(), *ObjectId.ToString(), *EqualPriorityRequest->Priority.ToString(), *GetGlobalServerId().ToString(), *DestinationServerId.ToString());
		}
	}
	else if (LowerPriorityRequest)
	{
		UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%s) GRANTING request for our locked %s because our priority is lower: %s vs %s"), *RequestId.ToString(), *ObjectId.ToString(), *LowerPriorityRequest->Priority.ToString(), *RequestPriority.ToString());
	}
	else
	{
		UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%s) GRANTING request for %s because none of our active requests need it"), *RequestId.ToString(), *ObjectId.ToString());
	}

	if (bIsObjectLocked)
	{
		RemoteObjectDeniedTransferDelegate.Execute(RequestId, ObjectId, DestinationServerId);
	}
	else
	{
		UE_LOG(LogRemoteObject, VeryVerbose, TEXT("     : MigrateObjectToRemoteServer(%s) serializing obj %s (isremote %d owner changing %d owner %s)"), *RequestId.ToString(), *ObjectId.ToString(), Handle::IsRemote(Object), bOwnershipChange, *OwnerServerId.ToString());

		// send the object
		TSet<UObject*> SentObjects;
		FRemoteObjectData* ObjectData = SerializeObjectData(Object, SentObjects);

		UE_LOG(LogRemoteObject, VeryVerbose, TEXT("     : MigrateObjectToRemoteServer(%s) serialization complete obj %s (isremote %d, %d bytes)"), *RequestId.ToString(), *ObjectId.ToString(), Handle::IsRemote(Object), ObjectData->GetNumBytes());

		for(UObject* SO : SentObjects)
		{
			FRemoteObjectId SubObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(SO);
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("         sent subobject : %s [%s]"), *SubObjectId.ToString(), *GetNameSafe(SO));
		}

		// Are we loaning it out or changing ownership?
		const EObjectMigrationFlags MigrationFlags = bOwnershipChange ? EObjectMigrationFlags::Reassign : EObjectMigrationFlags::Loan;
			
		// Notify that object data has been migrated (actually will be but SendObjectData does a MoveTemp on the data)
		OnObjectDataSentDelegate.Broadcast(*ObjectData, DestinationServerId, MigrationFlags);

		GTransferQueue.SendRemoteObject(RequestId, ObjectId, DestinationServerId, OwnerServerId, PhysicsId, ObjectData);

		checkf(SentObjects.Num() > 0, TEXT("PeerId:%s unable to migrate object %s to PeerId:%s"), *GetGlobalServerId().ToString(), *UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object).ToString(), *DestinationServerId.ToString());

		{
			// PostMigrate callbacks may be manipulating migrated objects and may try to migrate them back so prevent that from happening since
			// they all will be destroyed anyway
			FUnsafeToMigrateScope UnsafeToMigrateScope;

			// Notify that objects have been migrated to a remote server
			OnObjectsSentDelegate.Broadcast(SentObjects, DestinationServerId, MigrationFlags);

			FPostMigrateParams PostMigrateParams;
			PostMigrateParams.RequestingServerId = RequestPriority.GetRootServerId();
			PostMigrateParams.DestinationServerId = DestinationServerId;
			PostMigrateParams.MigrationFlags = MigrationFlags;
			for (UObject* SentObject : SentObjects)
			{
#if UE_WITH_REMOTE_OBJECT_HANDLE
				SentObject->PostMigrate(PostMigrateParams);
#endif
				MarkAsRemote(SentObject, DestinationServerId);
				if (bOwnershipChange)
				{
					UE::RemoteObject::Handle::ChangeOwnerServerId(SentObject, OwnerServerId);
				}
			}
		}
	}
}

void RegisterSharedObject(UObject* Object)
{
	UE::RemoteObject::Private::RegisterSharedObject(Object);
}

void RegisterRemoteObjectId(FRemoteObjectId Id, FRemoteServerId ResidentServerId)
{
	UE::RemoteObject::Private::RegisterRemoteObjectId(Id, ResidentServerId);
}

void MigrateObjectToRemoteServer(FRemoteTransactionId RequestId, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)
{
	FRemoteWorkPriority RootWorkPriority = UE::RemoteExecutor::CreateRootWorkPriority();
	MigrateObjectToRemoteServerWithExplicitPriority(RequestId, RootWorkPriority, ObjectId, DestinationServerId);
}

void MigrateObjectToRemoteServerWithExplicitPriority(FRemoteTransactionId RequestId, FRemoteWorkPriority RequestPriority, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Serialization;
	using namespace UE::RemoteObject::Private;

	UE_LOG(LogRemoteObject, Verbose, TEXT("MigrateObjectToRemoteServer(%s) obj %s to %s"), *RequestId.ToString(), *ObjectId.ToString(), *DestinationServerId.ToString());

	UObject* Object = StaticFindObjectFastInternal(ObjectId);
	if (Object && !IsRemote(Object))
	{
		UE_LOG(LogRemoteObject, VeryVerbose, TEXT("    : MigrateObjectToRemoteServer(%s) found obj %s"), *RequestId.ToString(), *ObjectId.ToString());
		MigrateObjectToRemoteServerWithExplicitPriority(RequestId, RequestPriority, Object, DestinationServerId);
	}
	else
	{
		FRemoteObjectStub* RemoteObjectStub = FindRemoteObjectStub(ObjectId);

		if (RemoteObjectStub)
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("    : MigrateObjectToRemoteServer(%s) did not find obj %s (we do have a stub)"), *RequestId.ToString(),*ObjectId.ToString());
		}
		else
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("    : MigrateObjectToRemoteServer(%s) did not find obj %s (also no stub)"), *RequestId.ToString(),*ObjectId.ToString());
		}

		FRemoteServerId CurrentResidentServerId = RemoteObjectStub ? RemoteObjectStub->ResidentServerId : ObjectId.GetServerId();
		checkf(CurrentResidentServerId != GetGlobalServerId(), TEXT("PeerId:%s attempting to forward request for object %s to PeerId:%s but object location is unknown"), 
			*GetGlobalServerId().ToString(), *ObjectId.ToString(), *DestinationServerId.ToString());

		if (CurrentResidentServerId != DestinationServerId)
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("    : MigrateObjectToRemoteServer(%s) forwarding request (we believe %s owns the Object)"), *RequestId.ToString(), *CurrentResidentServerId.ToString());
			GTransferQueue.RequestRemoteObject(RequestId, RequestPriority, ObjectId, CurrentResidentServerId, DestinationServerId);
		}
		else
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("    : MigrateObjectToRemoteServer(%s) denying request %s (we believe %s already has the Object)"), *RequestId.ToString(), *ObjectId.ToString(), *CurrentResidentServerId.ToString());
			RemoteObjectDeniedTransferDelegate.Execute(RequestId, ObjectId, DestinationServerId);
		}
	}
}

void OnObjectDataReceived(FRemoteTransactionId RequestId, FRemoteServerId OwnerServerId, FRemoteServerId PhysicsId, FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId, FRemoteObjectData* Data)
{
	check(!AutoRTFM::IsClosed());
	GTransferQueue.FulfillReceiveRequest(RequestId, OwnerServerId, PhysicsId, ObjectId, RemoteServerId, Data);
}

void OnObjectDataDenied(FRemoteTransactionId RequestId, FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId)
{
	check(!AutoRTFM::IsClosed());
	GTransferQueue.DenyReceiveRequest(RequestId, ObjectId);
}

void PrefetchRemoteObject(FRemoteObjectId ObjectId, UObject* DestinationOuter)
{
	if (!AutoRTFM::IsClosed())
	{
		// if we are outside of a transaction (dev/test workflow)
		// then prefetch is a no-op
		return;
	}

	bool bAdded = false;
	
	UE_AUTORTFM_OPEN
	{
		// it's possible a previous prefetch or strong fetch already added this to the RequiredObjects list
		bAdded = (GTransferQueue.ActiveRequest->RequiredObjects.Find(ObjectId) == INDEX_NONE);

		if (bAdded)
		{
			GTransferQueue.ActiveRequest->RequiredObjects.Add(ObjectId);
			GTransferQueue.ActiveRequest->RequiredObjectsCanonicalRoot.Add(ObjectId);
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("PrefetchRemoteObject(%s) : obj %s"), *GTransferQueue.ActiveRequest->GetRequestId().ToString(), *ObjectId.ToString());

			OnObjectTouchedDelegate.Broadcast(GTransferQueue.ActiveRequest->RequestId, ObjectId);
		}
	};
}

void InitRemoteObjectTransfer()
{
	UE::RemoteExecutor::RegisterRemoteSubsystem(&GTransferQueue);
}

} // namespace UE::RemoteObject::Transfer

namespace UE::RemoteObject::Transfer::Private
{

UObject* GetOutermostUnreachableRemoteReference(UObject* Object)
{
	UObject* OutermostUnreachableRemoteReference = Object;
	for (UObject* Outer = Object->GetOuter(); Outer; Outer = Outer->GetOuter())
	{
		FUObjectItem* OuterItem = GUObjectArray.ObjectToObjectItem(Outer);
		if (OuterItem->HasAllFlags(EInternalObjectFlags::RemoteReference | EInternalObjectFlags::Unreachable))
		{
			OutermostUnreachableRemoteReference = Outer;
		}
		else
		{
			break;
		}
	}
	return OutermostUnreachableRemoteReference;
}

void StoreObjectToDatabase(UObject* Object)
{
	using namespace UE::RemoteObject::Serialization;
	using namespace UE::RemoteObject::Private;
	using namespace UE::RemoteObject::Transfer;

	do
	{
		// Object could be a subobject of its outer that is going to be destroyed later (and have this function invoked on)
		// so to make storing to database (disk) consistent with how objects are migrated (root object with its subobjects in one transfer), 
		// find this object's outermost object that is also unreachable and marked as remote reference.
		// If we re-entered this loop because Object has not been stored to disk with its OutermostUnreachableRemoteReference
		// we still want to try and get an Outer that might also have not been stored. If such outer does not exist GetOutermostUnreachableRemoteReference(Object) will return Object itself.
		UObject* OutermostUnreachableRemoteReference = GetOutermostUnreachableRemoteReference(Object);

		TSet<UObject*> SentObjects;
		{
			TUniquePtr<FRemoteObjectData> ObjectData(SerializeObjectData(OutermostUnreachableRemoteReference, SentObjects));
			StoreRemoteObjectDataDelegate.Execute(PushMigrationRequestId, FRemoteObjectId(OutermostUnreachableRemoteReference), DatabaseId, FRemoteServerId(), FRemoteServerId(), *ObjectData);
		}

		checkf(SentObjects.Num() > 0, TEXT("PeerId:%s unable to store object %s to DatabaseId:%s"), *GetGlobalServerId().ToString(), *FRemoteObjectId(Object).ToString(), *DatabaseId.ToString());

		// At this point the entire leaked object tree should be remote with the exception that its current owner server is the database
		for (UObject* SentObject : SentObjects)
		{
			// MarkAsRemote also clears EInternalObjectFlags::RemoteReference flag
			MarkAsRemote(SentObject, DatabaseId);
		}

		// It's possible that OutermostUnreachableRemoteReference no longer referenced this Object and Object hasn't been stored to disk
		// in which case we need to repeat this loop until Object is marked as remote (and is no longer marked as RemoteReference).
		
		// Assert if we're about to enter an infinite loop.
		checkf(!Object->HasAnyInternalFlags(EInternalObjectFlags::RemoteReference) || OutermostUnreachableRemoteReference != Object,
			TEXT("PeerId:%s failed to store %s to database"), *GetGlobalServerId().ToString(), *Object->GetPathName());

	} while (Object->HasAnyInternalFlags(EInternalObjectFlags::RemoteReference));
}

} // namespace UE::RemoteObject::Transfer::Private


FRemoteObjectReference::FRemoteObjectReference(const FObjectPtr& Ptr)
{
	ObjectId = Ptr.GetRemoteId();
	if (ObjectId.IsValid())
	{
		if (Ptr.IsResolved())
		{
			ServerId = UE::RemoteObject::GetGlobalServerId();
		}
		else if (UE::RemoteObject::Handle::FRemoteObjectStub* Stub = UE::RemoteObject::Private::FindRemoteObjectStub(ObjectId))
		{
			ServerId = Stub->ResidentServerId;
		}
	}
}

FRemoteObjectReference::FRemoteObjectReference(const FWeakObjectPtr& WeakPtr)
#if UE_WITH_REMOTE_OBJECT_HANDLE
	: FRemoteObjectReference(FObjectPtr(WeakPtr.GetRemoteId()))
#endif
{
}

FObjectPtr FRemoteObjectReference::ToObjectPtr() const
{
	return FObjectPtr(ObjectId);
}

FWeakObjectPtr FRemoteObjectReference::ToWeakPtr() const
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	return FWeakObjectPtr(ObjectId);
#else
	return FWeakObjectPtr();
#endif
}

UObject* FRemoteObjectReference::Resolve() const
{
	return ToObjectPtr().Get();
}

bool FRemoteObjectReference::NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess)
{
	// Serialize remote object id
	Ar << *this;

	// Serialize the pathname of the object if possible which will then be used on the receiving end to find assets loaded by both servers in memory
	FString PathName;
	if (Ar.IsSaving() && ObjectId.IsValid())
	{		
		if (UObject* ExistingObject = StaticFindObjectFastInternal(ObjectId))
		{
			UE::RemoteObject::Private::RegisterSharedObject(ExistingObject);
			PathName = ExistingObject->GetPathName();
		}
	}

	Ar << PathName;

	if (Ar.IsLoading() && PathName.Len())
	{
		// We currently can't differentiate between assets that exist on both servers which we don't want to migrate
		// so try to find the object in memory first by its id and if it doesn't exist try to find the object by pathname
		// and if such object does exist use its remote id to resolve this reference to avoid migrating the asset from another server
		UObject* ExistingObject = StaticFindObjectFastInternal(ObjectId);
		if (!ExistingObject)
		{
			ExistingObject = StaticFindObject(UObject::StaticClass(), nullptr, *PathName);
			if (ExistingObject)
			{
				ObjectId = FRemoteObjectId(ExistingObject);
			}
		}
	}
	bOutSuccess = true;
	return bOutSuccess;
}

FArchive& operator<<(FArchive& Ar, FRemoteObjectReference& Ref)
{
	Ar << Ref.ObjectId;
	Ar << Ref.ServerId;

	if (Ar.IsLoading())
	{
		UE::RemoteObject::Private::RegisterRemoteObjectId(Ref.ObjectId, Ref.ServerId);
	}

	return Ar;
}