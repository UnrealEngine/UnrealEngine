// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/RemoteObjectTransfer.h"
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
#include "HAL/CriticalSection.h"
#include "AutoRTFM/AutoRTFM.h"

namespace UE::RemoteObject::Transfer
{
const FRemoteServerId DatabaseId(0x3ff);

TDelegate<void(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)> RequestRemoteObjectDelegate;
TDelegate<void(FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId, FRemoteObjectData& ObjectData)> RemoteObjectTransferDelegate;
TDelegate<void(FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)> RemoteObjectDeniedTransferDelegate;
TDelegate<void()> FlushRemoteObjectRequestsDelegate;
TDelegate<void()> WaitForServersToSyncDelegate;

TMulticastDelegate<void(const FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId)> OnObjectDataSentDelegate;
TMulticastDelegate<void(const TSet<UObject*>& MigratedObjects, FRemoteServerId RemoteServerId)> OnObjectsSentDelegate;
TMulticastDelegate<void(const FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId)> OnObjectDataReceivedDelegate;
TMulticastDelegate<void(FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId)> OnObjectDataDeniedDelegate;
TMulticastDelegate<void(const TArray<UObject*>& MigratedObjects, FRemoteServerId RemoteServerId)> OnObjectsReceivedDelegate;

TDelegate<void(FRemoteObjectId ObjectId, FRemoteServerId DatabaseId, FRemoteObjectData& ObjectData)> StoreRemoteObjectDataDelegate;
TDelegate<void(FRemoteObjectId ObjectId, FRemoteServerId DatabaseId, FRemoteServerId DestinationServerId)> RestoreRemoteObjectDataDelegate;

TDelegate<void()> FlushRemotePhysicsQueryDelegate;
TDelegate<void()> ClearRemotePhysicsQueryQueueDelegate;

TMulticastDelegate<void()> OnTransactionCompletedDelegate;
TMulticastDelegate<void()> OnTransactionAbortedDelegate;
	
UObject* MigrateObjectFromObjectData(FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId, UObject* DestinationOuter);

/**
 * Remote object transfer queue. 
 * Queued requests (both send and receive) are processed on the game thread since some systems (like RPCs) that are used for transfering object data are GT-only
 */
class FRemoteObjectTransferQueue
{
public:
	TArray<FRemoteObjectId> LockedObjects;
	TArray<FRemoteObjectId> RequestedObjects;
	TArray<TObjectPtr<UObject>> RequestedObjectsDestinationOuter;
	int32 PendingRequests;

	void RequestRemoteObject(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId)
	{
		// Request an object from remote server
		if (CurrentOwnerServerId != DatabaseId)
		{
			RequestRemoteObjectDelegate.Execute(ObjectId, CurrentOwnerServerId, GetGlobalServerId());
		}
		else
		{
			RestoreRemoteObjectDataDelegate.Execute(ObjectId, DatabaseId, GetGlobalServerId());
		}
	}

	/**
	* Forwards receive request to a remote server
	* @param ObjectId Id of the object being requested
	* @param CurrentOwnerServerId Remote server id that currently owns the reqested object
	* @param DestinationServerId Remote server id that requests the object ownership
	*/
	void ForwardRemoteObjectRequest(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)
	{
		RequestRemoteObjectDelegate.Execute(ObjectId, CurrentOwnerServerId, DestinationServerId);
	}

	/**
	* Sends an object to a remote server (adds a send request)
	* @param ObjectId Id of the object being requested
	* @param DestinationServerId Remote server id
	* @param ObjectData Object data to send. Send request takes ownership of the data
	* @return Future that's going to receive the object data
	*/
	void SendRemoteObject(FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId, FRemoteObjectData* ObjectData)
	{		
		RemoteObjectTransferDelegate.Execute(ObjectId, DestinationServerId, *ObjectData);
	}

	void SendDeniedRemoteObject(FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)
	{
		RemoteObjectDeniedTransferDelegate.Execute(ObjectId, DestinationServerId);
	}

