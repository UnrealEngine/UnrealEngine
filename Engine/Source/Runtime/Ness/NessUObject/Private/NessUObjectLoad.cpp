// Copyright Epic Games, Inc. All Rights Reserved.

#include "Logging/StructuredLog.h"
#include "Memory/MemoryView.h"
#include "NessBind.h"
#include "NessUObjectMetaBindingsInternal.h"
#include "NessMount.h"
#include "NessRestoreOverridableInternal.h"
#include "NessRoundtripTest.h"
#include "NessUeCoreBindings.h"
#include "NessUObjectBindingsInternal.h"
#include "NessUObjectHooks.h"
#include "NessUObjectLoadSave.h"
#include "NessUObjectRuntime.h"
#include "NessUpgrade.h"
#include "NessVisitSchema.h"
#include "Serialization/MemoryReader.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/TupleFwd.h"
#include "UObject/LinkerLoad.h"
#include "UObject/NameBatchSerialization.h"
#include "UObject/OverridableManager.h"
#include "UObject/UObjectThreadContext.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////
template<typename T>
static TConstArrayView<T> GrabNumAndArray(/* in-out */ FByteReader& It)
{
	uint32 Num = It.Grab<uint32>();
	return MakeArrayView(reinterpret_cast<const T*>(It.GrabBytes(Num * sizeof(T))), Num);
}

static bool IsMetaType(FBindId MetaBase, FStructSchemaHandle SchemaHandle, TConstArrayView<FStructId> LoadStructIds, /* in-out */ TMap<FBindId, bool>& IsMetaCache)
{
	check(LoadStructIds.IsValidIndex(SchemaHandle.Id.Idx));
	const FBindId BindId(LoadStructIds[SchemaHandle.Id.Idx]);
	if (bool* bCachedIsMeta = IsMetaCache.Find(BindId))
	{
		return *bCachedIsMeta;
	}

	if (BindId == MetaBase)
	{
		return IsMetaCache.Emplace(BindId, true);
	}

	const FOptionalStructSchemaHandle OptionalSuper = FSchemaVisitor(SchemaHandle).GetDeclSuper();
	if (!OptionalSuper)
	{
		return IsMetaCache.Emplace(BindId, false);
	}

	const FStructSchemaId SuperSchemaId = OptionalSuper.Id.Get();
	check(LoadStructIds.IsValidIndex(SuperSchemaId.Idx));
	const bool bIsMeta = IsMetaType(MetaBase, { SuperSchemaId, SchemaHandle.Batch }, LoadStructIds, IsMetaCache);
	return IsMetaCache.Emplace(BindId, bIsMeta);
}

void FInstancedStructTypeHandleBinding::LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod) const
{
	const UScriptStruct*& DstStruct = *static_cast<const UScriptStruct**>(Dst);
	DstStruct = nullptr;

	FMemberLoader It(Src);
	if (!It.HasMore())
	{
		return;
	}

	if (It.PeekName() == IndexMember)
	{
		const int32 Index = It.GrabLeaf().AsS32();
		if (PropertyBags.IsValidIndex(Index))
		{
			DstStruct = PropertyBags[Index];
		}
		else
		{
			UE_LOGFMT(LogNessUObject, Warning, "PropertyBag index {Index} out of range ({Num}).", Index, PropertyBags.Num());
		}
	}
	else
	{
		TObjectPtr<UObject> Export;
		LoadStruct(&Export, It.GrabStruct());
		DstStruct = Cast<UScriptStruct>(Export);
	}
}

