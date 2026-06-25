// Copyright Epic Games, Inc. All Rights Reserved.

#include "Logging/StructuredLog.h"
#include "Memory/MemoryView.h"
#include "PlainPropsBind.h"
#include "PlainPropsUObjectMetaBindingsInternal.h"
#include "PlainPropsMount.h"
#include "PlainPropsRestoreOverridableInternal.h"
#include "PlainPropsRoundtripTest.h"
#include "PlainPropsUeCoreBindings.h"
#include "PlainPropsUObjectBindingsInternal.h"
#include "PlainPropsUObjectHooks.h"
#include "PlainPropsUObjectLoadSave.h"
#include "PlainPropsUObjectRuntime.h"
#include "PlainPropsVisitSchema.h"
#include "Serialization/MemoryReader.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/TupleFwd.h"
#include "UObject/LinkerLoad.h"
#include "UObject/NameBatchSerialization.h"
#include "UObject/OverridableManager.h"
#include "UObject/UObjectThreadContext.h"

namespace PlainProps::UE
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
			UE_LOGFMT(LogPlainPropsUObject, Warning, "PropertyBag index {Index} out of range ({Num}).", Index, PropertyBags.Num());
		}
	}
	else
	{
		TObjectPtr<UObject> Export;
		LoadStruct(&Export, It.GrabStruct());
		DstStruct = Cast<UScriptStruct>(Export);
	}
}

FBatchLoader::FBatchLoader(FCustomBindings& InCustoms, FMemoryView Data, TPair<FSensitiveName, FSensitiveName> RemapNames)
: InstancedStructTypeHandleBinding(InCustoms)
, Customs(InCustoms)
{
	// Read ids
	FByteReader It(Data);
	verify(It.Grab<uint32>() == Magics[0]);
	ReadStableNames(It);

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

	// Read and mount schemas
	verify(It.Grab<uint32>() == Magics[1]);
	It.SkipAlignmentPadding<uint32>();
	uint32 SchemasSize = It.Grab<uint32>();
	const FSchemaBatch* SavedSchemas = ValidateSchemas(It.GrabSlice(SchemasSize));

	// Bind saved ids to runtime ids, make new schemas with new ids and mount them
	FIdTranslator RuntimeIds(GUE.Names, MakeConstArrayView(Names), *SavedSchemas);
	TranslatedSchemas = CreateTranslatedSchemas(*SavedSchemas, RuntimeIds.Translation);
	FSchemaBatchId Batch = MountReadSchemas(TranslatedSchemas);
	LoadStructIds = RuntimeIds.Translation.GetStructIds(NumStructSchemas(Batch));

	// Read objects
	verify(It.Grab<uint32>() == Magics[2]);
	while (uint64 NumBytes = It.GrabVarIntU())
	{	
		FByteReader ObjIt(It.GrabSlice(NumBytes));
		verify(ObjIt.Grab<uint32>() == Magics[3]);
		const FStructSchemaId Id = { ObjIt.Grab<uint32>() };
		Objects.Add({ { Id, Batch }, ObjIt});
	}

	verify(It.Grab<uint32>() == Magics[4]);
	ObjectMap = GrabNumAndArray<uint32>(It);
	check(ObjectMap.Num() >= Objects.Num());
	check(!Objects.IsEmpty());

	// Read default instances, keyed by object index
	verify(It.Grab<uint32>() == Magics[5]);
	while (uint64 NumBytes = It.GrabVarIntU())
	{
		FByteReader InstanceIt(It.GrabSlice(NumBytes));
		const int32 ObjectIndex = IntCastChecked<int32>(InstanceIt.Grab<uint32>());
		const FStructSchemaId DefaultInstanceId = { InstanceIt.Grab<uint32>() };
		DefaultInstanceViews.Add(ObjectIndex, { { DefaultInstanceId, Batch }, InstanceIt });
	}

	FMetaIndicesArray EnumIndices;
	FMetaIndicesArray StructIndices;
	IdentifyMetaTypes(EnumIndices, StructIndices);
	BindMetaTypes(EnumIndices, StructIndices);

	// Create load plans
	Plans = CreateLoadPlans(Batch, Customs, GUE.Schemas, LoadStructIds, ESchemaFormat::StableNames);

	// Load and bind property bags before any export is loaded
	verify(It.Grab<uint32>() == Magics[6]);
	LoadAndBindPropertyBags(It);
}