	/**
	* Fullfils receive request
	* @param ObjectId Id of the object that was requested
	* @param Data Object data. Data ownership is transferred to the receive request (if it exists)
	* @return True if a receive request for the specified object exists (and object data ownership was transferred), false otherwise
	*/
	void FulfillReceiveRequest(FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId, FRemoteObjectData* ObjectData)
	{
		TObjectPtr<UObject> DestinationOuter;

		bool bFoundObject = false;
		for(int32 RequestedObjectIndex = 0; RequestedObjectIndex < RequestedObjects.Num(); RequestedObjectIndex++)
		{
			if(RequestedObjects[RequestedObjectIndex] == ObjectId)
			{
				DestinationOuter = RequestedObjectsDestinationOuter[RequestedObjectIndex];
				bFoundObject = true;
			}			
		}

		if (bFoundObject)
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("     : FulfillReceiveRequest %s (was requested)"), *ObjectId.ToString());
		}
		else
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("     : FulfillReceiveRequest %s (was not requested)"), *ObjectId.ToString());
		}

		UObject* Result = MigrateObjectFromObjectData(*ObjectData, RemoteServerId, DestinationOuter);
		checkf(UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Result) == ObjectId, TEXT("PeerId:%s requested object %s migration from PeerId:%s but received %s"),
			*GetGlobalServerId().ToString(), *ObjectId.ToString(), *RemoteServerId.ToString(), *UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Result).ToString());

		UE_LOG(LogRemoteObject, Verbose, TEXT("     : FulfillReceiveRequest %s DONE"), *ObjectId.ToString());

		if (bFoundObject)
		{
			PendingRequests--;
		}
	}

	void DenyReceiveRequest(FRemoteObjectId ObjectId)
	{
		UE_LOG(LogRemoteObject, Verbose, TEXT("     : DenyReceiveRequest %s"), *ObjectId.ToString());

		if (RequestedObjects.Find(ObjectId) != INDEX_NONE)
		{
			PendingRequests--;
		}
	}
};

FRemoteObjectTransferQueue GTransferQueue;


void RequestObjectData(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)
{
	if (DestinationServerId == GetGlobalServerId())
	{
		GTransferQueue.RequestRemoteObject(ObjectId, CurrentOwnerServerId);	
	}
	else
	{
		GTransferQueue.ForwardRemoteObjectRequest(ObjectId, CurrentOwnerServerId, DestinationServerId);
	}
}

void SendObjectData(UObject* Object, FRemoteServerId DestinationServerId, FRemoteObjectData* ObjectData)
{
	GTransferQueue.SendRemoteObject(UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object), DestinationServerId, ObjectData);
}

UObject* MigrateObjectFromObjectData(FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId, UObject* DestinationOuter)
{
	using namespace UE::RemoteObject::Serialization;

	// Notify that object data has been migrated from a remote server
	OnObjectDataReceivedDelegate.Broadcast(ObjectData, RemoteServerId);

	TArray<UObject*> ReceivedObjects;
	DeserializeObjectData(ObjectData, DestinationOuter, ReceivedObjects);

	checkf(ReceivedObjects.Num() > 0, TEXT("PeerId:%s unable to deserialize object data (%d bytes)"), *GetGlobalServerId().ToString(), ObjectData.Bytes.Num());

	if (ReceivedObjects.Num() > 0)
	{
		FRemoteObjectId RootObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(ReceivedObjects[0]);

		if (GTransferQueue.RequestedObjects.Find(RootObjectId) != INDEX_NONE)
		{
			if (GTransferQueue.LockedObjects.Find(RootObjectId) == INDEX_NONE)
			{
				UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectFromObjectData received object %s"), *RootObjectId.ToString());
				GTransferQueue.LockedObjects.Add(RootObjectId);
			}
			else
			{
				UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectFromObjectData ???? received an object that was already locked %s"), *RootObjectId.ToString());
			}

			for(int32 SubObjectIndex = 1; SubObjectIndex < ReceivedObjects.Num(); SubObjectIndex++)
			{
				FRemoteObjectId SubObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(ReceivedObjects[SubObjectIndex]);
				UE_LOG(LogRemoteObject, VeryVerbose, TEXT("         (subobject %d) : %s"), SubObjectIndex, *SubObjectId.ToString());
			}
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("         <done listing subobjects>"));
		}
		else
		{
			// got an object that we didn't request - ownership migration?
			UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectFromObjectData received object %s (was not requested)"), *RootObjectId.ToString());
			for (int32 SubObjectIndex = 1; SubObjectIndex < ReceivedObjects.Num(); SubObjectIndex++)
			{
				FRemoteObjectId SubObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(ReceivedObjects[SubObjectIndex]);
				UE_LOG(LogRemoteObject, VeryVerbose, TEXT("         (subobject %d) : %s"), SubObjectIndex, *SubObjectId.ToString());
			}
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("         <done listing subobjects>"));
		}
	}