void FUObjectPacketToc::Read(FMemoryView Data, ESchemaFormat Format)
{
	if (IsRead())
	{
		return;
	}

	const uint8* Base = static_cast<const uint8*>(Data.GetData());
	FByteReader It{ Data };
	auto RecordOffset = [&](ESection Section) { SectionOffsets[(int32)Section] = static_cast<uint32>(It.Peek() - Base); };

	// Header + stable names. InMemoryNames packets have no names section, so leave its offset at
	// UnreadOffset (0) to mark it absent - GetNameStream checks this.
	verify(It.Grab<uint32>() == Magics[0]);
	if (Format == ESchemaFormat::StableNames)
	{
		RecordOffset(ESection::Names);
		(void)GrabNumAndArray<uint8>(It);	// name batch
		(void)GrabNumAndArray<int32>(It);	// name numbers
	}

	// Schemas
	verify(It.Grab<uint32>() == Magics[1]);
	It.SkipAlignmentPadding<uint32>();
	const uint32 SchemasSize = It.Grab<uint32>();
	RecordOffset(ESection::Schemas);
	(void)It.GrabSlice(SchemasSize);

	// Objects
	verify(It.Grab<uint32>() == Magics[2]);
	RecordOffset(ESection::Objects);
	while (uint64 NumBytes = It.GrabVarIntU())
	{
		(void)It.GrabSlice(NumBytes);
	}

	// Object map
	verify(It.Grab<uint32>() == Magics[4]);
	RecordOffset(ESection::ObjectMap);
	(void)GrabNumAndArray<uint32>(It);

	// Default instances
	verify(It.Grab<uint32>() == Magics[5]);
	RecordOffset(ESection::DefaultInstances);
	while (uint64 NumBytes = It.GrabVarIntU())
	{
		(void)It.GrabSlice(NumBytes);
	}

	// Property bags
	verify(It.Grab<uint32>() == Magics[6]);
	RecordOffset(ESection::PropertyBags);
}

FMemoryView FUObjectPacketToc::GetSchemas(const uint8* Begin) const
{
	check(IsRead());
	const uint32 SchemasBegin = SectionOffsets[(int32)ESection::Schemas];
	// The objects offset points past Magics[2]; the schemas content ends where that magic begins.
	const uint32 SchemasEnd = SectionOffsets[(int32)ESection::Objects] - sizeof(Magics[0]);
	return FMemoryView(Begin + SchemasBegin, SchemasEnd - SchemasBegin);
}

FByteReader FUObjectPacketToc::GetNameStream(const uint8* Begin, const uint8* End) const
{
	check(IsRead());
	checkf(SectionOffsets[(int32)ESection::Names] != UnreadOffset, TEXT("Packet has no names section (InMemoryNames format)"));
	return ReadSection(ESection::Names, Begin, End);
}

FByteReader FUObjectPacketToc::GetValueStream(const uint8* Begin, const uint8* End) const
{
	return ReadSection(ESection::Objects, Begin, End);
}

FByteReader FUObjectPacketToc::GetObjectMapStream(const uint8* Begin, const uint8* End) const
{
	return ReadSection(ESection::ObjectMap, Begin, End);
}

FByteReader FUObjectPacketToc::GetDefaultInstanceStream(const uint8* Begin, const uint8* End) const
{
	return ReadSection(ESection::DefaultInstances, Begin, End);
}

FByteReader FUObjectPacketToc::GetPropertyBagStream(const uint8* Begin, const uint8* End) const
{
	return ReadSection(ESection::PropertyBags, Begin, End);
}

FUObjectBatch::FUObjectBatch(const FUObjectPacket& Packet, TPair<FSensitiveName, FSensitiveName> RemapNames)
{
	// Intern saved names
	{
		FByteReader It = Packet.GetNameStream();
		Names = ReadStableNames(It);
	}

	// Remap original/saved names to load/instance runtime names,
	// for now if the package name of the batch itself has been saved (e.g. for a blueprint class scope name),
	// then replace it with its load/instance package name
	if (RemapNames.Key != RemapNames.Value)
	{
		if (FSensitiveName* Name = Algo::Find(Names, FSensitiveName(RemapNames.Key)))
		{
			*Name = FSensitiveName(RemapNames.Value);
		}
	}

	// Validate, translate and mount the saved schemas
	const FSchemaBatch* SavedSchemas = ValidateSchemas(Packet.GetSchemas());
	FIdTranslator RuntimeIds(GUE.Names, MakeConstArrayView(Names), *SavedSchemas);
	TranslatedSchemas = CreateTranslatedSchemas(*SavedSchemas, RuntimeIds.Translation);
	MountedBatch = MountReadSchemas(TranslatedSchemas);
	LoadStructIds = RuntimeIds.Translation.GetStructIds(NumStructSchemas(MountedBatch));
}

