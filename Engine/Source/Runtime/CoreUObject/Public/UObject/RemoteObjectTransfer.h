// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "UObject/RemoteObjectTypes.h"
#include "UObject/Object.h"
#include "Async/Async.h"

namespace UE::RemoteObject::Transfer
{
	using FRemoteObjectDataFuture = TSharedFuture<TUniquePtr<FRemoteObjectData>>;

	/**
	* Called when remote object data has been received from a remote server
	* @param ObjectId Remote object id
	* @param RemoteServerId Server that sent object data
	* @param Data Remote object data. Data ownership is transferred to the remote object queue
	*/
	COREUOBJECT_API void OnObjectDataReceived(FRemoteObjectId ObjectId, FRemoteServerId RemoteServerId, FRemoteObjectData* Data);

	/**
	* Requests remote object data to be transferred from Current Owner Server to Destination Server
	* @param ObjectId Remote object id
	* @param CurrentOwnerServerId Id of a remote server that is known to currently own the object
	* @param DestinationServerId Id of a remote server that wants to own the object (may be different than the the server that sent the request)
	* @return Future that will receive the object data
	*/
	COREUOBJECT_API FRemoteObjectDataFuture RequestObjectData(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId);

	/**
	* Migrates an object to a remote server
	* @param Object Local object to migrate
	* @param DestinationServerId Id of a remote server to receive the object
	*/
	COREUOBJECT_API void MigrateObjectToRemoteServer(UObject* Object, FRemoteServerId DestinationServerId);

	/**
	* Migrates an object to a remote server
	* @param ObjectId Remote object id
	* @param DestinationServerId Id of a remote server to receive the object
	*/
	COREUOBJECT_API void MigrateObjectToRemoteServer(FRemoteObjectId Id, FRemoteServerId DestinationServerId);

	/**
	* Migrates an object from a remote server (temp function)
	* @param ObjectId Remote object id
	* @param CurrentOwnerServerId Id of a remote server that currently owns the object
	* @param DestinationOuter Optional outer the migrated object should be reparented to
	* @return Migrated object
	*/
	COREUOBJECT_API UObject* MigrateObjectFromRemoteServer(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, UObject* DestinationOuter = nullptr);

	/**
	* Utility that converts FRemoteObjectId to TObjectPtr of a given type. Will not resolve the object if it's not local.
	*/
	FORCEINLINE FObjectPtr RemoteObjectIdToObjectPtr(FRemoteObjectId RemoteId)
	{
#if UE_WITH_REMOTE_OBJECT_HANDLE
		return FObjectPtr(UE::CoreUObject::Private::FRemoteObjectHandlePrivate::FromIdNoResolve(RemoteId));
#else
		return FObjectPtr();
#endif
	}

	/**
	* Ticks remote object requests (send and receive requests)
	*/
	COREUOBJECT_API void TickRemoteObjectRequests();

	/**
	* Ticks remote object requests until all have been processed (send and receive requests)
	*/
	COREUOBJECT_API void FlushRemoteObjectRequests();

	extern COREUOBJECT_API const FRemoteServerId DatabaseId;

	/** Delegate that transfers object data to another server */
	extern COREUOBJECT_API TDelegate<void(FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DestinationServerId*/, FRemoteObjectData& /*ObjectData*/)> RemoteObjectTransferDelegate;

	/** Delegate that requests remote object data from CurrentOwnerServerId to be transferred to DestinationServerId */
	extern COREUOBJECT_API TDelegate<void(FRemoteObjectId /*ObjectId*/, FRemoteServerId /*CurrentOwnerServerId*/, FRemoteServerId /*DestinationServerId*/)> RequestRemoteObjectDelegate;

	/** Delegate that flushes remote object requests */
	extern COREUOBJECT_API TDelegate<void()> FlushRemoteObjectRequestsDelegate;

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
	extern COREUOBJECT_API TDelegate<void(FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DatabaseId*/, FRemoteObjectData& /*ObjectData*/)> StoreRemoteObjectDataDelegate;

	/** Delegate that restores object data from a database. */
	extern COREUOBJECT_API TDelegate<void(FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DatabaseId*/, FRemoteServerId /*DestinationServerId*/)> RestoreRemoteObjectDataDelegate;

} // namespace UE::RemoveObject::Transfer

