// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/RemoteObjectTypes.h"
#include "UObject/ObjectMacros.h"

class UObject;

namespace UE::RemoteObject
{
	/**
	* Returns a unique id associated with this process
	*/
	COREUOBJECT_API FRemoteServerId GetGlobalServerId();

}

namespace UE::RemoteObject::Handle
{
	// Structure that holds basic information about a remote object
	struct FRemoteObjectStub
	{
		FRemoteObjectId Id;
		FRemoteObjectId OuterId;
		FName Name;

		/** SerialNumber this object had on this server */
		int32 SerialNumber = 0;

		/** Server id that currently owns the object */
		FRemoteServerId RemoteServerId;

		FRemoteObjectStub() = default;
		COREUOBJECT_API explicit FRemoteObjectStub(UObject* Object);
	};

	enum class ERemoteReferenceType
	{
		Strong = 0,
		Weak = 1
	};

	/**
	* Resolves a remote object given its stub, aborting the active transaction if the object is unavailable
	* @param Stub Basic data required to migrate a remote object
	* @param RefType Reference type that wants to resolve an object
	* @return Resolved object
	*/
	COREUOBJECT_API UObject* ResolveObject(const FRemoteObjectStub* Stub, ERemoteReferenceType RefType = ERemoteReferenceType::Strong);

	/**
	* Resolves a remote object, aborting the active transaction if the object is unavailable
	* @param Object Object to resolve (remote object memory that has not yet been GC'd)
	* @param RefType Reference type that wants to resolve an object
	* @return Resolved object
	*/
	COREUOBJECT_API UObject* ResolveObject(UObject* Object, ERemoteReferenceType RefType = ERemoteReferenceType::Strong);

	/**
	* Sends a request to a remote server for the object
	* @param Object Object to resolve
	* @return true if the object is already local, false if a request was sent
	*/
	COREUOBJECT_API bool RequestObject(FRemoteObjectId ObjectId);

	/**
	* Resolves a remote object
	* @param Object Object id to resolve
	* @param RefType Reference type that wants to resolve an object
	* @return True if a remote object can be resolved
	*/
	COREUOBJECT_API bool CanResolveObject(FRemoteObjectId ObjectId);

	/**
	* Checks if an object associated with the specified unique id is remote
	* @return True if an object associated with the specified unique id is remote
	*/
	COREUOBJECT_API bool IsRemote(FRemoteObjectId ObjectId);

	/**
	* Checks if an object (memory that has not yet been GC'd) is remote
	* @return True if the object is remote
	*/
	COREUOBJECT_API bool IsRemote(const UObject* Object);
}