FBatchLoader::~FBatchLoader()
{
	Plans.Reset();
	if (!Objects.IsEmpty())
	{
		UnmountReadSchemas(Objects[0].Schema.Batch);
	}
	DestroyTranslatedSchemas(TranslatedSchemas);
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

		if (IsMetaType(GUE.Structs.Struct, StructView.Schema, LoadStructIds, IsStructMetaCache))
		{
			OutStructIndices.Add(ObjectIndex);
		}
		else if (IsMetaType(GUE.Structs.Enum, StructView.Schema, LoadStructIds, IsEnumMetaCache))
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
		const FBindId BindId(LoadStructIds[StructView.Schema.Id.Idx]);
		BindEnumMeta(BindId, StructView.Schema, LoadStructIds);
		++NumMetaBound;
	}

	for (int32 ObjectIndex : StructIndices)
	{
		const FStructView& StructView = Objects[ObjectIndex];
		const FBindId BindId(LoadStructIds[StructView.Schema.Id.Idx]);
		BindStructMeta(BindId, StructView.Schema, LoadStructIds);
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
		check(FBindId(LoadStructIds[Id.Idx]) == GUE.Structs.PropertyBagMeta);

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
		UpdateLoadPlans(*Plans, Customs, GUE.Schemas, LoadStructIds);
		++NumPlansUpdated;
	}
}

void FBatchLoader::ReadStableNames(FByteReader& It)
{
	TConstArrayView64<uint8> NameBatch = GrabNumAndArray<uint8>(It);
	TConstArrayView<int32> NameNumbers = GrabNumAndArray<int32>(It);
	FMemoryReaderView Ar(MakeArrayView(NameBatch.GetData(), NameBatch.Num()));
	TArray<FDisplayNameEntryId> NameEntries = LoadNameBatch(Ar);
	Names.Reserve(NameEntries.Num());
	check(NameEntries.Num() == NameNumbers.Num());
	for (int64 Idx = 0, Num = NameEntries.Num(); Idx < Num; ++Idx)
	{
		Names.Emplace(NameEntries[Idx].ToName(NameNumbers[Idx]));
	}
}

void FBatchLoader::Load(UObject* Dst, int32 ObjectIndex)
{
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
}

void FBatchLoader::LoadObject(UObject* Dst, FStructView In)
{
	if (!HasLoadPlan(In.Schema.Id, *Plans))
	{
		UpdateLoadPlans(*Plans, Customs, GUE.Schemas, LoadStructIds);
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
		UE::DropEnum(EnumId, Enum);
	}
	UE::DeclareEnum(EnumId, Enum);

	UE_LOGFMT(LogPlainPropsUObject, Verbose, "{Action} dynamic enum {EnumId}", bRedeclaring ? "Re-declaring" : "Declaring", GUE.Debug.Print(EnumId));
}

void FBatchLoader::LoadStructMeta(UStruct* Struct, int32 ObjectIndex)
{
	LoadObject(Struct, GetStructView(ObjectIndex));

	// Explicitly call Link for all types immediately after loading all named and type-declared meta properties
	Struct->Link(*Struct->GetLinker(), true);

	FBindId BindId = GUE.Names.IndexBindId(PlainProps::UE::IndexType(Struct));
	bool bRebind = !!GUE.Schemas.FindStruct(BindId);
	if (bRebind)
	{
		UE::DropStruct(BindId, Struct);
	}
	BindStructOnly(BindId, Struct);
	BindStructDefaultInstance(Struct);

	UE_LOGFMT(LogPlainPropsUObject, Verbose, " {Action} loaded dynamic struct {BindId}", bRebind ? "Re-binding" : "Binding", GUE.Debug.Print(BindId));

	LoadDefaultInstance(Struct, ObjectIndex);
}

void FBatchLoader::LoadDefaultInstance(UStruct* Struct, int32 ObjectIndex)
{
	const FStructView* DefaultInstanceView = GetDefaultInstanceView(ObjectIndex);
	if (!DefaultInstanceView)
	{
		return;
	}

	UpdateLoadPlans(*Plans, Customs, GUE.Schemas, LoadStructIds);
	++NumPlansUpdated;

	LoadStruct(Struct, DefaultInstanceView->Values, DefaultInstanceView->Schema.Id, *Plans);
}

void FBatchLoader::RestoreObjectOverrides(UObject* Object, int32 ObjectIndex, FOverriddenPropertySet& Overrides)
{
	FStructView StructView = GetStructView(ObjectIndex);

	FRestoreContext Ctx{ GUE.Schemas, GUE.Customs, GUE.Metadatas, MakeConstArrayView(LoadStructIds) };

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

} // namespace PlainProps::UE
