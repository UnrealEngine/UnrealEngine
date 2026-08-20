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
FUObjectPacket	CreateUObjectPacket(const FLinkerSave& LinkerSave);
void			WriteUObjectPacket(FArchive&, const FUObjectPacket&);
void			WriteUObjectPacket(FLinkerSave&, const FUObjectPacket&);
int64			FindUObjectPacket(const FLinkerLoad&);
FUObjectPacket	ReadUObjectPacket(const FLinkerSave&);
FUObjectPacket	ReadUObjectPacket(FArchive&, const FPackageOffsetTable* =nullptr);
FUObjectPacket	ReadUObjectPacket(FLinkerLoad&, int64 Pos=-1);



////////////////////////////////////////////////////////////////////////////////
// Records the byte offset of each section of a serialized packet blob. Stores only the offsets - not the
// blob - so callers pass the blob bounds (Begin/End) to the accessors. Lets the section layout be parsed
// once and reused (e.g. by FUObjectPacket) without copying or owning the bytes.
class FUObjectPacketToc
	: public FUObjectPacketTocBase
{
public:
	// Sections of the packet, in serialized order (see Magics). Magics[3] is a per-object slice marker
	// rather than a section boundary, so there are fewer sections than magics.
	enum class ESection : uint8 { Names, Schemas, Objects, ObjectMap, DefaultInstances, PropertyBags, Count };
	static_assert((int32)ESection::Count == FMagics::MagicNum, "Update ESection when the packet section layout changes");

	// Parses the blob once to record each section's offset. Idempotent.
	// Note: InMemoryNames packets have no names section.
	void			Read(FMemoryView Data, ESchemaFormat Format);

	// Section accessors. Begin/End bound the same blob that was passed to Read (the caller owns it).
	// @pre Read has to be called before any of these accessors.
	FMemoryView		GetSchemas(const uint8* Begin) const;
	FByteReader		GetNameStream(const uint8* Begin, const uint8* End) const;
	FByteReader		GetValueStream(const uint8* Begin, const uint8* End) const;
	FByteReader		GetObjectMapStream(const uint8* Begin, const uint8* End) const;
	FByteReader		GetDefaultInstanceStream(const uint8* Begin, const uint8* End) const;
	FByteReader		GetPropertyBagStream(const uint8* Begin, const uint8* End) const;

	bool			HasNames() const { return SectionOffsets[(int32)ESection::Names] != UnreadOffset; }

private:
	// Offset 0 can never be a real section offset (any leading magic occupies bytes 0..3), so it
	// doubles as "not recorded": Schemas marks whether the TOC was read at all, and a zero Names offset
	// marks an absent names section (InMemoryNames packets have none - see GetNameStream).
	static constexpr uint32 UnreadOffset = 0;

	bool		 IsRead() const { return SectionOffsets[(int32)ESection::Schemas] != UnreadOffset; }

	FByteReader	 ReadSection(ESection Section, const uint8* Begin, const uint8* End) const
				 { check(IsRead()); return FByteReader(Begin + SectionOffsets[(int32)Section], End); }

	uint32		SectionOffsets[(int32)ESection::Count] = {};
};



////////////////////////////////////////////////////////////////////////////////
// Owns the serialized packet bytes and knows their section layout. Callers ask for a specific
// section (GetSchemas/GetValueStream/...); each accessor returns a fresh reader/view that is
// valid for as long as this packet is alive. The section table-of-contents must be parsed
// (ReadSectionToc) before any accessor is used.
class FUObjectPacket
{
public:
	using FBufferType = TArray64<uint8>;

					FUObjectPacket() = default;
					FUObjectPacket(FBufferType&& Rhs) : Data(MoveTemp(Rhs)) {}
					FUObjectPacket(FUObjectPacket&& Rhs) = default;
	FUObjectPacket& operator = (FUObjectPacket&& Rhs) = default;
	bool			IsValid() const			{ return !Data.IsEmpty(); }
	operator		FBufferType& ()			{ return Data; }
	operator		FMemoryView () const	{ return FMemoryView(Data); }

	// Walks the blob once to record each section's offset. Idempotent. Call before using any accessor.
	// Note that UObjectPackets can only have stable names.
	void			ReadSectionToc()				{ Toc.Read(FMemoryView(Data), ESchemaFormat::StableNames); }

	// Section accessors. Each returns a reader/view into the owned buffer positioned at that section.
	// @pre ReadSectionToc has to be called before any of these accessors.
	FMemoryView		GetSchemas() const				{ return Toc.GetSchemas(DataBegin()); }
	FByteReader		GetNameStream() const			{ return Toc.GetNameStream(DataBegin(), DataEnd()); }
	FByteReader		GetValueStream() const			{ return Toc.GetValueStream(DataBegin(), DataEnd()); }
	FByteReader		GetObjectMapStream() const		{ return Toc.GetObjectMapStream(DataBegin(), DataEnd()); }
	FByteReader		GetDefaultInstanceStream() const	{ return Toc.GetDefaultInstanceStream(DataBegin(), DataEnd()); }
	FByteReader		GetPropertyBagStream() const		{ return Toc.GetPropertyBagStream(DataBegin(), DataEnd()); }

private:
					FUObjectPacket(const FUObjectPacket&) = delete;
					FUObjectPacket& operator = (const FUObjectPacket&) = delete;

	const uint8*	DataBegin() const				{ return Data.GetData(); }
	const uint8*	DataEnd() const					{ return Data.GetData() + Data.Num(); }

	FBufferType			Data;
	// Table Of Contents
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
	void Save(FBindId Id, const UObject* Object, const UObject* Arch);
	void SaveStructMeta(FBindId Id, const UStruct* Struct);
	void SaveEnumMeta(FBindId Id, const UEnum* Enum);
	void SaveObjectWithOverrides(FBindId Id, const UObject* Object, const FOverriddenPropertySet& Overriddes, const UObject* Arch);
	void Skip(FBindId Id, const UObject* Object);
	void SavePropertyBags();
	TArray64<uint8>	Write(TArray<FStructId>* OutRuntimeIds = nullptr) const;

private:
	struct FSavedObject;
	struct FSavedDefault;

	FBuiltStruct* SaveImpl(FBindId Id, const UStruct* Class, const UObject* Object, const UStruct* ArchClass, const UObject* Arch);
	void WriteStableNames(TArray64<uint8>& Out, TConstArrayView<FNameId> UsedNames) const;
	TArray64<uint8> Write(const FWriter&, bool bWithNames) const;
	void Write(const FWriter&, bool bWithNames, FUObjectPacketBuilder& Builder) const;

	FInstancedStructTypeHandleBinding			InstancedStructTypeHandleBinding;
	TArray<FSavedObject>						SavedObjects;
	TArray<uint32>								ObjectMap;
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
	[[nodiscard]] bool Load(UObject* Dst, int32 ObjectIndex);

private:
	using FMetaIndicesArray = TArray<int32, TInlineAllocator<16>>;
	void IdentifyMetaTypes(FMetaIndicesArray& OutEnumIndices, FMetaIndicesArray& OutStructIndices);
	void BindMetaTypes(TConstArrayView<int32> EnumIndices, TConstArrayView<int32> StructIndices);
	void LoadAndBindPropertyBags(FByteReader& It);
	void LoadObject(UObject* Dst, int32 ObjectIndex);
	void LoadEnumMeta(UEnum* Enum, int32 ObjectIndex);
	void LoadStructMeta(UStruct* Struct, int32 ObjectIndex);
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
	TMap<int32, FStructView>						DefaultInstanceViews;
	FLoadBatchPtr									Plans;
};

} // namespace UE::Ness
