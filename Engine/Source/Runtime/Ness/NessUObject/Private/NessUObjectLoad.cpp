// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBind.h"
#include "NessMount.h"
#include "NessPropertyBindingFactories.h"
#include "NessRestoreOverridableInternal.h"
#include "NessUObjectBindingsInternal.h"
#include "NessUObjectLoadSave.h"
#include "NessUObjectMetaBindingsInternal.h"
#include "NessUObjectPacketInternal.h"
#include "NessUObjectRuntime.h"
#include "NessUObjectStatsInternal.h"
#include "NessBindUECore.h"
#include "NessUpgrade.h"
#include "NessVisitSchema.h"
#include "Logging/StructuredLog.h"
#include "Memory/MemoryView.h"
#include "Serialization/MemoryReader.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/TupleFwd.h"
#include "UObject/LinkerLoad.h"
#include "UObject/NameBatchSerialization.h"
#include "UObject/OverridableManager.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////
// {,,UnrealEditor-NessUObject.dll}UE::Ness::GUObjectLoadStats
static FUObjectLoadStats GUObjectLoadStats;

FUObjectLoadStats& GetUObjectLoadStats()
{
	return GUObjectLoadStats;
}

////////////////////////////////////////////////////////////////////////////////
template<typename T>
static TConstArrayView<T> GrabNumAndArray(/* in-out */ FByteReader& It)
{
	uint32 Num = It.Grab<uint32>();
	return MakeArrayView(reinterpret_cast<const T*>(It.GrabBytes(Num * sizeof(T))), Num);
}

