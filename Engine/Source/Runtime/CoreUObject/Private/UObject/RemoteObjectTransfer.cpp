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

TDelegate<void(uint32 RequestToken, FRemoteServerId RequestPriority, FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)> RequestRemoteObjectDelegate;
TDelegate<void(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId, FRemoteObjectData& ObjectData)> RemoteObjectTransferDelegate;
TDelegate<void(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)> RemoteObjectDeniedTransferDelegate;
TDelegate<void()> TickNetworkDelegate;
TDelegate<TTuple<FRemoteServerId, TFunction<void(void)>>(FRemoteServerId)> FetchDeferredRPCDelegate;
TDelegate<TTuple<FRemoteServerId, TFunction<void(void)>>(void)> FetchNextDeferredRPCDelegate;
TDelegate<void()> WaitForServersToSyncDelegate;

TMulticastDelegate<void(const FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId)> OnObjectDataSentDelegate;
TMulticastDelegate<void(const TSet<UObject*>& MigratedObjects, FRemoteServerId RemoteServerId)> OnObjectsSentDelegate;
TMulticastDelegate<void(const FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId)> OnObjectDataReceivedDelegate;
TMulticastDelegate<void(FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId)> OnObjectDataDeniedDelegate;
TMulticastDelegate<void(const TArray<UObject*>& MigratedObjects, FRemoteServerId RemoteServerId)> OnObjectsReceivedDelegate;

TDelegate<void(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId DatabaseId, FRemoteObjectData& ObjectData)> StoreRemoteObjectDataDelegate;
TDelegate<void(uint32 RequestToken, FRemoteServerId RequestPriority, FRemoteObjectId ObjectId, FRemoteServerId DatabaseId, FRemoteServerId DestinationServerId)> RestoreRemoteObjectDataDelegate;

TDelegate<void()> PhysicsQueryBeginRequestDelegate;
TDelegate<bool()> PhysicsQueryTickDelegate;
TDelegate<void()> PhysicsQueryEndRequestDelegate;

TMulticastDelegate<void()> OnTransactionCompletedDelegate;
TMulticastDelegate<void()> OnTransactionAbortedDelegate;

FString DebugLastAbortReason;

UObject* MigrateObjectFromObjectData(FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId, EObjectMigrationFlags ObjectFlags);

/**
 * Remote object transfer queue. 
 * Queued requests (both send and receive) are processed on the game thread since some systems (like RPCs) that are used for transfering object data are GT-only
 */
class FRemoteObjectTransferQueue
{
public:
	TArray<FRemoteObjectId> LockedObjects;
	TArray<FRemoteObjectId> RequestedObjects;
	TAtomic<uint32> ActiveRequestToken;
	TAtomic<uint32> NextActiveRequestToken;
	FRemoteServerId ActiveRequestPriority;
	int32 PendingRequests = 0;

	void BeginRequest(FRemoteServerId Priority)
	{
		check(!AutoRTFM::IsClosed());

		// we expect to not have an active request token
		check(ActiveRequestToken.Load() == 0);

		// we expect the object lists to be empty
		check(LockedObjects.Num() == 0);
		check(RequestedObjects.Num() == 0);

		// we expect to not be currently waiting for any requests
		check(PendingRequests == 0);

		uint32 ExpectedToken = 0u;
		bool TokenExchangeSuccess = ActiveRequestToken.CompareExchange(ExpectedToken, (NextActiveRequestToken.Load() % 32000) + 1000);
		check(TokenExchangeSuccess);

		ActiveRequestPriority = Priority;
		NextActiveRequestToken++;
	}

	void EndRequest()
	{
		check(!AutoRTFM::IsClosed());

		// we expect to have an active request token
		uint32 OldToken = ActiveRequestToken.Exchange(0u);
		check(OldToken != 0);

		// we expect to have no pending network requests
		check(PendingRequests == 0);

		// clear the object lists
		LockedObjects.Reset();
		RequestedObjects.Reset();

		// clear the priority
		ActiveRequestPriority = FRemoteServerId();
	}

