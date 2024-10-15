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


namespace UE::RemoteObject::Transfer
{

const FRemoteServerId DatabaseId(0x3ff);

TDelegate<void(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)> RequestRemoteObjectDelegate;
TDelegate<void(FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId, FRemoteObjectData& ObjectData)> RemoteObjectTransferDelegate;
TDelegate<void()> FlushRemoteObjectRequestsDelegate;

TMulticastDelegate<void(const FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId)> OnObjectDataSentDelegate;
TMulticastDelegate<void(const TSet<UObject*>& MigratedObjects, FRemoteServerId RemoteServerId)> OnObjectsSentDelegate;
TMulticastDelegate<void(const FRemoteObjectData& ObjectData, FRemoteServerId RemoteServerId)> OnObjectDataReceivedDelegate;
TMulticastDelegate<void(const TArray<UObject*>& MigratedObjects, FRemoteServerId RemoteServerId)> OnObjectsReceivedDelegate;

TDelegate<void(FRemoteObjectId ObjectId, FRemoteServerId DatabaseId, FRemoteObjectData& ObjectData)> StoreRemoteObjectDataDelegate;
TDelegate<void(FRemoteObjectId ObjectId, FRemoteServerId DatabaseId, FRemoteServerId DestinationServerId)> RestoreRemoteObjectDataDelegate;

/**
 * Remote object transfer queue. 
 * Queued requests (both send and receive) are processed on the game thread since some systems (like RPCs) that are used for transfering object data are GT-only
 */
class FRemoteObjectTransferQueue
{
	enum class ERequestState : uint8
	{
		None,
		InProgress,
		Complete
	};

	enum class ERequestType : uint8
	{
		Unknown,
		Send,
		Receive,
		Forward
	};

	/** Base class for remote object requests */
	struct FRemoteObjectRequestBase
	{
		/** Unique object id this request is related to */
		FRemoteObjectId ObjectId;
		/** Server Id this request will be sent to */
		FRemoteServerId ServerId;
		/** Type of this request */
		ERequestType Type = ERequestType::Unknown;
		/** Current state of this request */
		ERequestState State = ERequestState::None;

		/** Next request on the list */
		FRemoteObjectRequestBase* Next = nullptr;

		virtual void Process() = 0;
		virtual ~FRemoteObjectRequestBase() = default;
	};

	/**
	* Receive request - requests an object from a remote server
	* Receive request is not complete until a remote server fullfils the request with a 'send' request
	*/
	struct FReceiveRemoteObjectRequest : public FRemoteObjectRequestBase
	{		
		TPromise<TUniquePtr<FRemoteObjectData>> ReceivePromise;
		FRemoteObjectDataFuture ReceiveFuture;

		FReceiveRemoteObjectRequest()
		{
			Type = ERequestType::Receive;
		}
		virtual void Process() override
		{
			if (ServerId != DatabaseId)
			{
				// Request an object from remote server
				RequestRemoteObjectDelegate.Execute(ObjectId, /*CurrentOwner*/ ServerId, GetGlobalServerId());
			}
			else
			{
				RestoreRemoteObjectDataDelegate.Execute(ObjectId, DatabaseId, GetGlobalServerId());
			}
		}
	};

	/**
	* Forward request - forwards receive request for an object to another remote server
	*/
	struct FForwardRemoteObjectRequest : public FRemoteObjectRequestBase
	{
		/** Server Id that wants to receive object data */
		FRemoteServerId DestinationServerId;

		FForwardRemoteObjectRequest()
		{
			Type = ERequestType::Forward;
		}
		virtual void Process() override
		{
			// Request an object from remote server to be sent to another remote server
			RequestRemoteObjectDelegate.Execute(ObjectId, /*CurrentOwner*/ ServerId, DestinationServerId);
			State = ERequestState::Complete;
		}
	};

	/**
	* Send request - sends object data to a remote server
	* Send requests can be insigated either by the current server or be a response to a receive request sent by a remote server
	*/
	struct FSendRemoteObjectRequest : public FRemoteObjectRequestBase
	{
		TUniquePtr<FRemoteObjectData> ObjectData;

