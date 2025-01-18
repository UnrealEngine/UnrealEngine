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

TDelegate<void(uint32 /*RequestToken*/, FRemoteWorkPriority /*RequestPriority*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*CurrentOwnerServerId*/, FRemoteServerId /*DestinationServerId*/)> RequestRemoteObjectDelegate;
TDelegate<void(uint32 /*RequestToken*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DestinationServerId*/, FRemoteObjectData& /*ObjectData*/)> RemoteObjectTransferDelegate;
TDelegate<void(uint32 /*RequestToken*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DestinationServerId*/)> RemoteObjectDeniedTransferDelegate;
TDelegate<void()> TickNetworkDelegate;
TDelegate<TTuple<FRemoteWorkPriority, TFunction<void(void)>>(FRemoteWorkPriority)> FetchDeferredRPCDelegate;
TDelegate<TTuple<FRemoteWorkPriority, TFunction<void(void)>>(void)> FetchNextDeferredRPCDelegate;
TDelegate<void()> WaitForServersToSyncDelegate;

TMulticastDelegate<void(const FRemoteObjectData& /*ObjectData*/, FRemoteServerId /*RemoteServerId*/)> OnObjectDataSentDelegate;
TMulticastDelegate<void(const TSet<UObject*>& /*MigratedObjects*/, FRemoteServerId /*RemoteServerId*/)> OnObjectsSentDelegate;
TMulticastDelegate<void(const FRemoteObjectData& /*ObjectData*/, FRemoteServerId /*RemoteServerId*/)> OnObjectDataReceivedDelegate;
TMulticastDelegate<void(FRemoteObjectId /*ObjectId*/, FRemoteServerId /*RemoteServerId*/)> OnObjectDataDeniedDelegate;
TMulticastDelegate<void(const TArray<UObject*>& /*MigratedObjects*/, FRemoteServerId /*RemoteServerId*/)> OnObjectsReceivedDelegate;

TDelegate<void(uint32 /*RequestToken*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DatabaseId*/, FRemoteObjectData& /*ObjectData*/)> StoreRemoteObjectDataDelegate;
TDelegate<void(uint32 /*RequestToken*/, FRemoteWorkPriority /*RequestPriority*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DatabaseId*/, FRemoteServerId /*DestinationServerId*/)> RestoreRemoteObjectDataDelegate;

TDelegate<void(FRemoteWorkPriority)> PhysicsQueryBeginRequestDelegate;
TDelegate<bool()> PhysicsQueryTickDelegate;
TDelegate<void()> PhysicsQueryEndRequestDelegate;

TMulticastDelegate<void()> OnTransactionCompletedDelegate;
TMulticastDelegate<void()> OnTransactionAbortedDelegate;

FString DebugLastAbortReason;

UObject* MigrateObjectFromObjectData(FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId, EObjectMigrationFlags ObjectFlags);

void ExecuteTransactionalInternal(FRemoteWorkPriority WorkPriority, const TFunctionRef<void(void)>& Work);

TAtomic<uint32> NextTransactionId;

uint32 GenerateNextTransactionId()
{
	return (NextTransactionId++ % 0x800000u) + 1000u;
}

/**
 * Remote object transfer queue. 
 * Queued requests (both send and receive) are processed on the game thread since some systems (like RPCs) that are used for transfering object data are GT-only
 */
class FRemoteObjectTransferQueue
{
public:
	TArray<FRemoteObjectId> PendingObjectRequests;
	TArray<FRemoteObjectId> RequiredObjects;
	TArray<FRemoteObjectId> RequiredObjectsCanonicalRoot;
	TAtomic<uint32> ActiveRequestToken;
	TAtomic<uint32> NextActiveRequestToken;
	FRemoteWorkPriority ActiveRequestPriority;

	void BeginRequest(FRemoteWorkPriority Priority)
	{
		check(!AutoRTFM::IsClosed());

		// we expect to not have an active request token
		check(ActiveRequestToken.Load() == 0);

		// we expect the object lists to be empty
		check(PendingObjectRequests.Num() == 0);
		check(RequiredObjects.Num() == 0);
		check(RequiredObjectsCanonicalRoot.Num() == 0);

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

		// clear the object lists
		PendingObjectRequests.Reset();
		RequiredObjects.Reset();
		RequiredObjectsCanonicalRoot.Reset();

		// clear the priority
		ActiveRequestPriority = FRemoteWorkPriority();
	}

