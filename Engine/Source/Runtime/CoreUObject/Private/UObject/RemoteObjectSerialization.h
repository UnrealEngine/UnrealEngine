// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/RemoteObjectTransfer.h"

struct FRemoteObjectStub;

namespace UE::RemoteObject::Serialization
{

	FRemoteObjectData* SerializeObjectData(UObject* Object, TSet<UObject*>& OutObjects);
	void DeserializeObjectData(FRemoteObjectData& ObjectData, UObject* DestinationOuter, TArray<UObject*>& OutReceivedObjects);

} // namespace UE::RemoveObject::Serialization


namespace UE::RemoteObject::Serialization::Disk
{
	void LoadObjectFromDisk(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId);
	void SaveObjectToDisk(FRemoteObjectId ObjectId, FRemoteServerId ServerId, FRemoteObjectData& ObjectData);
}