static bool IsChildOf(FBindId Base, FStructSchemaHandle SchemaHandle, TConstArrayView<FStructId> LoadStructIds, /* in-out */ TMap<FBindId, bool>& Cache)
{
	check(LoadStructIds.IsValidIndex(SchemaHandle.Id.Idx));
	const FBindId BindId(LoadStructIds[SchemaHandle.Id.Idx]);
	if (bool* bCached = Cache.Find(BindId))
	{
		return *bCached;
	}

	const FOptionalStructSchemaHandle OptionalSuper = FSchemaVisitor(SchemaHandle).GetDeclSuper();
	if (!OptionalSuper)
	{
		return Cache.Emplace(BindId, false);
	}

	const FStructSchemaId SuperSchemaId = OptionalSuper.Id.Get();
	check(LoadStructIds.IsValidIndex(SuperSchemaId.Idx));
	const bool bIsChild = FBindId(LoadStructIds[SuperSchemaId.Idx]) == Base || IsChildOf(Base, { SuperSchemaId, SchemaHandle.Batch }, LoadStructIds, Cache);
	return Cache.Emplace(BindId, bIsChild);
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

FUObjectBatch::FUObjectBatch(const FUObjectPacket& Packet, TPair<FSensitiveName, FSensitiveName> RemapNames)
{
	// Intern saved names
	{
		FByteReader It(Packet.GetNameStream());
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
	FIdTranslator RuntimeIds(GUEIds.Indexer, MakeConstArrayView(Names), *SavedSchemas);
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
	TArray<FInnerId> RuntimeIds = IndexAllRuntimeIds(TranslatedSchemas, GUEIds.Indexer);
	Upgrade::FBatchUpgrader Upgrader(TranslatedSchemas, RuntimeIds, GUEIds.Indexer);
	FBindDeclarations Declarations(GUE.Enums, Customs, GUE.Schemas);

	const uint32 NumStructs = static_cast<uint32>(LoadStructIds.Num());
	const uint32 NumSchemas = static_cast<uint32>(RuntimeIds.Num());
	TBitArray<> ExclusionFilter(false, NumSchemas);

	const FStructId LoweredBases[] = { GUEIds.Structs.ScriptInterface, GUEIds.Structs.MulticastDelegate };

	for (uint32 Idx = 0; Idx < NumStructs; ++Idx)
	{
		const FType Type = GUEIds.Indexer.Resolve(LoadStructIds[Idx]);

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
		const FType Type = GUEIds.Indexer.Resolve(RuntimeIds[Idx].AsEnum());

		// Data defined enums (e.g. UserDefinedEnum) may have no runtime declaration at match time.
		if (!IsTypeNative(Type))
		{
			ExclusionFilter[Idx] = true;
		}
	}

	return Upgrader.MatchSchemas(Declarations, ExclusionFilter);
}

FLinkerBatchLoader::FLinkerBatchLoader(FCustomBindings& InCustoms, FUObjectBatch&& InBatch, const FUObjectPacket& Packet)
: Batch(MoveTemp(InBatch))
, InstancedStructTypeHandleBinding(InCustoms)
, Customs(InCustoms)
{
	// Read objects
	{
		FByteReader It(Packet.GetValueStream());
		while (uint64 NumBytes = It.GrabVarIntU())
		{
			FByteReader ObjIt(It.GrabSlice(NumBytes));
			verify(ObjIt.Grab<uint32>() == FMagics::SliceMarker);
			const FStructSchemaId Id = { ObjIt.Grab<uint32>() };
			Objects.Add({ { Id, Batch.MountedBatch }, ObjIt});
		}
	}

	// Read object map and the state of each export it maps
	{
		FByteReader It(Packet.GetObjectMapStream());
		ObjectMap = GrabNumAndArray<uint32>(It);
		ObjectState = GrabNumAndArray<EObjectState>(It);
	}
	check(ObjectMap.Num() >= Objects.Num());
	check(ObjectState.Num() == ObjectMap.Num());
	check(!Objects.IsEmpty());

	// Read default instances, keyed by object index
	{
		FByteReader It(Packet.GetDefaultInstanceStream());
		while (uint64 NumBytes = It.GrabVarIntU())
		{
			FByteReader InstanceIt(It.GrabSlice(NumBytes));
			const int32 ObjectIndex = IntCastChecked<int32>(InstanceIt.Grab<uint32>());
			const FStructSchemaId DefaultInstanceId = { InstanceIt.Grab<uint32>() };
			DefaultInstanceViews.Add(ObjectIndex, { { DefaultInstanceId, Batch.MountedBatch }, InstanceIt });
		}
	}

	// Todo: loading all identified meta type exports up front requires access to export table information for object creation
	FMetaSchemasArray EnumSchemas;     // debug only
	FMetaSchemasArray StructSchemas;   // debug only
	FMetaSchemasArray PropertySchemas; // actively used in CacheParametricPropertySchemas
	IdentifyMetaTypes(EnumSchemas, StructSchemas, PropertySchemas);
	CacheParametricPropertySchemas(PropertySchemas);

	SchemaBindPendingDataDefinedTypes();

	// Create load plans
	Plans = CreateLoadPlans(Batch.MountedBatch, Customs, GUE.Schemas, Batch.LoadStructIds, ESchemaFormat::StableNames);

	// Load and bind property bags before any export is loaded
	{
		FByteReader It(Packet.GetPropertyBagStream());
		LoadAndBindPropertyBags(It);
	}
}

FLinkerBatchLoader::~FLinkerBatchLoader()
{
	Plans.Reset();
}

static void LogMetaTypes(FAnsiStringView Category, TConstArrayView<FStructSchemaId> Schemas, TConstArrayView<FStructId> LoadStructIds, TConstArrayView<FStructView> Objects)
{
	TMap<uint32, int32> NumObjects;
	for (FStructSchemaId SchemaId : Schemas)
	{
		NumObjects.Add(SchemaId.Idx, 0);
	}
	for (const FStructView& Object : Objects)
	{
		if (int32* Num = NumObjects.Find(Object.Schema.Id.Idx))
		{
			++*Num;
		}
	}

	TStringBuilder<512> Out;
	for (FStructSchemaId SchemaId : Schemas)
	{
		// Skip base schemas that are only present as supers
		const int32 Num = NumObjects[SchemaId.Idx];
		if (!Objects.IsEmpty() && Num == 0)
		{
			continue;
		}

		Out << (Out.Len() ? TEXT(", ") : TEXT("")) << GUEIds.Debug.Print(LoadStructIds[SchemaId.Idx]);
		if (!Objects.IsEmpty())
		{
			Out << TEXT(':') << Num;
		}
	}

	if (Out.Len())
	{
		UE_LOGFMT(LogNessUObject, Verbose, "Identified {Category} schemas [{Schemas}]", Category, Out.ToView());
	}
}

void FLinkerBatchLoader::IdentifyMetaTypes(FMetaSchemasArray& OutEnumSchemas, FMetaSchemasArray& OutStructSchemas, FMetaSchemasArray& OutPropertySchemas)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(IdentifyMetaTypes);

	TMap<FBindId, bool> IsEnum;
	TMap<FBindId, bool> IsStruct;
	TMap<FBindId, bool> IsProperty;

	for (int32 Idx = 0, Num = Batch.LoadStructIds.Num(); Idx < Num; ++Idx)
	{
		const FStructSchemaId SchemaId{ static_cast<uint32>(Idx) };
		const FStructSchemaHandle Schema{ SchemaId, Batch.MountedBatch };
		if (IsChildOf(GUEIds.Structs.Enum, Schema, Batch.LoadStructIds, IsEnum))
		{
			OutEnumSchemas.Add(SchemaId);
		}
		else if (IsChildOf(GUEIds.Structs.Struct, Schema, Batch.LoadStructIds, IsStruct))
		{
			OutStructSchemas.Add(SchemaId);
		}
		else if (IsChildOf(GUEIds.Properties.Property, Schema, Batch.LoadStructIds, IsProperty))
		{
			OutPropertySchemas.Add(SchemaId);
		}
	}

	if (UE_LOG_ACTIVE(LogNessUObject, Verbose))
	{
		LogMetaTypes("Enum", OutEnumSchemas, Batch.LoadStructIds, Objects);
		LogMetaTypes("Struct", OutStructSchemas, Batch.LoadStructIds, Objects);
		LogMetaTypes("Property", OutPropertySchemas, Batch.LoadStructIds, {});
	}
}

void FLinkerBatchLoader::CacheParametricPropertySchemas(TConstArrayView<FStructSchemaId> PropertySchemas)
{
	// Only parametric FProperty schemas (e.g. ArrayProperty<BoolProperty>) are bound on demand, the rest at startup
	for (FStructSchemaId SchemaId : PropertySchemas)
	{
		const FStructId Id = Batch.LoadStructIds[SchemaId.Idx];
		if (GUEIds.Indexer.Resolve(Id).Name.IsParametric() && !GUE.Customs.FindStruct(FBindId(Id)))
		{
			GUE.Factories->Fields.BindFromSchema(FDualStructId(Id));
			GetUObjectLoadStats().NumBoundMetaSchemas.fetch_add(1, std::memory_order_relaxed);
		}
	}
}

void FLinkerBatchLoader::LoadAndBindPropertyBags(FByteReader& It)
{
	TArray<const UPropertyBag*> LoadedPropertyBags;
	bool bBoundAny = false;
	while (uint64 NumBytes = It.GrabVarIntU())
	{
		FByteReader PropertyBagIt(It.GrabSlice(NumBytes));
		const FStructSchemaId Id = { PropertyBagIt.Grab<uint32>() };
		check(FBindId(Batch.LoadStructIds[Id.Idx]) == GUEIds.Structs.PropertyBagMeta);

		FPropertyBagMeta Meta;
		LoadStruct(&Meta, PropertyBagIt, Id, *Plans);
		GetUObjectLoadStats().NumLoadedPropertyBags.fetch_add(1, std::memory_order_relaxed);

		const UPropertyBag* PropertyBag = UPropertyBag::GetOrCreateFromDescs(Meta.Descs);
		LoadedPropertyBags.AddUnique(PropertyBag);

		const FBindId BindId = GUEIds.Indexer.IndexBindId(IndexType(PropertyBag));
		if (!GUE.Schemas.FindStruct(BindId))
		{
			BindStruct(BindId, PropertyBag);
			GetUObjectLoadStats().NumBoundMetaSchemas.fetch_add(1, std::memory_order_relaxed);
			bBoundAny = true;
		}
	}

	InstancedStructTypeHandleBinding.PropertyBags = MoveTemp(LoadedPropertyBags);

	if (bBoundAny)
	{
		UpdateLoadPlans(*Plans, Customs, GUE.Schemas, Batch.LoadStructIds);
		GetUObjectLoadStats().NumUpdatedLoadPlans.fetch_add(1, std::memory_order_relaxed);
	}
}

void FLinkerBatchLoader::MarkSkipped(int32 ObjectIndex)
{
	// todo: update once we actually use the Incomplete state at save
	check(ObjectState[ObjectIndex] == EObjectState::NoData);
	GetUObjectLoadStats().NumSkippedObjects.fetch_add(1, std::memory_order_relaxed);
}

void FLinkerBatchLoader::LoadObject(UObject* Dst, int32 ObjectIndex)
{
	check(ObjectState[ObjectIndex] == EObjectState::FullObject);

	// for now only data defined types are saved as full objects
	if (UStruct* Struct = Cast<UStruct>(Dst))
	{
		LoadMetaStruct(Struct, ObjectIndex);
	}
	else
	{
		LoadMetaEnum(CastChecked<UEnum>(Dst), ObjectIndex);
	}
}

void FLinkerBatchLoader::LoadObject(UObject* Dst, FStructView In)
{
	if (!HasLoadPlan(In.Schema.Id, *Plans))
	{
		UpdateLoadPlans(*Plans, Customs, GUE.Schemas, Batch.LoadStructIds);
		GetUObjectLoadStats().NumUpdatedLoadPlans.fetch_add(1, std::memory_order_relaxed);
	}

	LoadStruct(Dst, In.Values, In.Schema.Id, *Plans);
	GetUObjectLoadStats().NumLoadedObjects.fetch_add(1, std::memory_order_relaxed);
}

void FLinkerBatchLoader::LoadProperties(UObject* Dst, int32 ObjectIndex)
{
	check(ObjectState[ObjectIndex] == EObjectState::Properties);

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

void FLinkerBatchLoader::LoadMetaEnum(UEnum* Enum, int32 ObjectIndex)
{
	LoadObject(Enum, GetStructView(ObjectIndex));

	SchemaBindPendingDataDefinedTypes();
}

void FLinkerBatchLoader::LoadMetaStruct(UStruct* Struct, int32 ObjectIndex)
{
	LoadObject(Struct, GetStructView(ObjectIndex));

	// Explicitly call Link for all types immediately after loading all named and type-declared meta properties
	Struct->Link(*Struct->GetLinker(), true);

	if (Struct->HasAnyCastFlags(CASTCLASS_UFunction))
	{
		return;
	}

	// UserDefinedStruct needs to load its default before we can bind it
	SchemaBindPendingDataDefinedTypes(/*bBindDefaults*/false);

	LoadDefaultInstance(Struct, ObjectIndex);

	DispatchDefaultBinds();
}

void FLinkerBatchLoader::LoadDefaultInstance(UStruct* Struct, int32 ObjectIndex)
{
	const FStructView* DefaultInstanceView = GetDefaultInstanceView(ObjectIndex);
	if (!DefaultInstanceView)
	{
		return;
	}

	UpdateLoadPlans(*Plans, Customs, GUE.Schemas, Batch.LoadStructIds);
	GetUObjectLoadStats().NumUpdatedLoadPlans.fetch_add(1, std::memory_order_relaxed);

	LoadStruct(Struct, DefaultInstanceView->Values, DefaultInstanceView->Schema.Id, *Plans);
}

void FLinkerBatchLoader::RestoreObjectOverrides(UObject* Object, int32 ObjectIndex, FOverriddenPropertySet& Overrides)
{
	FStructView StructView = GetStructView(ObjectIndex);

	FRestoreContext Ctx{ GUE.Schemas, GUE.Customs, GUE.Metadatas, MakeConstArrayView(Batch.LoadStructIds) };

	RestoreStructOverrides(Object->GetClass(), StructView, Overrides, Ctx);
}

FStructView FLinkerBatchLoader::GetStructView(int32 ObjectIndex) const
{
	check(ObjectIndex < ObjectMap.Num());
	uint32 Index = ObjectMap[ObjectIndex];

	check(int32(Index) < Objects.Num());
	return Objects[Index];
}

const FStructView* FLinkerBatchLoader::GetDefaultInstanceView(int32 ObjectIndex) const
{
	check(ObjectIndex < ObjectMap.Num());
	return DefaultInstanceViews.Find(static_cast<int32>(ObjectMap[ObjectIndex]));
}

} // namespace UE::Ness
