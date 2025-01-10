// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "UObject/RemoteObjectTypes.h"
#include "UObject/Class.h"
#include "Async/Async.h"

enum class EObjectMigrationFlags : uint8
{
	Invalid 		= 0,
	Receive			= (1 << 0),
	Send 			= (1 << 1),
	ChangeOwnership = (1 << 2),

	/** Receive an object without changing ownership (implies it will be sent back to the server that loaned it) */
	Borrow = Receive,

	/** Loan an object while retaining ownership (implies the server loaning wants it back) */
	Loan = Send,

	/** Acquired objects mean the receiving side owns the object */
	Acquire = Receive | ChangeOwnership,

	/** Reassign objects to relinquish ownership and assign them to the destination server */
	Reassign = Send | ChangeOwnership,
};
ENUM_CLASS_FLAGS(EObjectMigrationFlags);

struct FPostMigrateParams
{
	/** The server ID that initiated the migration request */
	FRemoteServerId RequestingServerId;

	/** The server ID that the request is destined for */
	FRemoteServerId DestinationServerId;

	/** The flags that determine the semantics of the object migration request */
	EObjectMigrationFlags MigrationFlags;
};

namespace UE::RemoteObject::Transfer
{
	constexpr uint32 PushMigrationRequestToken = 0xFFFFFFFFu;

	/**
	* Execute the Work under an transaction that can catch remote object requests
	* as well as negotiating remote object transfers, retrying the transaction until it succeeds.
	*/
	COREUOBJECT_API void ExecuteTransactional(const TFunctionRef<void(void)>& Work);
	COREUOBJECT_API void ExecuteTransactionalWithExplicitPriority(FRemoteServerId WorkPriority, const TFunctionRef<void(void)>& Work);

	/**
	* (Dev API) Sets a friendly string indicating why we are aborting the current transaction
	*/
	COREUOBJECT_API void SetAbortReason(FStringView Reason);

	/**
	* (Advanced API) Adds the remote object to the current transaction's requested object list, causing
	* the object to be migrated to this server. Does not abort the transaction if the object isn't yet local
	*/
	COREUOBJECT_API void PrefetchRemoteObject(FRemoteObjectId ObjectId, UObject* DestinationOuter);

	/**
	* Called when remote object data has been received from a remote server
	* @param ObjectId Remote object id
	* @param RemoteServerId Server that sent object data
	* @param Data Remote object data. Data ownership is transferred to the remote object queue
	*/
	COREUOBJECT_API void OnObjectDataReceived(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId, FRemoteObjectData* Data);

	/**
	* Called when a remote object request was denied by a remote server
	* @param ObjectId Remote object id
	* @param RemoteServerId Server that owns the object data
	*/
	COREUOBJECT_API void OnObjectDataDenied(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId);

	/**
	* Requests remote object data to be transferred from Current Owner Server to Destination Server
	* @param ObjectId Remote object id
	* @param CurrentOwnerServerId Id of a remote server that is known to currently own the object
	* @param DestinationServerId Id of a remote server that wants to own the object (may be different than the the server that sent the request)
	*/
	COREUOBJECT_API void RequestObjectData(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId);

	/**
	* Migrates an object to a remote server
	* @param Object Local object to migrate
	* @param DestinationServerId Id of a remote server to receive the object
	*/
	COREUOBJECT_API void MigrateObjectToRemoteServer(uint32 RequestToken, UObject* Object, FRemoteServerId DestinationServerId);
	COREUOBJECT_API void MigrateObjectToRemoteServerWithExplicitPriority(uint32 RequestToken, FRemoteServerId RequestPriority, UObject* Object, FRemoteServerId DestinationServerId);

	/**
	* Migrates an object to a remote server
	* @param ObjectId Remote object id
	* @param DestinationServerId Id of a remote server to receive the object
	*/
	COREUOBJECT_API void MigrateObjectToRemoteServer(uint32 RequestToken, FRemoteObjectId Id, FRemoteServerId DestinationServerId);
	COREUOBJECT_API void MigrateObjectToRemoteServerWithExplicitPriority(uint32 RequestToken, FRemoteServerId RequestPriority, FRemoteObjectId Id, FRemoteServerId DestinationServerId);
	