	void RequestRemoteObject(uint32 RequestToken, FRemoteServerId RequestPriority, FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)
	{
		check(!AutoRTFM::IsClosed());

		// Request an object from remote server
		if (CurrentOwnerServerId != DatabaseId)
		{
			RequestRemoteObjectDelegate.Execute(RequestToken, RequestPriority, ObjectId, CurrentOwnerServerId, DestinationServerId);
		}
		else
		{
			RestoreRemoteObjectDataDelegate.Execute(RequestToken, RequestPriority, ObjectId, DatabaseId, GetGlobalServerId());
		}
	}

	/**
	* Sends an object to a remote server (adds a send request)
	* @param ObjectId Id of the object being requested
	* @param DestinationServerId Remote server id
	* @param ObjectData Object data to send. Send request takes ownership of the data
	* @return Future that's going to receive the object data
	*/
	void SendRemoteObject(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId, FRemoteObjectData* ObjectData)
	{
		check(!AutoRTFM::IsClosed());
		RemoteObjectTransferDelegate.Execute(RequestToken, ObjectId, DestinationServerId, *ObjectData);
	}

	void SendDeniedRemoteObject(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)
	{
		check(!AutoRTFM::IsClosed());
		RemoteObjectDeniedTransferDelegate.Execute(RequestToken, ObjectId, DestinationServerId);
	}

	/**
	* Fullfils receive request
	* @param ObjectId Id of the object that was requested
	* @param Data Object data. Data ownership is transferred to the receive request (if it exists)
	* @return True if a receive request for the specified object exists (and object data ownership was transferred), false otherwise
	*/
	void FulfillReceiveRequest(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId, FRemoteObjectData* ObjectData)
	{
		check(!AutoRTFM::IsClosed());

		bool bMatchesActiveRequest = (RequestToken == ActiveRequestToken.Load());
		bool bFoundRequest = (RequestedObjects.Find(ObjectId) != INDEX_NONE);
		bool bAlreadyLocked = (LockedObjects.Find(ObjectId) != INDEX_NONE);

		// locked objects are ones that we believe to be local - it should be impossible for
		// another server to send us an object that we already have
		check(!bAlreadyLocked);

		UE_LOG(LogRemoteObject, Verbose, TEXT("     : FulfillReceiveRequest(%u) %s (was requested: %d, token matches: %d)"), RequestToken, *ObjectId.ToString(), bFoundRequest, bMatchesActiveRequest);

		const bool bAssignedOwnership = (RequestToken == PushMigrationRequestToken);
		EObjectMigrationFlags MigrationFlags = bAssignedOwnership ? EObjectMigrationFlags::Acquire : EObjectMigrationFlags::Receive;
		UObject* Result = MigrateObjectFromObjectData(*ObjectData, RemoteServerId, MigrationFlags);
		checkf(UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Result) == ObjectId, TEXT("PeerId:%s requested object %s migration from PeerId:%s but received %s"),
			*GetGlobalServerId().ToString(), *ObjectId.ToString(), *RemoteServerId.ToString(), *UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Result).ToString());

		UE_LOG(LogRemoteObject, Verbose, TEXT("     : FulfillReceiveRequest(%u) %s DONE"), RequestToken, *ObjectId.ToString());

		if (bFoundRequest)
		{
			// we received an object that we requested (was either push migrated or directly responded to),
			// so now consider it locked
			LockedObjects.Add(ObjectId);
		}

		if (bMatchesActiveRequest && bFoundRequest)
		{
			PendingRequests--;
		}
	}

	void DenyReceiveRequest(uint32 RequestToken, FRemoteObjectId ObjectId)
	{
		check(!AutoRTFM::IsClosed());

		bool bMatchesActiveRequest = (RequestToken == ActiveRequestToken.Load());
		bool bFoundRequest = (RequestedObjects.Find(ObjectId) != INDEX_NONE);

		UE_LOG(LogRemoteObject, Verbose, TEXT("     : DenyReceiveRequest(%u) %s, (was requested: %d, token matches: %d)"), RequestToken, *ObjectId.ToString(), bFoundRequest, bMatchesActiveRequest);

		if (bMatchesActiveRequest && bFoundRequest)
		{
			PendingRequests--;
		}
	}
};