FUObjectBatch::FUObjectBatch(FUObjectBatch&& Other)
: Names(MoveTemp(Other.Names))
, TranslatedSchemas(Other.TranslatedSchemas)
, MountedBatch(Other.MountedBatch)
, LoadStructIds(MoveTemp(Other.LoadStructIds))
{
	// Take ownership of the mount/translated schemas so the moved-from batch doesn't release them
	Other.TranslatedSchemas = nullptr;
}

FUObjectBatch::~FUObjectBatch()
{
	if (TranslatedSchemas)
	{
		UnmountReadSchemas(MountedBatch);
		DestroyTranslatedSchemas(TranslatedSchemas);
	}
}

TArray<FSensitiveName> ReadStableNames(FByteReader& It)
{
	TConstArrayView64<uint8> NameBatch = GrabNumAndArray<uint8>(It);
	TConstArrayView<int32> NameNumbers = GrabNumAndArray<int32>(It);
	FMemoryReaderView Ar(MakeArrayView64(NameBatch.GetData(), NameBatch.Num()));
	TArray<FDisplayNameEntryId> NameEntries = LoadNameBatch(Ar);
	check(NameEntries.Num() == NameNumbers.Num());

	TArray<FSensitiveName> Names;
	Names.Reserve(NameEntries.Num());
	for (int32 Idx = 0, Num = NameEntries.Num(); Idx < Num; ++Idx)
	{
		Names.Emplace(NameEntries[Idx].ToName(static_cast<uint32>(NameNumbers[Idx])));
	}
	return Names;
}

bool MatchBatchSchemas(const FSchemaBatch& TranslatedSchemas, TConstArrayView<FStructId> LoadStructIds, const FCustomBindings& Customs)
{
	// Index the translated types to runtime ids so custom types (e.g. SoftObjectPtr) resolve.
	TArray<FInnerId> RuntimeIds = IndexAllRuntimeIds(TranslatedSchemas, GUE.Names);
	Upgrade::FBatchUpgrader Upgrader(TranslatedSchemas, RuntimeIds, GUE.Names);
	FBindDeclarations Declarations(GUE.Enums, Customs, GUE.Schemas);

	const uint32 NumStructs = static_cast<uint32>(LoadStructIds.Num());
	const uint32 NumSchemas = static_cast<uint32>(RuntimeIds.Num());
	TBitArray<> ExclusionFilter(false, NumSchemas);

	const FStructId LoweredBases[] = { GUE.Structs.ScriptInterface, GUE.Structs.MulticastDelegate };

	for (uint32 Idx = 0; Idx < NumStructs; ++Idx)
	{
		const FType Type = GUE.Names.Resolve(LoadStructIds[Idx]);

		// Exclude asset-defined types rooted in a content mount (e.g. /Game, /Engine content, plugin mounts)
		// rather than a C++ module (/Script/...). Those types are bound lazily when their defining asset loads,
		// so they may have no runtime declaration at match time. IsTypeNative also treats a parametric type as
		// non-native if any of its parameters is asset-defined.
		if (!IsTypeNative(Type))
		{
			ExclusionFilter[Idx] = true;
			continue;
		}

		// Parametric struct types (e.g. TPair<K,V> map/set elements) are structurally derived from their type
		// parameters and are synthesized on demand, so nested instantiations have no runtime declaration at
		// match time. IsTypeNative above only rejects instantiations with an asset-defined parameter, so
		// fully-native ones (e.g. TPair<int32,float>) still reach here and must be excluded explicitly.
		if (Type.Name.IsParametric())
		{
			ExclusionFilter[Idx] = true;
			continue;
		}

		// Lowered custom bindings (ScriptInterface, MulticastDelegate) persist under a shared, non-parametric
		// base id that nothing registers a declaration for - the loader resolves each member from its own
		// lowered bind id instead. So the base has no runtime declaration at match time, and the parametric-
		// name check above misses it (the persisted name is the base, not the instantiation).
		bool bIsLoweredBase = false;
		for (FStructId Base : LoweredBases)
		{
			if (LoadStructIds[Idx] == Base)
			{
				bIsLoweredBase = true;
				break;
			}
		}
		if (bIsLoweredBase)
		{
			ExclusionFilter[Idx] = true;
			continue;
		}
	}

	// Enum schemas, follow the struct schemas.
	for (uint32 Idx = NumStructs; Idx < NumSchemas; ++Idx)
	{
		const FType Type = GUE.Names.Resolve(RuntimeIds[Idx].AsEnum());

		// Data defined enums (e.g. UserDefinedEnum) may have no runtime declaration at match time.
		if (!IsTypeNative(Type))
		{
			ExclusionFilter[Idx] = true;
		}
	}

	return Upgrader.MatchSchemas(Declarations, ExclusionFilter);
}