	/**
	* Migrates an object from a remote server (temp function)
	* @param ObjectId Remote object id
	* @param CurrentOwnerServerId Id of a remote server that currently owns the object
	* @param DestinationOuter Optional outer the migrated object should be reparented to
	* @return Migrated object
	*/
	COREUOBJECT_API void MigrateObjectFromRemoteServer(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, UObject* DestinationOuter = nullptr);

	/**
	* Utility that converts FRemoteObjectId to TObjectPtr of a given type. Will not resolve the object if it's not local.
	*/
	UE_DEPRECATED(5.6, "RemoteObjectIdToObjectPtr is deprecated use FObjectPtr(FRemoteObjectId) instead.")
	FORCEINLINE FObjectPtr RemoteObjectIdToObjectPtr(FRemoteObjectId RemoteId)
	{
#if UE_WITH_REMOTE_OBJECT_HANDLE
		return FObjectPtr(UE::CoreUObject::Private::FRemoteObjectHandlePrivate::FromIdNoResolve(RemoteId));
#else
		return FObjectPtr();
#endif
	}

	/**
	* Registers object ID as known to be owned by another server, without migrating it
	* @param ObjectId Remote object id
	* @param OwnerServerId Id of a remote server that currently owns the object
	*/
	COREUOBJECT_API void RegisterRemoteObjectId(FRemoteObjectId Id, FRemoteServerId OwnerServerId);

	/**
	* Registers object for sharing, marking it as owned by the current server
	* @param Object to make shareable
	*/
	COREUOBJECT_API void RegisterSharedObject(UObject* Object);

	/**
	* Establishes a synchronization barrier across all servers
	*/
	COREUOBJECT_API void WaitForServersToSync();

	extern COREUOBJECT_API const FRemoteServerId DatabaseId;

	/** Delegate that transfers object data to another server */
	extern COREUOBJECT_API TDelegate<void(uint32 /*RequestToken*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DestinationServerId*/, FRemoteObjectData& /*ObjectData*/)> RemoteObjectTransferDelegate;

	/** Delegate that handles an object request being denied */
	extern COREUOBJECT_API TDelegate<void(uint32 /*RequestToken*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DestinationServerId*/)> RemoteObjectDeniedTransferDelegate;

	/** Delegate that requests remote object data from CurrentOwnerServerId to be transferred to DestinationServerId */
	extern COREUOBJECT_API TDelegate<void(uint32 /*RequestToken*/, FRemoteServerId /*RequestPriority*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*CurrentOwnerServerId*/, FRemoteServerId /*DestinationServerId*/)> RequestRemoteObjectDelegate;

	/** Delegate that pumps the network and executes RPC handlers */
	extern COREUOBJECT_API TDelegate<void()> TickNetworkDelegate;
	
	/** Fetch the next deferred RPC request **/
	extern COREUOBJECT_API TDelegate<TTuple<FRemoteServerId, TFunction<void(void)>>(FRemoteServerId)> FetchDeferredRPCDelegate;
	extern COREUOBJECT_API TDelegate<TTuple<FRemoteServerId, TFunction<void(void)>>(void)> FetchNextDeferredRPCDelegate;

	/** Delegate that syncs all servers */
	extern COREUOBJECT_API TDelegate<void()> WaitForServersToSyncDelegate;

	/** 
	 * Delegate executed when objects have been migrated from another server. 
	 */
	extern COREUOBJECT_API TMulticastDelegate<void(const FRemoteObjectData& /*ObjectData*/, FRemoteServerId /*RemoteServerId*/)> OnObjectDataReceivedDelegate;

	/**
	 * Delegate executed when objects have been migrated from another server.
	 */
	extern COREUOBJECT_API TMulticastDelegate<void(const TArray<UObject*>& /*MigratedObjects*/, FRemoteServerId /*RemoteServerId*/)> OnObjectsReceivedDelegate;