FRemoteObjectTransferQueue GTransferQueue;

void RequestObjectData(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)
{
	check(!AutoRTFM::IsClosed());

	check(GTransferQueue.ActiveRequestToken.Load() != 0);
	GTransferQueue.RequestRemoteObject(GTransferQueue.ActiveRequestToken.Load(), GTransferQueue.ActiveRequestPriority, ObjectId, CurrentOwnerServerId, DestinationServerId);
}

UObject* MigrateObjectFromObjectData(FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId, EObjectMigrationFlags MigrationFlags)
{
	using namespace UE::RemoteObject::Serialization;
	check(!AutoRTFM::IsClosed());

	// Notify that object data has been migrated from a remote server
	OnObjectDataReceivedDelegate.Broadcast(ObjectData, RemoteServerId);

	TArray<UObject*> ReceivedObjects;
	int32 RequestedObjectIndex = DeserializeObjectData(ObjectData, ReceivedObjects);

	checkf(ReceivedObjects.Num() > 0, TEXT("PeerId:%s unable to deserialize object data (%d bytes)"), *GetGlobalServerId().ToString(), ObjectData.Bytes.Num());

	if (ReceivedObjects.Num() > 0)
	{
		for(int32 SubObjectIndex = 1; SubObjectIndex < ReceivedObjects.Num(); SubObjectIndex++)
		{
			FRemoteObjectId SubObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(ReceivedObjects[SubObjectIndex]);
			UE_LOG(LogRemoteObjectD, Verbose, TEXT("         subobject[%2d] : %s"), SubObjectIndex, *SubObjectId.ToString());
		}
		UE_LOG(LogRemoteObjectD, Verbose, TEXT("         <done listing subobjects>"));
	}

#if UE_WITH_REMOTE_OBJECT_HANDLE
	FPostMigrateParams PostMigrateParams;
	PostMigrateParams.RequestingServerId = RemoteServerId;
	PostMigrateParams.DestinationServerId = GetGlobalServerId();
	PostMigrateParams.MigrationFlags = MigrationFlags;
	for (UObject* ReceivedObject : ReceivedObjects)
	{
		ReceivedObject->PostMigrate(PostMigrateParams);
	}
#endif

	// Notify that objects have been migrated from a remote server
	OnObjectsReceivedDelegate.Broadcast(ReceivedObjects, RemoteServerId);

	return ReceivedObjects[RequestedObjectIndex];
} 

void MigrateObjectFromRemoteServer(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, UObject* DestinationOuter)
{
	// ensure the request is added in the Open so after we abort it is preserved
	bool bAdded = false;

	if (!AutoRTFM::IsClosed())
	{
		// if we are not in a transaction (dev/test workflow), begin a
		// temp request
		GTransferQueue.BeginRequest(GetGlobalServerId());
	}

	UE_AUTORTFM_OPEN
	{
		// it's possible a prefetch already added this to the RequestedObjects list
		bAdded = (GTransferQueue.RequestedObjects.Find(ObjectId) == INDEX_NONE);

		if (bAdded)
		{
			GTransferQueue.RequestedObjects.Add(ObjectId);
		}

		UE_LOG(LogRemoteObject, Verbose, TEXT("Aborting transaction, need obj id %s on server %s"),
			*ObjectId.ToString(),
			*CurrentOwnerServerId.ToString());
		
		if (UE_LOG_ACTIVE(LogRemoteObject, VeryVerbose))
		{
			ANSICHAR HumanReadableString[8192] = { 0 };
			constexpr int32 SkipNumCalls = 5;
			FGenericPlatformStackWalk::StackWalkAndDump(HumanReadableString, sizeof(HumanReadableString), SkipNumCalls);
			UE_LOG(LogRemoteObject, VeryVerbose, TEXT("Callstack: %hs"), HumanReadableString);
		}
	};

	if (AutoRTFM::IsClosed())
	{
		// TODO: DO we want to log when we're pulling over an object we've NEVER known about?!
		// 
		// if we are in a transaction, abort so the outer handler can renegotiate object transfers and retry
		SetAbortReason(TEXT("object migration"));
		AutoRTFM::AbortTransaction();
	}
	else
	{
		// if we are not in a transaction, request the object 
		// (which should immediately get it) and end the request
		GTransferQueue.PendingRequests++;
		UE::RemoteObject::Handle::RequestObject(ObjectId);
		GTransferQueue.EndRequest();
	}
}