	void RequestRemoteObject(uint32 RequestToken, FRemoteWorkPriority RequestPriority, FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)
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
		using namespace UE::RemoteObject::Serialization;
		check(!AutoRTFM::IsClosed());

		const int32 PendingRequestIndex = PendingObjectRequests.Find(ObjectId);
		const bool bFoundRequest = (PendingRequestIndex != INDEX_NONE);

		UE_LOG(LogRemoteObject, Verbose, TEXT("     : FulfillReceiveRequest(%u) %s (was requested: %d)"), RequestToken, *ObjectId.ToString(), bFoundRequest);

		const bool bAssignedOwnership = (RequestToken == PushMigrationRequestToken);
		EObjectMigrationFlags MigrationFlags = bAssignedOwnership ? EObjectMigrationFlags::Acquire : EObjectMigrationFlags::Receive;
		UObject* Result = MigrateObjectFromObjectData(*ObjectData, RemoteServerId, MigrationFlags);
		checkf(UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Result) == ObjectId, TEXT("PeerId:%s requested object %s migration from PeerId:%s but received %s"),
			*GetGlobalServerId().ToString(), *ObjectId.ToString(), *RemoteServerId.ToString(), *UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Result).ToString());

		UE_LOG(LogRemoteObject, Verbose, TEXT("     : FulfillReceiveRequest(%u) %s DONE"), RequestToken, *ObjectId.ToString());

		if (bFoundRequest)
		{
			PendingObjectRequests.RemoveAt(PendingRequestIndex);

			const int32 RequiredObjectIndex = RequiredObjects.Find(ObjectId);
			check(RequiredObjectIndex != INDEX_NONE);

			// now that we have the object locally we can discover and update the canonical root object id
			UObject* RootObject = FindCanonicalRootObjectForSerialization(Result);
			RequiredObjectsCanonicalRoot[RequiredObjectIndex] = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(RootObject);
		}
	}

	void DenyReceiveRequest(uint32 RequestToken, FRemoteObjectId ObjectId)
	{
		check(!AutoRTFM::IsClosed());

		const int32 PendingRequestIndex = PendingObjectRequests.Find(ObjectId);
		const bool bFoundRequest = (PendingRequestIndex != INDEX_NONE);

		UE_LOG(LogRemoteObject, Verbose, TEXT("     : DenyReceiveRequest(%u) %s, (was requested: %d)"), RequestToken, *ObjectId.ToString(), bFoundRequest);

		if (bFoundRequest)
		{
			PendingObjectRequests.RemoveAt(PendingRequestIndex);
		}
	}
};

FRemoteObjectTransferQueue GTransferQueue;

void RequestObjectData(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)
{
	check(!AutoRTFM::IsClosed());

	check(GTransferQueue.ActiveRequestToken.Load() != 0);
	GTransferQueue.RequestRemoteObject(GTransferQueue.ActiveRequestToken.Load(), GTransferQueue.ActiveRequestPriority.CreateDependentWorkPriority(), ObjectId, CurrentOwnerServerId, DestinationServerId);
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
		if (UE_LOG_ACTIVE(LogRemoteObjectD, Verbose))
		{
			for(int32 SubObjectIndex = 0; SubObjectIndex < ReceivedObjects.Num(); SubObjectIndex++)
			{
				FRemoteObjectId SubObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(ReceivedObjects[SubObjectIndex]);
				UE_LOG(LogRemoteObjectD, Verbose, TEXT("         subobject[%2d] : %s %s"), SubObjectIndex, *SubObjectId.ToString(), (SubObjectIndex == RequestedObjectIndex) ? TEXT("<requested>") : TEXT(""));
			}
			UE_LOG(LogRemoteObjectD, Verbose, TEXT("         <done listing subobjects>"));
		}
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
		GTransferQueue.BeginRequest(FRemoteWorkPriority());
	}

	UE_AUTORTFM_OPEN
	{
		// it's possible a prefetch already added this to the RequiredObjects list
		bAdded = (GTransferQueue.RequiredObjects.Find(ObjectId) == INDEX_NONE);

		if (bAdded)
		{
			GTransferQueue.RequiredObjects.Add(ObjectId);
			GTransferQueue.RequiredObjectsCanonicalRoot.Add(ObjectId);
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
		UE::RemoteObject::Handle::RequestObject(ObjectId);
		GTransferQueue.EndRequest();
	}
}

void MigrateObjectToRemoteServer(uint32 RequestToken, UObject* Object, FRemoteServerId DestinationServerId)
{
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(GetGlobalServerId(), GenerateNextTransactionId());
	MigrateObjectToRemoteServerWithExplicitPriority(RequestToken, RootWorkPriority, Object, DestinationServerId);
}

