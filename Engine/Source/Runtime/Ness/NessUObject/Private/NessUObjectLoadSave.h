// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Array.h"
#include "NessBind.h"
#include "NessBuild.h"
#include "NessLoad.h"
#include "NessLoadMember.h"
#include "NessRead.h"
#include "NessSave.h"
#include "NessUObjectPacketInternal.h"
#include "NessUObjectRuntime.h"
#include "StructUtils/PropertyBag.h"

class FArchive;
class FLinkerSave;
class FPackageOffsetTable;
class UClass;
class UStruct;
struct FOverriddenPropertySet;

namespace UE::Ness
{

class FSensitiveName;
class FUObjectPacket;
class FWriter;

////////////////////////////////////////////////////////////////////////////////
inline consteval uint32 MakeMagic(const char (&Value)[4])
{
	return uint32(Value[0]) | (Value[1] << 8) | (Value[2] << 16);
}

struct FMagics
{
	enum { MagicSize = 3 };

	// Section magics.
	static constexpr uint32 Names		= MakeMagic("nam"); // Stable names
	static constexpr uint32 Schemas		= MakeMagic("sch"); // Schemas
	static constexpr uint32 Values		= MakeMagic("obj"); // Objects
	static constexpr uint32 ObjectMap	= MakeMagic("map"); // Object map
	static constexpr uint32 Defaults	= MakeMagic("def"); // Default instances
	static constexpr uint32 PropBags	= MakeMagic("bag"); // Property bags
	enum { MagicNum = 6 };

	// Mechanical magics.
	static constexpr uint32 SliceMarker	= MakeMagic("mrk"); // Per-object slice marker
	static constexpr uint32 End			= MakeMagic("end"); // Packet terminal
	static constexpr uint32 Footer		= MakeMagic("nss"); // ToC footer magic

	FMagics() = delete;
};



////////////////////////////////////////////////////////////////////////////////
// What the save decided the load should do with an export
enum class EObjectState : uint8
{
	NoData,			// nothing saved, the legacy stream carries the whole export
	Properties,		// the export's property block
	FullObject,		// the whole object, loaded through the object override (meta types for now)
	Incomplete,		// saved, but not loadable (not used yet)
};


////////////////////////////////////////////////////////////////////////////////
FUObjectPacket	CreateUObjectPacket(const FLinkerSave& LinkerSave);
void			WriteUObjectPacket(FArchive&, const FUObjectPacket&);
void			WriteUObjectPacket(FLinkerSave&, const FUObjectPacket&);
int64			FindUObjectPacket(const FLinkerLoad&);
FUObjectPacket	ReadUObjectPacket(const FLinkerSave&);
FUObjectPacket	ReadUObjectPacket(FArchive&, const FPackageOffsetTable* =nullptr);
FUObjectPacket	ReadUObjectPacket(FLinkerLoad&, int64 Pos=-1);





////////////////////////////////////////////////////////////////////////////////
// Owns the serialized packet bytes and knows their section layout. Callers ask for a specific
// section (GetSchemas/GetValueStream/...); each accessor returns a fresh reader/view that is
// valid for as long as this packet is alive.
class FUObjectPacket
{
public:
	using FBufferType = TArray64<uint8>;

					FUObjectPacket() = default;
					FUObjectPacket(FBufferType&& Rhs);
					FUObjectPacket(FUObjectPacket&& Rhs) = default;
	FUObjectPacket& operator = (FUObjectPacket&& Rhs) = default;
	bool			IsValid() const			{ return !Data.IsEmpty(); }
	int64			GetSize() const			{ return IsValid() ? Data.Num() : -1ll; }
	operator		FBufferType& ()			{ return Data; }
	operator		FMemoryView () const	{ return FMemoryView(Data); }

	// Section accessors. Each returns a reader/view into the owned buffer positioned at that section.
	FMemoryView		GetSchemas() const;
	FMemoryView		GetNameStream() const;
	FMemoryView		GetValueStream() const;
	FMemoryView		GetObjectMapStream() const;
	FMemoryView		GetDefaultInstanceStream() const;
	FMemoryView		GetPropertyBagStream() const;

private:
					FUObjectPacket(const FUObjectPacket&) = delete;
					FUObjectPacket& operator = (const FUObjectPacket&) = delete;

	FBufferType			Data;
	FUObjectPacketToc	Toc;
};



////////////////////////////////////////////////////////////////////////////////
struct FInstancedStructTypeHandleBinding : ICustomBinding
{
	FMemberId				ExportMember;
	FMemberId				IndexMember;
	bool					bBound = false;
	FCustomBindings&		Customs;
	TArray<const UPropertyBag*>	PropertyBags;

	FInstancedStructTypeHandleBinding(FCustomBindings& InCustoms);
	~FInstancedStructTypeHandleBinding();

	void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline, const FSaveContext& Ctx) override;
	void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod) const override;
	bool DiffCustom(const void* A, const void* B, const FBindContext&) const override;
};


