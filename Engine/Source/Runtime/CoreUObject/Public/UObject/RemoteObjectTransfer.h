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
	* @param Data Remote object data. Data ownership is transferred to the remote object queue
	*/
	COREUOBJECT_API void OnObjectDataReceived(FRemoteObjectId ObjectId, FRemoteObjectData* Data);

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

	/** Delegate that transfers object data to another server */
	extern COREUOBJECT_API TDelegate<void(FRemoteObjectId /*ObjectId*/, FRemoteServerId /*DestinationServerId*/, FRemoteObjectData& /*ObjectData*/)> RemoteObjectTransferDelegate;

	/** Delegate that requests remote object data from CurrentOwnerServerId to be transferred to DestinationServerId */
	extern COREUOBJECT_API TDelegate<void(FRemoteObjectId /*ObjectId*/, FRemoteServerId /*CurrentOwnerServerId*/, FRemoteServerId /*DestinationServerId*/)> RequestRemoteObjectDelegate;

	/** Delegate that flushes remote object requests */
	extern COREUOBJECT_API TDelegate<void()> FlushRemoteObjectRequestsDelegate;

} // namespace UE::RemoveObject::Transfer