void MigrateObjectToRemoteServerWithExplicitPriority(uint32 RequestToken, FRemoteWorkPriority RequestPriority, UObject* Object, FRemoteServerId DestinationServerId)
{
	using namespace UE::RemoteObject::Serialization;
	using namespace UE::RemoteObject::Private;

	check(!AutoRTFM::IsClosed());

	FRemoteObjectId ObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object);

	UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%u %s) %s is requesting obj %s (%s)"), RequestToken, *RequestPriority.ToString(), *DestinationServerId.ToString(), *ObjectId.ToString(), *Object->GetName());

	// find the canonical root object id to use for arbitration
	UObject* const RootObject = FindCanonicalRootObjectForSerialization(Object);
	const FRemoteObjectId CanonicalRootObjectId = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(RootObject);

	// is the object locked?
	bool bIsObjectLocked = false;

	for (int32 RequiredObjectIndex = 0; RequiredObjectIndex < GTransferQueue.RequiredObjectsCanonicalRoot.Num(); RequiredObjectIndex++)
	{
		FRemoteObjectId RequiredObjectId = GTransferQueue.RequiredObjectsCanonicalRoot[RequiredObjectIndex];

		if (RequiredObjectId == CanonicalRootObjectId)
		{
			bool bIsHigherPriority = IsHigherPriority(GTransferQueue.ActiveRequestPriority, RequestPriority);
			bool bIsLowerPriority = IsHigherPriority(RequestPriority, GTransferQueue.ActiveRequestPriority);
			bool bIsEqualPriority = IsEqualPriority(GTransferQueue.ActiveRequestPriority, RequestPriority);

			// we keep our object locked either if the work priority is explicitly higher, or otherwise
			// as a last measure of arbitration we use the server ids when the priorities are equal
			if (bIsHigherPriority)
			{
				// we keep our object locked if our priority is higher
				UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%u) DENYING request for our locked %s because our priority is higher: %s vs %s"), RequestToken, *ObjectId.ToString(), *GTransferQueue.ActiveRequestPriority.ToString(), *RequestPriority.ToString());
				bIsObjectLocked = true;
			}
			else if(bIsEqualPriority && (GetGlobalServerId() < DestinationServerId))
			{
				// if the priorities are equal, we arbitrate based on server id
				UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%u) DENYING request for our locked %s because priority %s is equal, and our server index is lower: %s vs %s"), RequestToken, *ObjectId.ToString(), *GTransferQueue.ActiveRequestPriority.ToString(), *GetGlobalServerId().ToString(), *DestinationServerId.ToString());
				bIsObjectLocked = true;
			}
			else if (bIsLowerPriority)
			{
				UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%u) GRANTING request for our locked %s because our priority is lower: %s vs %s"), RequestToken, *ObjectId.ToString(), *GTransferQueue.ActiveRequestPriority.ToString(), *RequestPriority.ToString());
			}
			else
			{
				UE_LOG(LogRemoteObject, Verbose, TEXT("     : MigrateObjectToRemoteServer(%u) GRANTING request for our locked %s because priority %s is equal, and our server index is higher: %s vs %s"), RequestToken, *ObjectId.ToString(), *GTransferQueue.ActiveRequestPriority.ToString(), *GetGlobalServerId().ToString(), *DestinationServerId.ToString());
			}

			break;
		}
	}

	if (bIsObjectLocked)
	{
		// we are higher priority, send a deny response
		RemoteObjectDeniedTransferDelegate.Execute(RequestToken, ObjectId, DestinationServerId);
	}
	else
	{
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
			PostMigrateParams.RequestingServerId = RequestPriority.GetRootServerId();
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
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(GetGlobalServerId(), GenerateNextTransactionId());
	MigrateObjectToRemoteServerWithExplicitPriority(RequestToken, RootWorkPriority, ObjectId, DestinationServerId);
}

void MigrateObjectToRemoteServerWithExplicitPriority(uint32 RequestToken, FRemoteWorkPriority RequestPriority, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)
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
		// it's possible a previous prefetch or strong fetch already added this to the RequiredObjects list
		bAdded = (GTransferQueue.RequiredObjects.Find(ObjectId) == INDEX_NONE);

		if (bAdded)
		{
			GTransferQueue.RequiredObjects.Add(ObjectId);
			GTransferQueue.RequiredObjectsCanonicalRoot.Add(ObjectId);
			UE_LOG(LogRemoteObject, Verbose, TEXT("PrefetchRemoteObject(%u) : obj %s"), GTransferQueue.ActiveRequestToken.Load(), *ObjectId.ToString());
		}
	};
}