#if UE_WITH_REMOTE_OBJECT_HANDLE
	for (UObject* ReceivedObject : ReceivedObjects)
	{
		ReceivedObject->PostMigrate(GetGlobalServerId());
	}
#endif

	// Notify that objects have been migrated from a remote server
	OnObjectsReceivedDelegate.Broadcast(ReceivedObjects, RemoteServerId);

	return ReceivedObjects[0];
} 

void MigrateObjectFromRemoteServer(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, UObject* DestinationOuter)
{
	// ensure the request is added in the Open so after we abort it is preserved
	bool bAdded = false;

	UE_AUTORTFM_OPEN
	{
		// it's possible a prefetch already added this to the RequestedObjects list
		bAdded = (GTransferQueue.RequestedObjects.Find(ObjectId) == INDEX_NONE);

		if (bAdded)
		{
			GTransferQueue.RequestedObjects.Add(ObjectId);
			GTransferQueue.RequestedObjectsDestinationOuter.Add(DestinationOuter);
		}

		UE_LOG(LogRemoteObject, Verbose, TEXT("Aborting transaction, need obj id %s on server %s"),
			*ObjectId.ToString(),
			*CurrentOwnerServerId.ToString());
	};

	if (AutoRTFM::IsClosed())
	{
		// if we are in a transaction, abort so the outer handler can renegotiate object transfers and retry
		AutoRTFM::AbortTransaction();
	}
	else
	{
		// if we are not in a transaction, request the object immediately
		UE::RemoteObject::Handle::RequestObject(ObjectId);
		GTransferQueue.RequestedObjects.Empty();
		GTransferQueue.RequestedObjectsDestinationOuter.Empty();
		GTransferQueue.LockedObjects.Empty();
		GTransferQueue.PendingRequests = 0;
	}
}