void MigrateObjectToRemoteServer(uint32 RequestToken, UObject* Object, FRemoteServerId DestinationServerId)
{
	MigrateObjectToRemoteServerWithExplicitPriority(RequestToken, GetGlobalServerId(), Object, DestinationServerId);
}

void MigrateObjectToRemoteServerWithExplicitPriority(uint32 RequestToken, FRemoteServerId RequestPriority, UObject* Object, FRemoteServerId DestinationServerId)
{
	using namespace UE::RemoteObject::Serialization;
	using namespace UE::RemoteObject::Private;

	check(!AutoRTFM::IsClosed());

	FRemoteObjectId ObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object);

	UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%u) sending obj %s [%s] (isremote %d) (%d locked objs)"), RequestToken, *ObjectId.ToString(), *Object->GetName(), Handle::IsRemote(Object), GTransferQueue.LockedObjects.Num());

	// is the object locked?
	bool bIsObjectLocked = false;

	for (int32 LockedObjectIndex = 0; LockedObjectIndex < GTransferQueue.LockedObjects.Num(); LockedObjectIndex++)
	{
		FRemoteObjectId LockedObjectId = GTransferQueue.LockedObjects[LockedObjectIndex];

		if (LockedObjectId == ObjectId)
		{
			// do we give it up, or deny their request?
			if(GTransferQueue.ActiveRequestPriority < RequestPriority)
			{
				// we are higher priority, send a deny response
				bIsObjectLocked = true;

				UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%u) DENYING request for %s because it's locked"), RequestToken, *LockedObjectId.ToString());
				RemoteObjectDeniedTransferDelegate.Execute(RequestToken, LockedObjectId, DestinationServerId);
			}
			else
			{
				UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%u) GIVING UP our locked %s"), RequestToken, *LockedObjectId.ToString());

				// unlock the object from ourselves
				GTransferQueue.LockedObjects.RemoveAt(LockedObjectIndex, EAllowShrinking::No);
			}

			break;
		}
	}

	if (!bIsObjectLocked)
	{
		UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%u) serializing obj %s (isremote %d)"), RequestToken, *ObjectId.ToString(), Handle::IsRemote(Object));

		// send the object
		TSet<UObject*> SentObjects;
		FRemoteObjectData* ObjectData = SerializeObjectData(Object, SentObjects);

		UE_LOG(LogRemoteObject, VeryVerbose, TEXT("     : MigrateObjectToRemoteServer(%u) serialization complete obj %s (isremote %d)"), RequestToken, *ObjectId.ToString(), Handle::IsRemote(Object));

		for(UObject* SO : SentObjects)
		{
			FRemoteObjectId SubObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(SO);
			UE_LOG(LogRemoteObject, Verbose, TEXT("         sent subobject : %s [%s]"), *SubObjectId.ToString(), *GetNameSafe(SO));
		}

		// Notify that object data has been migrated (actually will be but SendObjectData does a MoveTemp on the data)
		OnObjectDataSentDelegate.Broadcast(*ObjectData, DestinationServerId);

		GTransferQueue.SendRemoteObject(RequestToken, ObjectId, DestinationServerId, ObjectData);

		checkf(SentObjects.Num() > 0, TEXT("PeerId:%s unable to migrate object %s to PeerId:%s"), *GetGlobalServerId().ToString(), *UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object).ToString(), *DestinationServerId.ToString());

		{
			// PostMigrate callbacks may be manipulating migrated objects and may try to migrate them back so prevent that from happening since
			// they all will be destroyed anyway
			FUnsafeToMigrateScope UnsafeToMigrateScope;

			// Notify that objects have been migrated to a remote server
			OnObjectsSentDelegate.Broadcast(SentObjects, DestinationServerId);

			// Are we loaning it out or changing ownership?
			const bool bOwnershipChange = (RequestToken == PushMigrationRequestToken);
			FPostMigrateParams PostMigrateParams;
			PostMigrateParams.RequestingServerId = RequestPriority;
			PostMigrateParams.DestinationServerId = DestinationServerId;
			PostMigrateParams.MigrationFlags = bOwnershipChange ? EObjectMigrationFlags::Reassign : EObjectMigrationFlags::Loan;
			for (UObject* SentObject : SentObjects)
			{
#if UE_WITH_REMOTE_OBJECT_HANDLE
				SentObject->PostMigrate(PostMigrateParams);
#endif
				MarkAsRemote(SentObject, DestinationServerId);
			}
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

void MigrateObjectToRemoteServer(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)
{
	MigrateObjectToRemoteServerWithExplicitPriority(RequestToken, GetGlobalServerId(), ObjectId, DestinationServerId);
}

void MigrateObjectToRemoteServerWithExplicitPriority(uint32 RequestToken, FRemoteServerId RequestPriority, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Serialization;
	using namespace UE::RemoteObject::Private;

	UE_LOG(LogRemoteObject, Verbose, TEXT("MigrateObjectToRemoteServer(%u) obj %s to %s"), RequestToken, *ObjectId.ToString(), *DestinationServerId.ToString());

	UObject* Object = StaticFindObjectFastInternal(ObjectId);
	if (Object && !IsRemote(Object))
	{
		UE_LOG(LogRemoteObject, VeryVerbose, TEXT("    : MigrateObjectToRemoteServer(%u) found obj %s"), RequestToken, *ObjectId.ToString());
		MigrateObjectToRemoteServerWithExplicitPriority(RequestToken, RequestPriority, Object, DestinationServerId);
	}
	else
	{
		FRemoteObjectStub* RemoteObjectStub = FindRemoteObjectStub(ObjectId);

		if (RemoteObjectStub)
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("    : MigrateObjectToRemoteServer(%u) did not find obj %s (we do have a stub)"), RequestToken,*ObjectId.ToString());
		}
		else
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("    : MigrateObjectToRemoteServer(%u) did not find obj %s (also no stub)"), RequestToken,*ObjectId.ToString());
		}

		FRemoteServerId CurrentResidentServerId = RemoteObjectStub ? RemoteObjectStub->ResidentServerId : ObjectId.GetServerId();
		checkf(CurrentResidentServerId != GetGlobalServerId(), TEXT("PeerId:%s attempting to forward request for object %s to PeerId:%s but object location is unknown"), 
			*GetGlobalServerId().ToString(), *ObjectId.ToString(), *DestinationServerId.ToString());

		if (CurrentResidentServerId != DestinationServerId)
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("    : MigrateObjectToRemoteServer(%u) forwarding request (we believe %s owns the Object)"), RequestToken, *CurrentResidentServerId.ToString());
			GTransferQueue.RequestRemoteObject(RequestToken, RequestPriority, ObjectId, CurrentResidentServerId, DestinationServerId);
		}
		else
		{
			UE_LOG(LogRemoteObject, Verbose, TEXT("    : MigrateObjectToRemoteServer(%u) denying request %s (we believe %s already has the Object)"), RequestToken, *ObjectId.ToString(), *CurrentResidentServerId.ToString());
			RemoteObjectDeniedTransferDelegate.Execute(RequestToken, ObjectId, DestinationServerId);
		}
	}
}