void ExecuteTransactionalWithExplicitPriority(FRemoteWorkPriority WorkPriority, const TFunctionRef<void(void)>& Work)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	ExecuteTransactionalInternal(WorkPriority, Work);
#else
	Work();
#endif
}

void ExecuteTransactional(const TFunctionRef<void(void)>& Work)
{
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(GetGlobalServerId(), GenerateNextTransactionId());
	ExecuteTransactionalWithExplicitPriority(RootWorkPriority, Work);
}

void ExecuteTransactionalInternal(FRemoteWorkPriority InWorkPriority, const TFunctionRef<void(void)>& InWork)
{
	using namespace UE::RemoteObject::Serialization;
	check(!AutoRTFM::IsClosed());

	double LastWaitingPrintTime = FPlatformTime::Seconds();

	TArray<TTuple<FRemoteWorkPriority, TFunction<void(void)>>> PendingWorks;
	// it's not possible to construct a TFunction from a TFunctionRef, but it's 
	// safe to do in this context so we just wrap the TFunctionRef in a lambda
	PendingWorks.Add(TTuple<FRemoteWorkPriority, TFunction<void(void)>>(InWorkPriority, [&InWork](){ InWork(); }));

	uint32 LocalIterationNumber = 0;

	while (PendingWorks.Num() > 0)
	{
		LocalIterationNumber++;

		// first check for higher priority work and insert it at the front
		// this causes requests received later to be put at the start, because
		// earlier requests could be dependent on later ones completing
		for(;;)
		{
			TTuple<FRemoteWorkPriority, TFunction<void(void)>> NewWork = FetchDeferredRPCDelegate.Execute(PendingWorks[0].Get<0>());
			if(NewWork.Get<0>().IsValid())
			{
				UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("-- ExecuteTransactional : iteration %u popped a higher priority RPC --"), LocalIterationNumber);
				PendingWorks.Insert(NewWork, 0);
			}
			else
			{
				break;
			}
		}

		TTuple<FRemoteWorkPriority, TFunction<void(void)>> ExecutingWork = PendingWorks[0];
		FRemoteWorkPriority ExecutingWorkPriority = ExecutingWork.Get<0>();

		GTransferQueue.BeginRequest(ExecutingWorkPriority);

		PhysicsQueryBeginRequestDelegate.ExecuteIfBound(ExecutingWorkPriority);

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
				TTuple<FRemoteWorkPriority, TFunction<void(void)>> NewWork = FetchDeferredRPCDelegate.Execute(ExecutingWorkPriority);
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

			check(GTransferQueue.RequiredObjects.Num() == GTransferQueue.RequiredObjectsCanonicalRoot.Num());

			UE_LOG(LogRemoteObjectD, Verbose, TEXT("   : %d required objs (%d pending requests):"), GTransferQueue.RequiredObjects.Num(), GTransferQueue.PendingObjectRequests.Num());
			for(int32 RequiredObjectIndex = 0; RequiredObjectIndex < GTransferQueue.RequiredObjects.Num(); RequiredObjectIndex++)
			{
				FRemoteObjectId RequestedObjectId = GTransferQueue.RequiredObjects[RequiredObjectIndex];
				FRemoteObjectId CanonicalObjectId = GTransferQueue.RequiredObjectsCanonicalRoot[RequiredObjectIndex];
				UE_LOG(LogRemoteObjectD, Verbose, TEXT("       %s [root %s]"), *RequestedObjectId.ToString(), *CanonicalObjectId.ToString());
			}

			// pump the network
			TickNetworkDelegate.ExecuteIfBound();

			// send the requests... slowly for now (to avoid straining the network subsystem)
			int32 RequestsSent = 0;

			for (int32 RequiredObjectIndex = 0; RequiredObjectIndex < GTransferQueue.RequiredObjects.Num(); RequiredObjectIndex++)
			{
				if (GTransferQueue.PendingObjectRequests.Num() >= 5)
				{
					break;
				}

				FRemoteObjectId RequiredObjectId = GTransferQueue.RequiredObjects[RequiredObjectIndex];

				if (Handle::IsRemote(RequiredObjectId) && (GTransferQueue.PendingObjectRequests.Find(RequiredObjectId) == INDEX_NONE))
				{
					// send one request
					bool bAlreadyHaveObject = UE::RemoteObject::Handle::RequestObject(RequiredObjectId);

					// bAlreadyHaveObject should be false since we already tested IsRemote()
					check(!bAlreadyHaveObject);

					UE_LOG(LogRemoteObjectD, Verbose, TEXT("   : sent request for %s (%s) (%d pending requests)"), *RequiredObjectId.ToString(), *GTransferQueue.ActiveRequestPriority.ToString(), GTransferQueue.PendingObjectRequests.Num());
					GTransferQueue.PendingObjectRequests.Add(RequiredObjectId);
				}

				if (!Handle::IsRemote(RequiredObjectId))
				{
					// discover the canonical root object id
					UObject* const RootObject = FindCanonicalRootObjectForSerialization(StaticFindObjectFastInternal(RequiredObjectId));
					GTransferQueue.RequiredObjectsCanonicalRoot[RequiredObjectIndex] = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(RootObject);
				}
			}

			const double TimeNow = FPlatformTime::Seconds();

			if (!PhysicsQueryTickDelegate.Execute())
			{
				if (TimeNow > LastWaitingPrintTime + 1.0)
				{
					UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("   : waiting for physics responses..."));
					LastWaitingPrintTime = TimeNow;
				}

				// physics doesn't have all responses yet, try again
				continue;
			}

			// do we have all required objects local?
			int32 RemoteObjectCount = 0;
			for (int32 RequiredObjectIndex = 0; RequiredObjectIndex < GTransferQueue.RequiredObjects.Num(); RequiredObjectIndex++)
			{
				if (Handle::IsRemote(GTransferQueue.RequiredObjects[RequiredObjectIndex]))
				{
					RemoteObjectCount++;
				}
			}

			if(RemoteObjectCount > 0)
			{
				if (TimeNow > LastWaitingPrintTime + 1.0)
				{
					UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("   : waiting for %d object responses..."), RemoteObjectCount);
					LastWaitingPrintTime = TimeNow;
				}

				// try again!
				continue;
			}

			UE_LOG(LogRemoteObjectD, VeryVerbose, TEXT("   : READY: all %d required objects are locked"), GTransferQueue.RequiredObjects.Num());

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
					break;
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
			TTuple<FRemoteWorkPriority, TFunction<void(void)>> NewWork = FetchDeferredRPCDelegate.Execute(FRemoteWorkPriority());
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