void MigrateObjectToRemoteServer(UObject* Object, FRemoteServerId DestinationServerId)
{
	using namespace UE::RemoteObject::Serialization;
	using namespace UE::RemoteObject::Private;

	FRemoteObjectId ObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object);

	UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer sending obj %s [%s] (isremote %d) (%d locked objs)"), *ObjectId.ToString(), *Object->GetName(), Handle::IsRemote(Object), GTransferQueue.LockedObjects.Num());

	// is the object locked?
	bool bIsObjectLocked = false;

	for (int32 LockedObjectIndex = 0; LockedObjectIndex < GTransferQueue.LockedObjects.Num(); LockedObjectIndex++)
	{
		FRemoteObjectId LockedObjectId = GTransferQueue.LockedObjects[LockedObjectIndex];

		if (LockedObjectId == ObjectId)
		{
			// do we give it up, or deny their request?
			if(GetGlobalServerId() < DestinationServerId)
			{
				// we are higher priority, send a deny response
				bIsObjectLocked = true;

				UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer DENYING request for %s because it's locked"), *LockedObjectId.ToString());
				RemoteObjectDeniedTransferDelegate.Execute(LockedObjectId, DestinationServerId);
			}
			else
			{
				UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer GIVING UP our locked %s"), *LockedObjectId.ToString());

				// unlock the object from ourselves
				GTransferQueue.LockedObjects.RemoveAt(LockedObjectIndex);
			}

			break;
		}
	}

	if (!bIsObjectLocked)
	{
		UE_LOG(LogRemoteObject, Verbose, TEXT("     : ... MigrateObjectToRemoteServer serializing obj %s (isremote %d)"), *ObjectId.ToString(), Handle::IsRemote(Object));

		// send the object
		TSet<UObject*> SentObjects;
		FRemoteObjectData* ObjectData = SerializeObjectData(Object, SentObjects);

		UE_LOG(LogRemoteObject, VeryVerbose, TEXT("     : ... MigrateObjectToRemoteServer serialization complete obj %s (isremote %d)"), *ObjectId.ToString(), Handle::IsRemote(Object));

		for(UObject* SO : SentObjects)
		{
			FRemoteObjectId SubObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(SO);
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("         sent subobject : %s"), *SubObjectId.ToString());
		}

		// Notify that object data has been migrated (actually will be but SendObjectData does a MoveTemp on the data)
		OnObjectDataSentDelegate.Broadcast(*ObjectData, DestinationServerId);

		SendObjectData(Object, DestinationServerId, ObjectData);

		checkf(SentObjects.Num() > 0, TEXT("PeerId:%s unable to migrate object %s to PeerId:%s"), *GetGlobalServerId().ToString(), *UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object).ToString(), *DestinationServerId.ToString());

		// Notify that objects have been migrated to a remote server
		OnObjectsSentDelegate.Broadcast(SentObjects, DestinationServerId);

		for (UObject* SentObject : SentObjects)
		{
#if UE_WITH_REMOTE_OBJECT_HANDLE
			SentObject->PostMigrate(DestinationServerId);
#endif
			MarkAsRemote(SentObject, DestinationServerId);
		}
	}
}

void RegisterSharedObject(UObject* Object)
{
	UE::RemoteObject::Private::RegisterSharedObject(Object);
}

void RegisterRemoteObjectId(FRemoteObjectId Id, FRemoteServerId OwnerServerId)
{
	UE::RemoteObject::Private::RegisterRemoteObjectId(Id, OwnerServerId);
}

void MigrateObjectToRemoteServer(FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Serialization;
	using namespace UE::RemoteObject::Private;

	UE_LOG(LogRemoteObject, Verbose, TEXT(" >>> MigrateObjectToRemoteServer obj %s to %s"), *ObjectId.ToString(), *DestinationServerId.ToString());

	UObject* Object = FindObject(ObjectId);
	if (Object && !IsRemote(Object))
	{
		UE_LOG(LogRemoteObject, Verbose, TEXT("   > MigrateObjectToRemoteServer found obj %s"), *ObjectId.ToString());
		MigrateObjectToRemoteServer(Object, DestinationServerId);
	}
	else
	{
		UE_LOG(LogRemoteObject, Verbose, TEXT("   > MigrateObjectToRemoteServer did not find obj %s"), *ObjectId.ToString());

		FRemoteObjectStub* RemoteObjectStub = FindRemoteObjectStub(ObjectId);
		FRemoteServerId CurrentOwnerServerId = RemoteObjectStub ? RemoteObjectStub->RemoteServerId : ObjectId.GetServerId();
		checkf(CurrentOwnerServerId != GetGlobalServerId(), TEXT("PeerId:%s attempting to forward request for object %s to PeerId:%s but object location is unknown"), 
			*GetGlobalServerId().ToString(), *ObjectId.ToString(), *DestinationServerId.ToString());

		if (CurrentOwnerServerId != DestinationServerId)
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer --FORWARDING REQUEST--"));

			// Forward the request to CurrentOwnerServerId
			RequestObjectData(ObjectId, CurrentOwnerServerId, DestinationServerId);
		}
		else
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer --SENDING DENY-- %s"), *ObjectId.ToString());
			RemoteObjectDeniedTransferDelegate.Execute(ObjectId, DestinationServerId);
		}
	}
}