void OnObjectDataReceived(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId, FRemoteObjectData* Data)
{
	check(!AutoRTFM::IsClosed());
	GTransferQueue.FulfillReceiveRequest(RequestToken, ObjectId, RemoteServerId, Data);
}

void OnObjectDataDenied(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId)
{
	check(!AutoRTFM::IsClosed());
	GTransferQueue.DenyReceiveRequest(RequestToken, ObjectId);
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
		// it's possible a previous prefetch or strong fetch already added this to the RequestedObjects list
		bAdded = (GTransferQueue.RequestedObjects.Find(ObjectId) == INDEX_NONE);

		if (bAdded)
		{
			GTransferQueue.RequestedObjects.Add(ObjectId);
			UE_LOG(LogRemoteObject, Verbose, TEXT("PrefetchRemoteObject(%u) : obj %s"), GTransferQueue.ActiveRequestToken.Load(), *ObjectId.ToString());
		}
	};
}

void ExecuteTransactionalWithExplicitPriority(FRemoteServerId WorkPriority, const TFunctionRef<void(void)>& Work)
{
	ExecuteTransactionalInternal(WorkPriority, Work);
}

void ExecuteTransactional(const TFunctionRef<void(void)>& Work)
{
	ExecuteTransactionalWithExplicitPriority(GetGlobalServerId(), Work);
}