FBatchLoader::FBatchLoader(FCustomBindings& InCustoms, FUObjectBatch&& InBatch, const FUObjectPacket& Packet)
: Batch(MoveTemp(InBatch))
, InstancedStructTypeHandleBinding(InCustoms)
, Customs(InCustoms)
{
	// Read objects
	{
		FByteReader It = Packet.GetValueStream();
		while (uint64 NumBytes = It.GrabVarIntU())
		{
			FByteReader ObjIt(It.GrabSlice(NumBytes));
			verify(ObjIt.Grab<uint32>() == Magics[3]);
			const FStructSchemaId Id = { ObjIt.Grab<uint32>() };
			Objects.Add({ { Id, Batch.MountedBatch }, ObjIt});
		}
	}

	// Read object map
	{
		FByteReader It = Packet.GetObjectMapStream();
		ObjectMap = GrabNumAndArray<uint32>(It);
	}
	check(ObjectMap.Num() >= Objects.Num());
	check(!Objects.IsEmpty());

	// Read default instances, keyed by object index
	{
		FByteReader It = Packet.GetDefaultInstanceStream();
		while (uint64 NumBytes = It.GrabVarIntU())
		{
			FByteReader InstanceIt(It.GrabSlice(NumBytes));
			const int32 ObjectIndex = IntCastChecked<int32>(InstanceIt.Grab<uint32>());
			const FStructSchemaId DefaultInstanceId = { InstanceIt.Grab<uint32>() };
			DefaultInstanceViews.Add(ObjectIndex, { { DefaultInstanceId, Batch.MountedBatch }, InstanceIt });
		}
	}

	FMetaIndicesArray EnumIndices;
	FMetaIndicesArray StructIndices;
	IdentifyMetaTypes(EnumIndices, StructIndices);
	BindMetaTypes(EnumIndices, StructIndices);

	// Create load plans
	Plans = CreateLoadPlans(Batch.MountedBatch, Customs, GUE.Schemas, Batch.LoadStructIds, ESchemaFormat::StableNames);

	// Load and bind property bags before any export is loaded
	{
		FByteReader It = Packet.GetPropertyBagStream();
		LoadAndBindPropertyBags(It);
	}
}

FBatchLoader::~FBatchLoader()
{
	Plans.Reset();
}