void OnObjectDataReceived(FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId, FRemoteObjectData* Data)
{
	UE_LOG(LogRemoteObject, Verbose, TEXT("     : OnObjectDataReceived %s from %s"), *ObjectId.ToString(), *RemoteServerId.ToString());

	GTransferQueue.FulfillReceiveRequest(ObjectId, RemoteServerId, Data);
}

void OnObjectDataDenied(FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId)
{
	UE_LOG(LogRemoteObject, Verbose, TEXT("     : OnObjectDataDenied %s from %s"), *ObjectId.ToString(), *RemoteServerId.ToString());

	GTransferQueue.DenyReceiveRequest(ObjectId);
}

void PrefetchRemoteObject(FRemoteObjectId ObjectId, UObject* DestinationOuter)
{
	bool bAdded = false;
	
	UE_AUTORTFM_OPEN
	{
		// it's possible a previous prefetch or strong fetch already added this to the RequestedObjects list
		bAdded = (GTransferQueue.RequestedObjects.Find(ObjectId) == INDEX_NONE);

		if (bAdded)
		{
			GTransferQueue.RequestedObjects.Add(ObjectId);
			GTransferQueue.RequestedObjectsDestinationOuter.Add(DestinationOuter);

			UE_LOG(LogRemoteObject, Verbose, TEXT("Prefetching obj id %s"),
				*ObjectId.ToString());
		}
	};

	if (bAdded && !AutoRTFM::IsClosed())
	{
		// if we are not in a transaction, request the object immediately
		UE::RemoteObject::Handle::RequestObject(ObjectId);
		GTransferQueue.RequestedObjects.Empty();
		GTransferQueue.RequestedObjectsDestinationOuter.Empty();
		GTransferQueue.LockedObjects.Empty();
		GTransferQueue.PendingRequests = 0;
	}
}