void ExecuteTransactionalInternal(FRemoteServerId InWorkPriority, const TFunctionRef<void(void)>& InWork)
{
	check(!AutoRTFM::IsClosed());

	TArray<TTuple<FRemoteServerId, TFunction<void(void)>>> PendingWorks;
	// it's not possible to construct a TFunction from a TFunctionRef, but it's 
	// safe to do in this context so we just wrap the TFunctionRef in a lambda
	PendingWorks.Add(TTuple<FRemoteServerId, TFunction<void(void)>>(InWorkPriority, [&InWork](){ InWork(); }));

	uint32 LocalIterationNumber = 0;

	while (PendingWorks.Num() > 0)
	{
		LocalIterationNumber++;

		// first check for higher priority work and insert it at the front
		// this causes requests received later to be put at the start, because
		// earlier requests could be dependent on later ones completing
		for(;;)
		{
			TTuple<FRemoteServerId, TFunction<void(void)>> NewWork = FetchDeferredRPCDelegate.Execute(PendingWorks[0].Get<0>());
			if(NewWork.Get<0>().IsValid())
			{
				PendingWorks.Insert(NewWork, 0);
			}
			else
			{
				break;
			}
		}

		TTuple<FRemoteServerId, TFunction<void(void)>> ExecutingWork = PendingWorks[0];
		FRemoteServerId ExecutingWorkPriority = ExecutingWork.Get<0>();

		GTransferQueue.BeginRequest(ExecutingWorkPriority);

		PhysicsQueryBeginRequestDelegate.ExecuteIfBound();

		UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("-- ExecuteTransactional : iteration %u request %u pri %s --"), LocalIterationNumber, GTransferQueue.ActiveRequestToken.Load(), *ExecutingWorkPriority.ToString());

		// we might run through this loop after the work succeeds in the case
		// that the work prefetches objects that it doesn't access
		bool bWorkSucceeded = false;

		for (;;)
		{
			// we need to check to see if there is any higher priority work
			// that we need to context switch to
			bool bRequiresContextSwitch = false;
			for (;;)
			{
				TTuple<FRemoteServerId, TFunction<void(void)>> NewWork = FetchDeferredRPCDelegate.Execute(ExecutingWorkPriority);
				if (NewWork.Get<0>().IsValid())
				{
					PendingWorks.Insert(NewWork, 0);
					bRequiresContextSwitch = true;
				}
				else
				{
					break;
				}
			}

			if (bRequiresContextSwitch)
			{
				break;
			}

			UE_LOG(LogRemoteObjectD, Verbose, TEXT("   : %d locked objs :"), GTransferQueue.LockedObjects.Num());
			for (FRemoteObjectId ObjectId : GTransferQueue.LockedObjects)
			{
				UE_LOG(LogRemoteObjectD, Verbose, TEXT("       %s"), *ObjectId.ToString());
			}

			UE_LOG(LogRemoteObjectD, Verbose, TEXT("   : %d requested objs :"), GTransferQueue.RequestedObjects.Num());
			for (FRemoteObjectId ObjectId : GTransferQueue.RequestedObjects)
			{
				UE_LOG(LogRemoteObjectD, Verbose, TEXT("       %s"), *ObjectId.ToString());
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

			UE_LOG(LogRemoteObjectD, Verbose, TEXT("   : ObjectsToRequest: %d entries"), ObjectsToRequest.Num());

			// send the requests... slowly for now (to avoid straining the network subsystem)
			int32 RequestsSent = 0;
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
						UE_LOG(LogRemoteObjectD, Verbose, TEXT("   : marking %s as locked, it is already local"), *RequestedObjectId.ToString());
					}
					else
					{
						GTransferQueue.PendingRequests++;
						UE_LOG(LogRemoteObjectD, Verbose, TEXT("   : sent request for %s (%d pending requests)"), *RequestedObjectId.ToString(), GTransferQueue.PendingRequests);
					}
				}

				// pump the network
				TickNetworkDelegate.ExecuteIfBound();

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

				double TimeNow = FPlatformTime::Seconds();
				if (TimeNow > LastWaitingPrintTime + 1.0)
				{
					UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("   : waiting for %d responses..."), GTransferQueue.PendingRequests);
					LastWaitingPrintTime = TimeNow;
				}
			}

			if (!PhysicsQueryTickDelegate.Execute())
			{
				// physics doesn't have all responses yet, try again
				continue;
			}

			// now we also might have migrated objects away, so check to see if LockedObjects == RequestedObjects
			if(GTransferQueue.LockedObjects.Num() != GTransferQueue.RequestedObjects.Num())
			{
				UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("   : locked count %d mismatches requests %d, did we give up locked objects? trying again..."), GTransferQueue.LockedObjects.Num(), GTransferQueue.RequestedObjects.Num());

				// try again!
				continue;
			}

			UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("   : READY: all %d requested objects are locked"), GTransferQueue.RequestedObjects.Num());

			// all of the requested objects are locked, try to perform the work
			if (!bWorkSucceeded)
			{
				DebugLastAbortReason = TEXT("");

				AutoRTFM::ETransactionResult WorkTransactResult = AutoRTFM::Transact([&ExecutingWork](){ ExecutingWork.Get<1>()(); });

				if (WorkTransactResult == AutoRTFM::ETransactionResult::AbortedByRequest)
				{
					// the work aborted, it should have inserted a new requested object, retry
					UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("   : work ABORTED (%s)"), *DebugLastAbortReason);
					OnTransactionAbortedDelegate.Broadcast();
				}
				else
				{
					UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("   : work COMPLETED!"));

					bWorkSucceeded = true;
					OnTransactionCompletedDelegate.Broadcast();

					if (GTransferQueue.LockedObjects.Num() == GTransferQueue.RequestedObjects.Num())
					{
						// the work succeeded and no more object requests were made, we're all done!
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

		// if we get here and the work was successfully executed, we're done
		// otherwise, we broke out of the request because there are higher
		// priority pending requests that need to be serviced so we need
		// to loop back to the top
		if (bWorkSucceeded)
		{
			UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("-- ExecuteTransactional %u DONE --"), GTransferQueue.ActiveRequestToken.Load());
		}
		else
		{
			UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("-- ExecuteTransactional %u ABANDONED, context switching to higher priority work --"), GTransferQueue.ActiveRequestToken.Load());
		}

		GTransferQueue.EndRequest();

		PhysicsQueryEndRequestDelegate.ExecuteIfBound();

		if (bWorkSucceeded)
		{
			// remove this work from the list
			PendingWorks.RemoveAt(0, EAllowShrinking::No);
		}

		if (PendingWorks.Num() == 0)
		{
			// if we have no more pending work, then we are done executing what
			// we came here to execute. but before we start going back to find more
			// work for ourselves, try to process any pending RPCs by searching
			// for any priority available to help unblock other servers
			TTuple<FRemoteServerId, TFunction<void(void)>> NewWork = FetchDeferredRPCDelegate.Execute(FRemoteServerId());
			if (NewWork.Get<0>().IsValid())
			{
				PendingWorks.Add(NewWork);
			}
		}
	}
}

void WaitForServersToSync()
{
	UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("-- WaitForServersToSync --"));
	WaitForServersToSyncDelegate.ExecuteIfBound();
}

void SetAbortReason(FStringView Reason)
{
	UE_AUTORTFM_OPEN
	{
		DebugLastAbortReason = Reason;
	};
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
			StoreRemoteObjectDataDelegate.Execute(PushMigrationRequestToken, FRemoteObjectId(OutermostUnreachableRemoteReference), DatabaseId, *ObjectData);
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