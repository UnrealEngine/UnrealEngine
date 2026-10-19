// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBind.h"
#include "NessBuild.h"
#include "NessLoad.h"
#include "NessRead.h"
#include "NessSave.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Misc/EnumClassFlags.h"

class FArchive;
class FLinkerLoad;
class FLinkerSave;
class FPackageOffsetTable;
class UClass;
class UPropertyBag;
class UStruct;
struct FOverriddenPropertySet;

namespace UE::Ness
{

class FSensitiveName;
struct FUnsupportedStructIds;
class FUObjectPacket;
class FUObjectPacketBuilder;
struct FUObjectPacketReport;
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
// What the save decided the load should do with an export, a payload kind and optionally the Incomplete flag
enum class EObjectPayloadType : uint8
{
	None		= 0,		// nothing saved, the legacy stream carries the whole export
	Properties	= 1 << 0,	// the export's property block
	Full		= 1 << 1,	// the whole object, loaded through the object override (meta types for now)
	Incomplete	= 1 << 7,	// flag, unused for now
};
ENUM_CLASS_FLAGS(EObjectPayloadType);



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
// Finds the unsupported structs each struct transitively reaches through its static declaration members, caching each queried struct
class FUnsupportedStructCache
{
public:
	FUnsupportedStructCache(const FUnsupportedStructIds& InUnsupportedStructs, const FCustomBindings& InCustoms, const FSchemaBindings& InSchemas)
	: UnsupportedStructs(InUnsupportedStructs), Customs(InCustoms), Schemas(InSchemas)
	{}

	bool							IsUnsupported(FBindId Id)	{ return !GetUnsupportedStructs(Id).IsEmpty(); }
	const TSet<FBindId>&			GetUnsupportedStructs(FBindId Id);

private:
	void							Collect(FBindId Id, TSet<FBindId>& Out, TSet<FBindId>& Visited);

	const FUnsupportedStructIds&	UnsupportedStructs;
	const FCustomBindings&			Customs;
	const FSchemaBindings&			Schemas;
	TMap<FBindId, TSet<FBindId>>	Unsupported;
};


////////////////////////////////////////////////////////////////////////////////
class FBatchSaver
{
public:
	~FBatchSaver();
	FBatchSaver(FCustomBindings& Customs, int32 NumReserve);
	void Save(FBindId Id, const UObject* Object, const UObject* Arch, EObjectPayloadType PayloadType);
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
	void AddObject(uint32 Index, EObjectPayloadType PayloadType);
	void WriteStableNames(TArray64<uint8>& Out, TConstArrayView<FNameId> UsedNames) const;
	TArray64<uint8> Write(const FWriter&, bool bWithNames) const;
	void Write(const FWriter&, bool bWithNames, FUObjectPacketBuilder& Builder) const;

	FInstancedStructTypeHandleBinding			InstancedStructTypeHandleBinding;
	TArray<FSavedObject>						SavedObjects;
	TArray<uint32>								ObjectMap;
	TArray<EObjectPayloadType>					ObjectPayloadTypes;
	TArray<FSavedDefault>						SavedDefaults;
	TArray<FSavedObject>						SavedPropertyBags;
	mutable FScratchAllocator					Scratch;
	FSaveContext								FlatCtx;
	FSaveContext								DeltaCtx;
};

////////////////////////////////////////////////////////////////////////////////
FUObjectPacket SaveUObjectPacket(const FLinkerSave& LinkerSave, FUObjectPacketReport* OutReport = nullptr);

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
	friend class FLinkerBatchLoader;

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
class FLinkerBatchLoader
{
public:
	// Packet must outlive this loader: the decoded Objects/DefaultInstanceViews are byte views into it.
	FLinkerBatchLoader(FCustomBindings& InCustoms, FUObjectBatch&& InBatch, const FUObjectPacket& Packet);
	~FLinkerBatchLoader();
	EObjectPayloadType GetObjectPayloadType(int32 ObjectIndex) const { return ObjectPayloadTypes[ObjectIndex]; }
	void LoadObject(UObject* Dst, int32 ObjectIndex);
	void LoadProperties(UObject* Dst, int32 ObjectIndex);
	void MarkSkipped(int32 ObjectIndex);

private:
	using FMetaSchemasArray = TArray<FStructSchemaId, TInlineAllocator<16>>;
	void IdentifyMetaTypes(FMetaSchemasArray& OutEnumSchemas, FMetaSchemasArray& OutStructSchemas, FMetaSchemasArray& OutPropertySchemas);
	void CacheParametricPropertySchemas(TConstArrayView<FStructSchemaId> PropertySchemas);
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
	TConstArrayView<EObjectPayloadType>				ObjectPayloadTypes;
	TMap<int32, FStructView>						DefaultInstanceViews;
	FLoadBatchPtr									Plans;
};

} // namespace UE::Ness