////////////////////////////////////////////////////////////////////////////////
class FBatchSaver
{
public:
	~FBatchSaver();
	FBatchSaver(FCustomBindings& Customs, int32 NumReserve);
	void Save(FBindId Id, const UObject* Object, const UObject* Arch, EObjectState State);
	void SaveStructMeta(FBindId Id, const UStruct* Struct);
	void SaveEnumMeta(FBindId Id, const UEnum* Enum);
	void SaveObjectWithOverrides(FBindId Id, const UObject* Object, const FOverriddenPropertySet& Overriddes, const UObject* Arch);
	void Skip(FBindId Id, const UObject* Object);
	void SavePropertyBags();
	TArray64<uint8>	Write(TArray<FStructId>* OutRuntimeIds = nullptr) const;

private:
	struct FSavedObject;
	struct FSavedDefault;

	FBuiltStruct* SaveImpl(FBindId Id, const UClass* Class, const UObject* Object, const UClass* ArchClass, const UObject* Arch);
	void AddObject(uint32 Index, EObjectState State);
	void WriteStableNames(TArray64<uint8>& Out, TConstArrayView<FNameId> UsedNames) const;
	TArray64<uint8> Write(const FWriter&, bool bWithNames) const;
	void Write(const FWriter&, bool bWithNames, FUObjectPacketBuilder& Builder) const;

	FInstancedStructTypeHandleBinding			InstancedStructTypeHandleBinding;
	TArray<FSavedObject>						SavedObjects;
	TArray<uint32>								ObjectMap;
	TArray<EObjectState>						ObjectState;
	TArray<FSavedDefault>						SavedDefaults;
	TArray<FSavedObject>						SavedPropertyBags;
	mutable FScratchAllocator					Scratch;
	FSaveContext								FlatCtx;
	FSaveContext								DeltaCtx;
};



// Reads a StableNames name section from the reader and returns the
// interned names.
TArray<FSensitiveName> ReadStableNames(FByteReader& It);


////////////////////////////////////////////////////////////////////////////////
// This object represents a FUObjectPacket decoded against the running process: the saved names are
// interned and the saved (StableNames) schemas are validated, translated and mounted.
class FUObjectBatch
{
public:
	// Borrows Packet only during construction (to read names/schemas); retains no view into the packet
	// buffer afterwards.
	FUObjectBatch(const FUObjectPacket& Packet, TPair<FSensitiveName, FSensitiveName> RemapNames);
	FUObjectBatch(FUObjectBatch&& Other);
	~FUObjectBatch();

	const FSchemaBatch& GetTranslatedSchemas() const { return *TranslatedSchemas; }
	TConstArrayView<FStructId> GetLoadStructIds() const { return LoadStructIds; }
	FSchemaBatchId GetMountedBatch() const { return MountedBatch; }

private:
	friend class FBatchLoader;

	FUObjectBatch(const FUObjectBatch&) = delete;
	FUObjectBatch& operator = (const FUObjectBatch&) = delete;
	FUObjectBatch& operator = (FUObjectBatch&&) = delete;

	TArray<FSensitiveName>		Names;
	const FSchemaBatch*			TranslatedSchemas = nullptr;
	FSchemaBatchId				MountedBatch;
	TArray<FStructId>			LoadStructIds;
};


bool MatchBatchSchemas(const FSchemaBatch& TranslatedSchemas, TConstArrayView<FStructId> LoadStructIds, const FCustomBindings& Customs);

////////////////////////////////////////////////////////////////////////////////
class FBatchLoader
{
public:
	static inline int32 NumMetaBound = 0;
	static inline int32 NumLoaded = 0;
	static inline int32 NumSkipped = 0;
	static inline int32 NumPropertyBags = 0;
	static inline int32 NumPlansUpdated = 0;

	// Packet must outlive this loader: the decoded Objects/DefaultInstanceViews are byte views into it.
	FBatchLoader(FCustomBindings& InCustoms, FUObjectBatch&& InBatch, const FUObjectPacket& Packet);
	~FBatchLoader();
	EObjectState GetObjectState(int32 ObjectIndex) const { return ObjectState[ObjectIndex]; }
	void LoadObject(UObject* Dst, int32 ObjectIndex);
	void LoadProperties(UObject* Dst, int32 ObjectIndex);
	void MarkSkipped(int32 ObjectIndex);

private:
	using FMetaIndicesArray = TArray<int32, TInlineAllocator<16>>;
	void IdentifyMetaTypes(FMetaIndicesArray& OutEnumIndices, FMetaIndicesArray& OutStructIndices);
	void BindMetaTypes(TConstArrayView<int32> EnumIndices, TConstArrayView<int32> StructIndices);
	void LoadAndBindPropertyBags(FByteReader& It);
	void LoadMetaEnum(UEnum* Enum, int32 ObjectIndex);
	void LoadMetaStruct(UStruct* Struct, int32 ObjectIndex);
	void LoadObject(UObject* Dst, FStructView StructView);
	void LoadDefaultInstance(UStruct* Struct, int32 ObjectIndex);
	void RestoreObjectOverrides(UObject* Object, int32 ObjectIndex, FOverriddenPropertySet& Overrides);
	FStructView GetStructView(int32 ObjectIndex) const;
	const FStructView* GetDefaultInstanceView(int32 ObjectIndex) const;

	const FUObjectBatch								Batch;
	FInstancedStructTypeHandleBinding				InstancedStructTypeHandleBinding;
	const FCustomBindings&							Customs;
	TArray<FStructView>								Objects;
	TConstArrayView<uint32>							ObjectMap;
	TConstArrayView<EObjectState>					ObjectState;
	TMap<int32, FStructView>						DefaultInstanceViews;
	FLoadBatchPtr									Plans;
};

} // namespace UE::Ness
