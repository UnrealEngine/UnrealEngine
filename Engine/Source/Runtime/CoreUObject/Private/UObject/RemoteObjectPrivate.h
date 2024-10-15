// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"

DECLARE_LOG_CATEGORY_EXTERN(LogRemoteObject, Display, All);

namespace UE::RemoteObject::Private
{
	/**
	* Initializes remote objects subsystems
	*/
	void InitRemoteObjects();

	/**
	* Marks object memory as remote and creates its stub
	*/
	void MarkAsRemote(UObject* Object, FRemoteServerId DestinationServerId);

	/**
	* Marks object memory as local
	*/
	void MarkAsLocal(UObject* Object);

	/**
	* Maps an object with its id
	*/
	void MapObject(UObject* Object);

	/**
	* Unmaps object memory from its id
	*/
	void UnmapObject(UObject* Object);

	/**
	* Finds a local object by its unique id
	* @returns Object if it exists in the current processes (and has been mapped with its id)
	*/
	UObject* FindObject(FRemoteObjectId ObjectId);

	/**
	* Finds remote object stub
	*/
	UE::RemoteObject::Handle::FRemoteObjectStub* FindRemoteObjectStub(FRemoteObjectId ObjectId);
}

namespace UE::RemoteObject::Transfer::Private
{
	/**
	* Stores unreachable objects to database
	*/
	void StoreObjectToDatabase(UObject* Object);

	/**
	* Processes remote object requests (send and receive requests)
	*/
	void TickRemoteObjectRequests();
}