void FBatchLoader::IdentifyMetaTypes(FMetaIndicesArray& OutEnumIndices, FMetaIndicesArray& OutStructIndices)
{
	TSet<FStructSchemaId> VisitedSchemas;
	TMap<FBindId, bool> IsStructMetaCache;
	TMap<FBindId, bool> IsEnumMetaCache;
	for (int32 ObjectIndex = 0, NumObjects = Objects.Num(); ObjectIndex < NumObjects; ++ObjectIndex)
	{
		const FStructView& StructView = Objects[ObjectIndex];

		if (VisitedSchemas.Contains(StructView.Schema.Id))
		{
			continue;
		}
		VisitedSchemas.Add(StructView.Schema.Id);

		if (IsMetaType(GUE.Structs.Struct, StructView.Schema, Batch.LoadStructIds, IsStructMetaCache))
		{
			OutStructIndices.Add(ObjectIndex);
		}
		else if (IsMetaType(GUE.Structs.Enum, StructView.Schema, Batch.LoadStructIds, IsEnumMetaCache))
		{
			OutEnumIndices.Add(ObjectIndex);
		}
	}
}

void FBatchLoader::BindMetaTypes(TConstArrayView<int32> EnumIndices, TConstArrayView<int32> StructIndices)
{
	for (int32 ObjectIndex : EnumIndices)
	{
		const FStructView& StructView = Objects[ObjectIndex];
		const FBindId BindId(Batch.LoadStructIds[StructView.Schema.Id.Idx]);
		BindEnumMeta(BindId, StructView.Schema, Batch.LoadStructIds);
		++NumMetaBound;
	}

	for (int32 ObjectIndex : StructIndices)
	{
		const FStructView& StructView = Objects[ObjectIndex];
		const FBindId BindId(Batch.LoadStructIds[StructView.Schema.Id.Idx]);
		BindStructMeta(BindId, StructView.Schema, Batch.LoadStructIds);
		++NumMetaBound;
	}
}

void FBatchLoader::LoadAndBindPropertyBags(FByteReader& It)
{
	TArray<const UPropertyBag*> LoadedPropertyBags;
	bool bBoundAny = false;
	while (uint64 NumBytes = It.GrabVarIntU())
	{
		FByteReader PropertyBagIt(It.GrabSlice(NumBytes));
		const FStructSchemaId Id = { PropertyBagIt.Grab<uint32>() };
		check(FBindId(Batch.LoadStructIds[Id.Idx]) == GUE.Structs.PropertyBagMeta);

		FPropertyBagMeta Meta;
		LoadStruct(&Meta, PropertyBagIt, Id, *Plans);
		++NumPropertyBags;

		const UPropertyBag* PropertyBag = UPropertyBag::GetOrCreateFromDescs(Meta.Descs);
		LoadedPropertyBags.AddUnique(PropertyBag);

		const FBindId BindId = GUE.Names.IndexBindId(IndexType(PropertyBag));
		if (!GUE.Schemas.FindStruct(BindId))
		{
			BindStruct(BindId, PropertyBag);
			++NumMetaBound;
			bBoundAny = true;
		}
	}

	InstancedStructTypeHandleBinding.PropertyBags = MoveTemp(LoadedPropertyBags);

	if (bBoundAny)
	{
		UpdateLoadPlans(*Plans, Customs, GUE.Schemas, Batch.LoadStructIds);
		++NumPlansUpdated;
	}
}

bool FBatchLoader::Load(UObject* Dst, int32 ObjectIndex)
{
	if (ObjectMap[ObjectIndex] == ~0u)
	{
		++NumSkipped;
		return false;
	}

	if (UStruct* Struct = Cast<UStruct>(Dst))
	{
		LoadStructMeta(Struct, ObjectIndex);
	}
	else if (UEnum* Enum = Cast<UEnum>(Dst))
	{
		LoadEnumMeta(Enum, ObjectIndex);
	}
	else
	{
		LoadObject(Dst, ObjectIndex);
	}

	return true;
}