FString FRemoteWorkPriority::ToString() const
{
	return FString::Format(TEXT("[pri: rsi {0} depth {1} id {2}]"),
		{*GetRootServerId().ToString(),
		GetWorkDepth(),
		GetRootWorkTransactionId()});
}

FRemoteWorkPriority FRemoteWorkPriority::CreateRootWorkPriority(FRemoteServerId ServerId, uint32 TransactionId)
{
	FRemoteWorkPriority Result{};
	uint32 RemoteServerId = 0;
	FMemory::Memcpy(&RemoteServerId, &ServerId, sizeof(FRemoteServerId));

	Result.PackedData |= (static_cast<uint64>(RemoteServerId) << 32);
	Result.PackedData |= (0xFFull << 24);
	Result.PackedData |= (TransactionId & 0xFFFFFFu);
	return Result;
}

FRemoteWorkPriority FRemoteWorkPriority::CreateDependentWorkPriority() const
{
	FRemoteWorkPriority Result = *this;
	Result.PackedData &= 0xFFFFFFFF00FFFFFFull;
	
	// work depth must be non-zero else we would wrap back around
	check(GetWorkDepth() > 0);

	Result.PackedData |= static_cast<uint64>(GetWorkDepth() - 1) << 24;
	return Result;
}

// returns if Lhs is higher priority than Rhs
bool IsHigherPriority(FRemoteWorkPriority Lhs, FRemoteWorkPriority Rhs)
{
	return Lhs.PackedData < Rhs.PackedData;
}

bool IsEqualPriority(FRemoteWorkPriority Lhs, FRemoteWorkPriority Rhs)
{
	// they're equal if neither is higher than the other
	return !IsHigherPriority(Lhs, Rhs) && !IsHigherPriority(Rhs, Lhs);
}

bool IsHigherOrEqualPriority(FRemoteWorkPriority Lhs, FRemoteWorkPriority Rhs)
{
	return IsHigherPriority(Lhs, Rhs) || IsEqualPriority(Lhs, Rhs);
}

FArchive& operator<<(FArchive& Ar, FRemoteWorkPriority& Priority)
{
	Ar << Priority.PackedData;
	return Ar;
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