		FSendRemoteObjectRequest()
		{
			Type = ERequestType::Send;
		}
		virtual void Process() override
		{
			// Send the associated object data to a remote server
			RemoteObjectTransferDelegate.Execute(ObjectId, ServerId, *ObjectData);
			State = ERequestState::Complete;
		}
	};
	
	FCriticalSection RequestCritical;
	// Request queue. Order of requests needs to be preserved
	FRemoteObjectRequestBase* Head = nullptr;
	FRemoteObjectRequestBase* Tail = nullptr;

	// For quick lookups, receive requests are stored in ID -> Request map
	TMap<FRemoteObjectId, FReceiveRemoteObjectRequest*> IdToReceiveRequestMap;

	/**
	* Find an existing receive request by object id
	* @param ObjectId Remote object id
	* @return Existing receive request or null if not found
	*/
	FORCEINLINE FReceiveRemoteObjectRequest* FindReceiveRequestUnsafe(FRemoteObjectId ObjectId)
	{
		FReceiveRemoteObjectRequest** FoundRequest = IdToReceiveRequestMap.Find(ObjectId);
		if (FoundRequest)
		{
			return *FoundRequest;
		}
		return nullptr;
	}

	/**
	* Appends (links to the list tail) new request
	* @param Request request to link
	*/
	void AddRequest(FRemoteObjectRequestBase* Request)
	{
		if (Tail)
		{
			Tail->Next = Request;
			Tail = Request;
		}
		else
		{
			Tail = Request;
			Head = Request;
		}
		if (Request->Type == ERequestType::Receive)
		{
			IdToReceiveRequestMap.Add(Request->ObjectId, static_cast<FReceiveRemoteObjectRequest*>(Request));
		}
	}

	/**
	* Removes (unlinks) and destroys an existing request
	* @param Request request to unlink and destroy
	* @param Prev Request that was previous to the one being destroyed
	* @return Request following the request being destroyed
	*/
	FRemoteObjectRequestBase* RemoveRequest(FRemoteObjectRequestBase* Request, FRemoteObjectRequestBase* Prev)
	{
		FRemoteObjectRequestBase* Next = Request->Next;
		if (Prev)
		{
			Prev->Next = Next;
		}
		if (Request == Head)
		{
			Head = Next;
		}
		if (Request == Tail)
		{
			Tail = Prev;
		}
		if (Request->Type == ERequestType::Receive)
		{
			IdToReceiveRequestMap.Remove(Request->ObjectId);
		}
		delete Request;
		return Next;
	}
	
public:

	/**
	* Requests an object from a remote server (adds a receive request)
	* @param ObjectId Id of the object being requested
	* @param SourceServerId Remote server id
	* @return Future that's going to receive the object data
	*/
	FRemoteObjectDataFuture RequestRemoteObject(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId)
	{
		FReceiveRemoteObjectRequest* Request = nullptr;
		{
			FScopeLock RequestLock(&RequestCritical);
			Request = FindReceiveRequestUnsafe(ObjectId);
			if (!Request)
			{
				Request = new FReceiveRemoteObjectRequest();
				Request->ObjectId = ObjectId;
				Request->ServerId = CurrentOwnerServerId;
				Request->ReceiveFuture = Request->ReceivePromise.GetFuture().Share();
				AddRequest(Request);
			}
		}
		return Request->ReceiveFuture;
	}

	/**
	* Forwards receive request to a remote server
	* @param ObjectId Id of the object being requested
	* @param CurrentOwnerServerId Remote server id that currently owns the reqested object
	* @param DestinationServerId Remote server id that requests the object ownership
	*/
	void ForwardRemoteObjectRequest(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)
	{
		FForwardRemoteObjectRequest* Request = new FForwardRemoteObjectRequest();
		Request->ObjectId = ObjectId;
		Request->ServerId = CurrentOwnerServerId;
		Request->DestinationServerId = DestinationServerId;

		FScopeLock RequestLock(&RequestCritical);
		AddRequest(Request);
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
		FSendRemoteObjectRequest* Request = new FSendRemoteObjectRequest();
		Request->ObjectId = ObjectId;
		Request->ServerId = DestinationServerId;
		Request->ObjectData = MakeUnique<FRemoteObjectData>(MoveTemp(*ObjectData));

		FScopeLock RequestLock(&RequestCritical);
		AddRequest(Request);
	}

