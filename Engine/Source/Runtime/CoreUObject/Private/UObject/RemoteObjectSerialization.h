// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/RemoteObjectTransfer.h"

struct FRemoteObjectStub;

namespace UE::RemoteObject::Serialization
{
	/**
	* Basic information needed to construct deserialized remote object (this information does not get serialized in UObject::Serialize())
	*/
	struct FRemoteObjectHeader
	{
		FName Name;
		FRemoteObjectId RemoteId;
		TObjectPtr<UClass> Class;
		TObjectPtr<UObject> Outer;
		TObjectPtr<UObject> Archetype;
		int32 InternalFlags = 0;

		/** Transient (SerialNumber is local-only but it's stored here for convenience when deserializing object data) */
		int32 SerialNumber = 0;
	};

	/**
	* Basic information needed to construct remote (sub)object
	*/
	struct FRemoteObjectConstructionParams
	{
		FName Name;
		FRemoteObjectId OuterId;
		FRemoteObjectId RemoteId;
		int32 SerialNumber = 0;
	};

	/**
	* Stores basic information for constructing remote (sub)objects.
	* Prevents unnecessary calls to FRemoteObjectId::Generate() when constructing default subobjects (or in general objects constructed in remote objects' constructors)
	* Sets the SerialNumber during subobject construction so that any weak pointers also constructed in constructors that may point to a subobject, has the correct SerialNumber
	*/
	class FRemoteObjectConstructionOverrides
	{
		TArray<FRemoteObjectConstructionParams> Overrides;

	public:

		explicit FRemoteObjectConstructionOverrides(const TArray<FRemoteObjectHeader>& InObjectHeaders);

		/**
		* Finds object construction overrides for an object that will be constricted with the specified Name and Outer
		*/
		const FRemoteObjectConstructionParams* Find(FName InName, UObject* InOuter) const;
	};

	FRemoteObjectData* SerializeObjectData(UObject* Object, TSet<UObject*>& OutObjects);
	void DeserializeObjectData(FRemoteObjectData& ObjectData, TArray<UObject*>& OutReceivedObjects);

} // namespace UE::RemoveObject::Serialization


namespace UE::RemoteObject::Serialization::Disk
{
	void LoadObjectFromDisk(uint32 RequestToken, FRemoteServerId RequestPriority, FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId);
	void SaveObjectToDisk(uint32 RequestToken, FRemoteObjectId ObjectId, FRemoteServerId ServerId, FRemoteObjectData& ObjectData);
}