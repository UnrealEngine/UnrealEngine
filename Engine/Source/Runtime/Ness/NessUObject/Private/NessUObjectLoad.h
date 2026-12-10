// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessBind.h"
#include "NessLinker.h"
#include "NessLoad.h"
#include "NessRead.h"
#include "NessUObjectPacketInternal.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"

class UEnum;
class UObject;
class UStruct;
struct FOverriddenPropertySet;

namespace Ness::UE
{

class FSensitiveName;

////////////////////////////////////////////////////////////////////////////////

// Sections store arrays as a uint32 count followed by the items, see WriteNumAndArray
template<typename T>
TConstArrayView<T> GrabNumAndArray(/* in-out */ FByteReader& It)
{
	const uint32 Num = It.Grab<uint32>();
	return MakeArrayView(reinterpret_cast<const T*>(It.GrabBytes(Num * sizeof(T))), Num);
}

// Reads a StableNames name section from the reader and returns the interned names.
TArray<FSensitiveName> ReadStableNames(FByteReader& It);

////////////////////////////////////////////////////////////////////////////////

// This object represents a FUObjectPacket decoded against the running process: the saved names are
// interned and the saved (StableNames) schemas are validated, translated and mounted.
class FUObjectBatch
{
	UE_NONCOPYABLE(FUObjectBatch);
public:
	// Borrows Packet only during construction (to read names/schemas); retains no view into the packet
	// buffer afterwards.
	FUObjectBatch(const FUObjectPacket& Packet, TPair<FSensitiveName, FSensitiveName> RemapNames);
	~FUObjectBatch();

private:
	friend class FPackageBatchLoader;

	TArray<FSensitiveName>		Names;
	const FSchemaBatch*			TranslatedSchemas = nullptr;
	FSchemaBatchId				MountedBatch;
	TArray<FStructId>			LoadStructIds;
};


////////////////////////////////////////////////////////////////////////////////

class FPackageBatchLoader
{
public:
	FPackageBatchLoader(const IPackageBatchResolver& InResolver, const FCustomBindings& InCustoms, FUObjectPacket&& InPacket,
		TPair<FSensitiveName, FSensitiveName> NameRemap);
	~FPackageBatchLoader();
	[[nodiscard]] bool MatchSchemas() const;
	void Prepare();
	int32 GetObjectNum() const { return ObjectMap.Num(); }
	EObjectPayloadType GetObjectPayloadType(int32 ObjectIndex) const { return ObjectPayloadTypes[ObjectIndex]; }
	void LoadObject(UObject* Dst, int32 ObjectIndex);
	[[nodiscard]] bool LoadProperties(UObject* Dst, int32 ObjectIndex);

private:
	using FMetaSchemasArray = TArray<FStructSchemaId, TInlineAllocator<16>>;
	bool ShouldLoadProperties(int32 ObjectIndex) const;
	void IdentifyMetaTypes(FMetaSchemasArray& OutEnumSchemas, FMetaSchemasArray& OutStructSchemas, FMetaSchemasArray& OutPropertySchemas);
	void CacheParametricPropertySchemas(TConstArrayView<FStructSchemaId> PropertySchemas);
	void LoadAndBindPropertyBags();
	void RefreshLatePlans();
	void SnapshotPlans(uint32 Generation);
	void LoadMetaEnum(UEnum* Enum, int32 ObjectIndex);
	void LoadMetaStruct(UStruct* Struct, int32 ObjectIndex);
	void RefreshAndLoad(UObject* Dst, FStructView In);
	void LoadDefaultInstance(UStruct* Struct, int32 ObjectIndex);
	void RestoreObjectOverrides(UObject* Object, int32 ObjectIndex, FOverriddenPropertySet& Overrides);
	FStructView GetStructView(int32 ObjectIndex) const;
	const FStructView* GetDefaultInstanceView(int32 ObjectIndex) const;

	const FUObjectPacket							Packet;
	const FUObjectBatch								Batch;
	FPackageBatchLoadState							LoadState;
	FLinkerPropertyBindings							BatchCustoms;
	FBindings										Bindings;
	TArray<FStructView>								Objects;
	TConstArrayView<uint32>							ObjectMap;
	TConstArrayView<EObjectPayloadType>				ObjectPayloadTypes;
	TMap<int32, FStructView>						DefaultInstanceViews;
	TArray<FStructView>								PropertyBagViews;
	FLoadBatchPtr									Plans;
	// Schema bind generation the plans were last made against, or PlansComplete once every read schema has a plan
	uint32											PlansGeneration = 0;
};

} // namespace Ness::UE