	/**
	* Fullfils receive request
	* @param ObjectId Id of the object that was requested
	* @param Data Object data. Data ownership is transferred to the receive request (if it exists)
	* @return True if a receive request for the specified object exists (and object data ownership was transferred), false otherwise
	*/
	bool FulfillReceiveRequest(FRemoteObjectId ObjectId, FRemoteObjectData* Data)
	{
		FScopeLock RequestLock(&RequestCritical);
		FReceiveRemoteObjectRequest* Request = FindReceiveRequestUnsafe(ObjectId);
		if (Request)
		{
			check(Request->State == ERequestState::InProgress);
			Request->State = ERequestState::Complete;
			TUniquePtr<FRemoteObjectData> UniqueData(Data);
			Request->ReceivePromise.SetValue(MoveTemp(UniqueData));
			return true;
		}
		return false;
	}

	/**
	* Finds an existing receive request
	* @param ObjectId Id of the object the receive request is to be found
	* @return Object data future associated with the existing request (invalid if a receive request for the specified object id was not found)
	*/
	FRemoteObjectDataFuture FindReceiveRequest(FRemoteObjectId ObjectId)
	{
		FScopeLock RequestLock(&RequestCritical);
		FReceiveRemoteObjectRequest* Request = FindReceiveRequestUnsafe(ObjectId);
		if (Request)
		{
			return Request->ReceiveFuture;
		}
		return FRemoteObjectDataFuture();
	}

	/**
	* Processes exiting requests
	* @return true if all requests have been processed and the queue is empty
	*/
	FORCENOINLINE bool Tick()
	{
		FScopeLock RequestLock(&RequestCritical);
		FRemoteObjectRequestBase* Prev = nullptr;
		for (FRemoteObjectRequestBase* Request = Head; Request;)
		{
			if (Request->State == ERequestState::None)
			{
				Request->State = ERequestState::InProgress;
				Request->Process();
			}

			if (Request->State == ERequestState::Complete)
			{
				Request = RemoveRequest(Request, Prev);
			}
			else
			{
				Prev = Request;
				Request = Request->Next;
			}
		}
		return !Head;
	}