void FBatchLoader::LoadObject(UObject* Dst, FStructView In)
{
	if (!HasLoadPlan(In.Schema.Id, *Plans))
	{
		UpdateLoadPlans(*Plans, Customs, GUE.Schemas, Batch.LoadStructIds);
		++NumPlansUpdated;
	}

	LoadStruct(Dst, In.Values, In.Schema.Id, *Plans);
	++NumLoaded;
}

void FBatchLoader::LoadObject(UObject* Dst, int32 ObjectIndex)
{
	FStructView In = GetStructView(ObjectIndex);

	if (FOverriddenPropertySet* Overrides = FOverridableManager::Get().GetOverriddenProperties(Dst))
	{
		FScopeRestoreOverrides RestoreScope(Overrides);
		LoadObject(Dst, In);
		RestoreObjectOverrides(Dst, ObjectIndex, *Overrides);
	}
	else
	{
		LoadObject(Dst, In);
	}
}

void FBatchLoader::LoadEnumMeta(UEnum* Enum, int32 ObjectIndex)
{
	LoadObject(Enum, GetStructView(ObjectIndex));

	FEnumId EnumId = GUE.Names.IndexEnum(IndexType(Enum));
	bool bRedeclaring = !!GUE.Enums.Find(EnumId);
	if(bRedeclaring)
	{
		DropEnum(EnumId, Enum);
	}
	DeclareEnum(EnumId, Enum);

	UE_LOGFMT(LogNessUObject, Verbose, "{Action} dynamic enum {EnumId}", bRedeclaring ? "Re-declaring" : "Declaring", GUE.Debug.Print(EnumId));
}

void FBatchLoader::LoadStructMeta(UStruct* Struct, int32 ObjectIndex)
{
	LoadObject(Struct, GetStructView(ObjectIndex));

	// Explicitly call Link for all types immediately after loading all named and type-declared meta properties
	Struct->Link(*Struct->GetLinker(), true);

	FBindId BindId = GUE.Names.IndexBindId(IndexType(Struct));
	bool bRebind = !!GUE.Schemas.FindStruct(BindId);
	if (bRebind)
	{
		DropStruct(BindId, Struct);
	}
	BindStructOnly(BindId, Struct);
	BindStructDefaultInstance(Struct);

	UE_LOGFMT(LogNessUObject, Verbose, " {Action} loaded dynamic struct {BindId}", bRebind ? "Re-binding" : "Binding", GUE.Debug.Print(BindId));

	LoadDefaultInstance(Struct, ObjectIndex);
}

void FBatchLoader::LoadDefaultInstance(UStruct* Struct, int32 ObjectIndex)
{
	const FStructView* DefaultInstanceView = GetDefaultInstanceView(ObjectIndex);
	if (!DefaultInstanceView)
	{
		return;
	}

	UpdateLoadPlans(*Plans, Customs, GUE.Schemas, Batch.LoadStructIds);
	++NumPlansUpdated;

	LoadStruct(Struct, DefaultInstanceView->Values, DefaultInstanceView->Schema.Id, *Plans);
}

void FBatchLoader::RestoreObjectOverrides(UObject* Object, int32 ObjectIndex, FOverriddenPropertySet& Overrides)
{
	FStructView StructView = GetStructView(ObjectIndex);

	FRestoreContext Ctx{ GUE.Schemas, GUE.Customs, GUE.Metadatas, MakeConstArrayView(Batch.LoadStructIds) };

	RestoreStructOverrides(Object->GetClass(), StructView, Overrides, Ctx);
}

FStructView FBatchLoader::GetStructView(int32 ObjectIndex) const
{
	check(ObjectIndex < ObjectMap.Num());
	uint32 Index = ObjectMap[ObjectIndex];

	check(int32(Index) < Objects.Num());
	return Objects[Index];
}

const FStructView* FBatchLoader::GetDefaultInstanceView(int32 ObjectIndex) const
{
	check(ObjectIndex < ObjectMap.Num());
	return DefaultInstanceViews.Find(static_cast<int32>(ObjectMap[ObjectIndex]));
}

} // namespace UE::Ness