void ExecuteTransactional(const TFunction<void(void)>& Work)
{
	UE_LOG(LogRemoteObject, Verbose, TEXT("-- ExecuteTransactional --"));

	GTransferQueue.LockedObjects.Empty();
	GTransferQueue.RequestedObjects.Empty();
	GTransferQueue.RequestedObjectsDestinationOuter.Empty();
	GTransferQueue.PendingRequests = 0;

	// we might run through this loop after the work succeeds in the case
	// that the work prefetches objects that it doesn't access
	bool bWorkSucceeded = false;

	for (;;)
	{
		for (FRemoteObjectId ObjectId : GTransferQueue.LockedObjects)
		{
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("   : locked obj : %s"), *ObjectId.ToString());
		}

		for (FRemoteObjectId ObjectId : GTransferQueue.RequestedObjects)
		{
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("   : requested obj : %s"), *ObjectId.ToString());
		}

		TArray<FRemoteObjectId> ObjectsToRequest;

		// try to migrate all RequestedObjects -> LockedObjects
		for (FRemoteObjectId RequestedObjectId : GTransferQueue.RequestedObjects)
		{
			if (GTransferQueue.LockedObjects.Find(RequestedObjectId) == INDEX_NONE)
			{
				ObjectsToRequest.Add(RequestedObjectId);
			}
		}

		UE_LOG(LogRemoteObject, VeryVerbose, TEXT("   : ObjectsToRequest: %d entries"), ObjectsToRequest.Num());

		// send the requests... slowly for now (to avoid straining the network subsystem)
		int32 RequestsSent = 0;
		double HangProtectorBeginTime = FPlatformTime::Seconds();
		double LastWaitingPrintTime = FPlatformTime::Seconds();
		for(;;)
		{
			// do we need to, and can we send more requests?
			while ((RequestsSent < ObjectsToRequest.Num()) && (GTransferQueue.PendingRequests < 5))
			{
				// yes, send one request
				FRemoteObjectId RequestedObjectId = ObjectsToRequest[RequestsSent++];

				if (UE::RemoteObject::Handle::RequestObject(RequestedObjectId))
				{
					// true means we already have the object locally and didn't actually send a request for it
					GTransferQueue.LockedObjects.Add(RequestedObjectId);
					UE_LOG(LogRemoteObject, VeryVerbose, TEXT("      : %s is local"), *RequestedObjectId.ToString());
				}
				else
				{
					GTransferQueue.PendingRequests++;
					UE_LOG(LogRemoteObject, VeryVerbose, TEXT("      : %s is remote"), *RequestedObjectId.ToString());
				}
			}

			// pump the network
			FlushRemoteObjectRequestsDelegate.ExecuteIfBound();

			// are all requests sent?
			if (RequestsSent == ObjectsToRequest.Num())
			{
				// yes, all requests are sent
				// are they all complete?
				if (GTransferQueue.PendingRequests == 0)
				{
					// yes, all done
					break;
				}
			}

			if (FPlatformTime::Seconds() > LastWaitingPrintTime + 1.0)
			{
				UE_LOG(LogRemoteObject, VeryVerbose, TEXT("   : waiting for %d responses..."), GTransferQueue.PendingRequests);
				LastWaitingPrintTime = FPlatformTime::Seconds();
			}

			// after 10 seconds, start sleeping in case we're deadlocked
			if (FPlatformTime::Seconds() > HangProtectorBeginTime + 10.0)
			{
				FPlatformProcess::Sleep(0.5f);
			}
		}

		// now we also might have migrated objects away, so check to see if LockedObjects == RequestedObjects
		if(GTransferQueue.LockedObjects.Num() != GTransferQueue.RequestedObjects.Num())
		{
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("   : did we give up locked objects? trying again..."));

			// try again!
			continue;
		}

		FlushRemotePhysicsQueryDelegate.ExecuteIfBound();

		UE_LOG(LogRemoteObject, VeryVerbose, TEXT("   : READY"));

		// all of the requested objects are locked, try to perform the work
		if (!bWorkSucceeded)
		{
			AutoRTFM::ETransactionResult WorkTransactResult = AutoRTFM::Transact([&Work](){ Work(); });

			if (WorkTransactResult == AutoRTFM::ETransactionResult::AbortedByRequest)
			{
					// the work aborted, it should have inserted a new requested object, retry
				UE_LOG(LogRemoteObject, VeryVerbose, TEXT("   : work aborted"));
				OnTransactionAbortedDelegate.Broadcast();
			}
			else
			{
				UE_LOG(LogRemoteObject, VeryVerbose, TEXT("   : work OK!"));

				bWorkSucceeded = true;
				OnTransactionCompletedDelegate.Broadcast();

				ClearRemotePhysicsQueryQueueDelegate.ExecuteIfBound();

				if (GTransferQueue.LockedObjects.Num() == GTransferQueue.RequestedObjects.Num())
				{
					// the work succeeded and no more object requests were made, we're all done!
					GTransferQueue.RequestedObjects.Empty();
					GTransferQueue.RequestedObjectsDestinationOuter.Empty();
					GTransferQueue.LockedObjects.Empty();
					GTransferQueue.PendingRequests = 0;
					break;
				}
				else
				{
					// the work is complete, but it added object requests (prefetches), so we
					// run through the loop again in order to fetch those objects
					continue;
				}
			}
		}
	}

	UE_LOG(LogRemoteObject, Verbose, TEXT("-- ExecuteTransactional DONE --"));
}

void WaitForServersToSync()
{
	UE_LOG(LogRemoteObject, Verbose, TEXT("-- WaitForServersToSync --"));
	WaitForServersToSyncDelegate.ExecuteIfBound();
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
			StoreRemoteObjectDataDelegate.Execute(FRemoteObjectId(OutermostUnreachableRemoteReference), DatabaseId, *ObjectData);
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