	/**
	* Processes exiting requests until the receive request associated with the specified object id is fullfilled
	*/
	FORCENOINLINE void FlushReceiveRequest(FRemoteObjectId ObjectId)
	{
		FRemoteObjectDataFuture RequestFuture = FindReceiveRequest(ObjectId);
		while (RequestFuture.IsValid() && !RequestFuture.IsReady())
		{
			FlushRemoteObjectRequestsDelegate.ExecuteIfBound();
			Tick();
			FPlatformProcess::Sleep(0.0f);
		}
	}
};

FRemoteObjectTransferQueue GTransferQueue;


FRemoteObjectDataFuture RequestObjectData(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)
{
	if (DestinationServerId == GetGlobalServerId())
	{
		return GTransferQueue.RequestRemoteObject(ObjectId, CurrentOwnerServerId);
	}
	else
	{
		GTransferQueue.ForwardRemoteObjectRequest(ObjectId, CurrentOwnerServerId, DestinationServerId);
		// We're not expecting to receive anything on this server
		return FRemoteObjectDataFuture();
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

UObject* MigrateObjectFromRemoteServer(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, UObject* DestinationOuter)
{
	FRemoteObjectDataFuture ObjectFuture = RequestObjectData(ObjectId, CurrentOwnerServerId, /*DestinationServerId*/ GetGlobalServerId());
	if (!ObjectFuture.IsReady())
	{
		// RobM todo: this function should not expect to receive data immediately. Instead we should abort the current transaction after RequestObjectData is called.
		GTransferQueue.FlushReceiveRequest(ObjectId);
	}

	// The below code should probably be moved to FulfillReceiveRequest
	FRemoteObjectData& ObjectData = *ObjectFuture.Get();
	UObject* Result = MigrateObjectFromObjectData(ObjectData, CurrentOwnerServerId, DestinationOuter);
	checkf(UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Result) == ObjectId, TEXT("PeerId:%s requested object %s migration from PeerId:%s but received %s"),
		*GetGlobalServerId().ToString(), *ObjectId.ToString(), *CurrentOwnerServerId.ToString(), *UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Result).ToString());

	return Result;
}

void MigrateObjectToRemoteServer(UObject* Object, FRemoteServerId DestinationServerId)
{
	using namespace UE::RemoteObject::Serialization;
	using namespace UE::RemoteObject::Private;

	TSet<UObject*> SentObjects;	
	FRemoteObjectData* ObjectData = SerializeObjectData(Object, SentObjects);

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

void MigrateObjectToRemoteServer(FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Serialization;
	using namespace UE::RemoteObject::Private;

	UObject* Object = FindObject(ObjectId);
	if (Object)
	{
		MigrateObjectToRemoteServer(Object, DestinationServerId);
	}
	else
	{		
		FRemoteObjectStub* RemoteObjectStub = FindRemoteObjectStub(ObjectId);
		FRemoteServerId CurrentOwnerServerId = RemoteObjectStub ? RemoteObjectStub->RemoteServerId : ObjectId.GetServerId();
		checkf(CurrentOwnerServerId != GetGlobalServerId(), TEXT("PeerId:%s attempting to forward request for object %s to PeerId:%s but object location is unknown"), 
			*GetGlobalServerId().ToString(), *ObjectId.ToString(), *DestinationServerId.ToString());

		// Forward the request to CurrentOwnerServerId
		RequestObjectData(ObjectId, CurrentOwnerServerId, DestinationServerId);
	}
}

void OnObjectDataReceived(FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId, FRemoteObjectData* Data)
{
	if (!GTransferQueue.FulfillReceiveRequest(ObjectId, Data))
	{
		MigrateObjectFromObjectData(*Data, RemoteServerId, nullptr);
	}
} 

void TickRemoteObjectRequests()
{
	UE::RemoteObject::Transfer::GTransferQueue.Tick();
}

void FlushRemoteObjectRequests()
{
	do
	{
		FlushRemoteObjectRequestsDelegate.ExecuteIfBound();
	}
	while (!UE::RemoteObject::Transfer::GTransferQueue.Tick());
}

} // // namespace UE::RemoteObject::Transfer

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

	// Object could a subobject of its outer that is going to be destroyed (and have this function invoked on) later so to make
	// storing to database (disk) consistent with how objects are migrated (root object with its subobjects in one transfer), 
	// find this object's outer that is also unreachable and marked as remote reference
	UObject* OutermostUnreachableRemoteReference = GetOutermostUnreachableRemoteReference(Object);

	TSet<UObject*> SentObjects;
	TUniquePtr<FRemoteObjectData> ObjectData(SerializeObjectData(OutermostUnreachableRemoteReference, SentObjects));
	
	UE::RemoteObject::Transfer::StoreRemoteObjectDataDelegate.Execute(FRemoteObjectId(OutermostUnreachableRemoteReference), DatabaseId, *ObjectData);

	checkf(SentObjects.Num() > 0, TEXT("PeerId:%s unable to store object %s to DatabaseId:%s"), *GetGlobalServerId().ToString(), *FRemoteObjectId(Object).ToString(), *DatabaseId.ToString());

	// At this point the entire leaked object tree is remote with the exception that its current owner server is the database
	for (UObject* SentObject : SentObjects)
	{
		MarkAsRemote(SentObject, DatabaseId);
	}

	checkf(!Object->HasAnyInternalFlags(EInternalObjectFlags::RemoteReference), 
		TEXT("PeerId:%s has object %s still marked as remote reference after storing to database%s"), *FRemoteObjectId(Object).ToString(), *Object->GetPathName(),
		OutermostUnreachableRemoteReference != Object ? *FString::Printf(TEXT(" when storing its outermost remote referenced object %s"), *OutermostUnreachableRemoteReference->GetPathName()) : TEXT("."));
}

} // namespace UE::RemoteObject::Transfer::Private