	/** Delegate executed when object data has been migrated to another server */
	extern COREUOBJECT_API TMulticastDelegate<void(const FRemoteObjectData& /*ObjectData*/, FRemoteServerId /*RemoteServerId*/)> OnObjectDataSentDelegate;

	/** 
	 * Delegate executed when objects have been migrated to another server. Migrated objects can still be resolved with weak pointers but at this point 
	 * any changes to their internal state won't be migrated across to the remote server 
	 */
	extern COREUOBJECT_API TMulticastDelegate<void(const TSet<UObject*>& /*MigratedObjects*/, FRemoteServerId /*RemoteServerId*/)> OnObjectsSentDelegate;

	/** Delegate that stores locally unrachable object data into a database. */
	extern COREUOBJECT_API TDelegate<void(uint32 /*RequestToken*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DatabaseId*/, FRemoteObjectData& /*ObjectData*/)> StoreRemoteObjectDataDelegate;

	/** Delegate that restores object data from a database. */
	extern COREUOBJECT_API TDelegate<void(uint32 /*RequestToken*/, FRemoteServerId /*RequestPriority*/, FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DatabaseId*/, FRemoteServerId /*DestinationServerId*/)> RestoreRemoteObjectDataDelegate;

	/** Physics query delegates **/
	extern COREUOBJECT_API TDelegate<void()> PhysicsQueryBeginRequestDelegate;
	extern COREUOBJECT_API TDelegate<bool()> PhysicsQueryTickDelegate;
	extern COREUOBJECT_API TDelegate<void()> PhysicsQueryEndRequestDelegate;

	/** Delegate executed when a ExecuteTransactional observes a completed AutoRTFM transaction */
	extern COREUOBJECT_API TMulticastDelegate<void()> OnTransactionCompletedDelegate;

	/** Delegate executed when a ExecuteTransactional observes an aborted AutoRTFM transaction */
	extern COREUOBJECT_API TMulticastDelegate<void()> OnTransactionAbortedDelegate;

	extern COREUOBJECT_API void ExecuteTransactionalInternal(FRemoteServerId WorkPriority, const TFunctionRef<void(void)>& Work);

} // namespace UE::RemoveObject::Transfer

struct FRemoteObjectReference
{
private:
	/** Object id being shared with another server */
	FRemoteObjectId ObjectId;
	/** Id of a server that shared the object (last owner of the object) */
	FRemoteServerId ServerId;

public:
	FRemoteObjectReference() = default;

	COREUOBJECT_API explicit FRemoteObjectReference(const FObjectPtr& Ptr);

	template <typename T>
	explicit FRemoteObjectReference(const TObjectPtr<T>& Ptr)
		: FRemoteObjectReference(FObjectPtr(Ptr.GetHandle()))
	{
	}

	COREUOBJECT_API explicit FRemoteObjectReference(const FWeakObjectPtr& WeakPtr);

	template <typename T>
	explicit FRemoteObjectReference(const TWeakObjectPtr<T>& WeakPtr)
		: FRemoteObjectReference((FWeakObjectPtr)WeakPtr)
	{
	}

	COREUOBJECT_API FObjectPtr ToObjectPtr() const;
	COREUOBJECT_API FWeakObjectPtr ToWeakPtr() const;
	COREUOBJECT_API UObject* Resolve() const;

	FORCEINLINE FRemoteObjectId GetRemoteId() const
	{
		return ObjectId;
	}
	FORCEINLINE FRemoteServerId GetSharingServerId() const
	{
		return ServerId;
	}
	FORCEINLINE bool IsRemote() const
	{
		return UE::RemoteObject::Handle::IsRemote(ObjectId);
	}

	bool Serialize(FArchive& Ar)
	{
		Ar << *this;
		return true;
	}

	COREUOBJECT_API bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess);

	friend COREUOBJECT_API FArchive& operator<<(FArchive& Ar, FRemoteObjectReference& Ref);
};

template<>
struct TStructOpsTypeTraits<FRemoteObjectReference> : public TStructOpsTypeTraitsBase2<FRemoteObjectReference>
{
	enum
	{
		WithNetSerializer = true,
		WithSerializer = true,
	};
};