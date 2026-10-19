// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBuildSchema.h"
#include "NessDeclareMember.h"
#include "NessLinker.h"
#include "NessUObjectBindingsInternal.h"
#include "NessUObjectLoadSave.h"
#include "NessUObjectMetaBindingsInternal.h"
#include "NessUObjectPacketInternal.h"
#include "NessUObjectRuntime.h"
#include "NessUObjectStatsInternal.h"
#include "NessBindUECore.h"
#include "NessVisitDeclaration.h"
#include "NessWrite.h"
#include "Serialization/BufferWriter.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/LinkerSave.h"
#include "UObject/NameBatchSerialization.h"
#include "UObject/OverridableManager.h"

namespace UE::Ness
{

FBuiltStruct* SaveStructOverrides(const FOverriddenPropertySet&, FBaseline, FBindId, const FSaveContext&);

template<typename ArrayType>
static void WriteNumAndArray(TArray64<uint8>& Out, const ArrayType& Items)
{
	WriteInt(Out, IntCastChecked<uint32>(Items.Num()));
	WriteArray(Out, Items);
}

struct FBatchSaver::FSavedObject
{
	FBindId			Id;
	FBuiltStruct*	Built;
};

struct FBatchSaver::FSavedDefault
{
	uint32			ObjectIndex;
	FBindId			Id;
	FBuiltStruct*	Built;
};

FInstancedStructTypeHandleBinding::FInstancedStructTypeHandleBinding(FCustomBindings& InCustoms)
	: ExportMember(GUEIds.Indexer.NameMember(FName("Export")))
	, IndexMember(GUEIds.Indexer.NameMember(FName("Index")))
	, Customs(InCustoms)
{
	if (!Customs.FindStruct(GUEIds.Structs.InstancedStructTypeHandle))
	{
		const FMemberId		Names[] = { ExportMember, IndexMember };
		const FMemberSpec	Specs[] = { FMemberSpec(GUEIds.Structs.ObjectPtr), Specify<int32>() };
		Customs.BindStruct(GUEIds.Structs.InstancedStructTypeHandle, *this,
			UE::Ness::Declare({ LowerCast(FBindId(GUEIds.Structs.InstancedStructTypeHandle)), NoId, 0, EMemberPresence::AllowSparse, Names, Specs }), {});
		bBound = true;
	}
}

FInstancedStructTypeHandleBinding::~FInstancedStructTypeHandleBinding()
{
	if (bBound)
	{
		Customs.DropStruct(GUEIds.Structs.InstancedStructTypeHandle);
	}
}

void FInstancedStructTypeHandleBinding::SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline, const FSaveContext& Ctx)
{
	const UScriptStruct* SrcStruct = *static_cast<const UScriptStruct* const*>(Src);
	if (const UPropertyBag* Bag = Cast<UPropertyBag>(SrcStruct))
	{
		int32 BagIndex = PropertyBags.IndexOfByKey(Bag);
		if (BagIndex == INDEX_NONE)
		{
			BagIndex = PropertyBags.Add(Bag);
		}
		Dst.Add(IndexMember, BagIndex);
	}
	else
	{
		Dst.AddStruct(ExportMember, GUEIds.Structs.ObjectPtr, SaveStruct(&SrcStruct, GUEIds.Structs.ObjectPtr, Ctx));
	}
}

bool FInstancedStructTypeHandleBinding::DiffCustom(const void* A, const void* B, const FBindContext&) const
{
	return *static_cast<const UScriptStruct* const*>(A) != *static_cast<const UScriptStruct* const*>(B);
}

const TSet<FBindId>& FUnsupportedStructCache::GetUnsupportedStructs(FBindId Id)
{
	if (const TSet<FBindId>* Found = Unsupported.Find(Id))
	{
		return *Found;
	}

	TSet<FBindId> Out;
	TSet<FBindId> Visited;
	Collect(Id, Out, Visited);
	return Unsupported.Add(Id, MoveTemp(Out));
}

void FUnsupportedStructCache::Collect(FBindId Id, TSet<FBindId>& Out, TSet<FBindId>& Visited)
{
	bool bAlreadyVisited = false;
	Visited.Add(Id, &bAlreadyVisited);
	if (bAlreadyVisited)
	{
		return;
	}

	if (const TSet<FBindId>* Found = Unsupported.Find(Id))
	{
		Out.Append(*Found);
		return;
	}

	if (UnsupportedStructs.Contains(Id))
	{
		Out.Add(Id);
	}

	TConstArrayView<FInnerStruct> LoweredInners;
	const FStructDeclaration* Declaration = Customs.FindStruct(Id, /* out */ LoweredInners)
		? Customs.FindDeclaration(Id)
		: Schemas.FindDeclaration(Id);
	if (!Declaration)
	{
		return;
	}

	// Declared struct ids are bound under the same index, except lowered ids that custom bindings list in LoweredInners
	FDeclarationVisitor It(*Declaration);
	if (FOptionalDeclId Super = It.GetSuper())
	{
		Collect(UpCast(Super.Get()), Out, Visited);
	}
	while (It.HasMore())
	{
		const FMemberDeclaration Member = It.GrabMember();
		if (Member.InnermostId && Member.GetInnermostType().IsStruct())
		{
			Collect(Member.InnermostId.Get().AsStructBindId(), Out, Visited);
		}
	}
	for (const FInnerStruct& Inner : LoweredInners)
	{
		Collect(Inner.Id, Out, Visited);
	}
}

FBatchSaver::~FBatchSaver() = default;

FBatchSaver::FBatchSaver(FCustomBindings& InCustoms, int32 NumReserve)
: InstancedStructTypeHandleBinding(InCustoms)
, FlatCtx{FDefaultRuntime::MakeBindContext(InCustoms), Scratch, nullptr}
, DeltaCtx{FDefaultRuntime::MakeBindContext(InCustoms), Scratch, &GUE.Defaults}
{
	SavedObjects.Reserve(NumReserve);
	ObjectMap.Reserve(NumReserve);
	ObjectPayloadTypes.Reserve(NumReserve);
}

FBuiltStruct* FBatchSaver::SaveImpl(FBindId Id, const UClass* Class, const UObject* Object, const UClass* ArchClass, const UObject* Arch)
{
	// Normal objects delta serialize with or without a baseline of the same class
	if (ArchClass == nullptr || Class == ArchClass)
	{
		return SaveStructDelta(Object, FBaseline(Arch), Id, DeltaCtx);
	}

	// Blueprint CDOs should be the only objects delta-serializing against a super class
	check(Object->HasAllFlags(RF_ClassDefaultObject));
	check(!Object->GetClass()->HasAllClassFlags(CLASS_Native));

	// Archetype is some super class, save derived part(s) with null archetype,
	// and delta-serialize the matching part of the object inheritance chain
	check(Class->IsChildOf(ArchClass));
	TArray<FDefaultLink, TInlineAllocator<4>> Chain;
	const UClass* SuperIt = Class;
	while ((SuperIt = FindEffectiveClass(SuperIt->GetSuperClass())))
	{
		Chain.Emplace(nullptr);
		if (SuperIt == ArchClass)
		{
			Chain.Emplace(Arch);
			break;
		}
	}

	checkf(SuperIt == ArchClass, TEXT("The super walk was expected to find the passed in archetype class"));
	return SaveStructDelta(Object, FBaseline(Chain.GetData(), Chain.Num()), Id, DeltaCtx);
}

void FBatchSaver::AddObject(uint32 Index, EObjectPayloadType PayloadType)
{
	check(ObjectMap.Num() == ObjectPayloadTypes.Num());

	ObjectMap.Add(Index);
	ObjectPayloadTypes.Add(PayloadType);
}

void FBatchSaver::Save(FBindId Id, const UObject* Object, const UObject* Arch, EObjectPayloadType PayloadType)
{
	FBuiltStruct* Built;
	if (Arch)
	{
		const UClass* Class = FindEffectiveClass(Object->GetClass());
		const UClass* ArchClass = FindEffectiveClass(Arch->GetClass());
		Arch = ArchClass ? Arch : nullptr;
		check(Class);
		Built = SaveImpl(Id, Class, Object, ArchClass, Arch);
	}
	else
	{
		Built = SaveImpl(Id, Object->GetClass(), Object, nullptr, nullptr);
	}
	AddObject(SavedObjects.Num(), PayloadType);
	SavedObjects.Emplace(Id, Built);
}

void FBatchSaver::SaveStructMeta(FBindId Id, const UStruct* Struct)
{
	const int32 ObjectIndex = SavedObjects.Num();
	Save(Id, Struct, Struct->GetClass()->GetDefaultObject(), EObjectPayloadType::Full);
	check(ObjectIndex == SavedObjects.Num() - 1);

	if (FOptionalBindId DefaultId = GetStructDefaultInstanceId(Struct))
	{
		FBuiltStruct* BuiltDefault = SaveStruct(Struct, DefaultId.Get(), DeltaCtx);
		SavedDefaults.Emplace(ObjectIndex, DefaultId.Get(), BuiltDefault);
	}
}

void FBatchSaver::SaveEnumMeta(FBindId Id, const UEnum* Enum)
{
	Save(Id, Enum, Enum->GetClass()->GetDefaultObject(), EObjectPayloadType::Full);
}

void FBatchSaver::SaveObjectWithOverrides(FBindId Id, const UObject* Object, const FOverriddenPropertySet& Overriddes, const UObject* Arch)
{
	FBuiltStruct* Built = SaveStructOverrides(Overriddes, FBaseline(Arch), Id, DeltaCtx);

	AddObject(SavedObjects.Num(), EObjectPayloadType::Properties);
	SavedObjects.Emplace(Id, Built);
}

void FBatchSaver::Skip(FBindId Id, const UObject* Object)
{
	AddObject(~0u, EObjectPayloadType::None);
}

void FBatchSaver::SavePropertyBags()
{
	SavedPropertyBags.Reserve(InstancedStructTypeHandleBinding.PropertyBags.Num());
	for (const UPropertyBag* Bag : InstancedStructTypeHandleBinding.PropertyBags)
	{
		FPropertyBagMeta Meta(Bag);
		FBindId Id(GUEIds.Structs.PropertyBagMeta);
		SavedPropertyBags.Emplace(Id, SaveStruct(&Meta, Id, DeltaCtx));
	}
}

void FBatchSaver::WriteStableNames(TArray64<uint8>& Out, TConstArrayView<FNameId> UsedNames) const
{
	// Use existing SaveNameBatch() API for now, can be optimized later

	TArray<FDisplayNameEntryId> Entries;
	TArray<int32> Numbers;
	Entries.Reserve(UsedNames.Num());
	Numbers.Reserve(UsedNames.Num());
	for (FNameId NameId : UsedNames)
	{
		FSensitiveName SensitiveName = GUEIds.Indexer.ResolveName(NameId);
		FName Name = SensitiveName.ToName();
		Entries.Add(FDisplayNameEntryId(Name));
		Numbers.Add(Name.GetNumber());
	}

	FBufferWriter NameMapArchive(nullptr, 0, EBufferWriterFlags::AllowResize | EBufferWriterFlags::TakeOwnership);
	SaveNameBatch(Entries, NameMapArchive);

	WriteNumAndArray(Out, TArrayView<uint8>(static_cast<uint8*>(NameMapArchive.GetWriterData()), static_cast<int32>(NameMapArchive.Tell())));
	WriteNumAndArray(Out, Numbers);
}

TArray64<uint8>	FBatchSaver::Write(TArray<FStructId>* OutRuntimeIds) const
{
	if (SavedObjects.Num() == 0)
	{
		return {};
	}

	ESchemaFormat Format = OutRuntimeIds ? ESchemaFormat::InMemoryNames : ESchemaFormat::StableNames;

	// Build partial schemas
	const FBindDeclarations Types(GUE.Enums, FlatCtx.Customs, GUE.Schemas);
	FSchemasBuilder SchemaBuilders(GUEIds.Indexer, Types, Scratch, Format);
	for (const FSavedObject& Object : SavedObjects)
	{
		SchemaBuilders.NoteStructAndMembers(Object.Id, *Object.Built);
	}
	for (const FSavedDefault& Default : SavedDefaults)
	{
		SchemaBuilders.NoteStructAndMembers(Default.Id, *Default.Built);
	}
	check(SavedPropertyBags.Num() == InstancedStructTypeHandleBinding.PropertyBags.Num());
	for (const FSavedObject& Object : SavedPropertyBags)
	{
		SchemaBuilders.NoteStructAndMembers(Object.Id, *Object.Built);
	}
	FBuiltSchemas Schemas = SchemaBuilders.Build();

	// Save schema ids on the side when using InMemoryNames
	if (OutRuntimeIds)
	{
		*OutRuntimeIds = ExtractRuntimeIds(Schemas);
	}

	FWriter Writer(GUEIds.Indexer, Types, Schemas, Format);
	return Write(Writer, OutRuntimeIds == nullptr);
}

TArray64<uint8> FBatchSaver::Write(const FWriter& Writer, bool bWithNames) const
{
	TArray64<uint8> Dest;
	FUObjectPacketBuilder Builder(Dest);
	Write(Writer, bWithNames, Builder);
	Builder.Finish();
	return Dest;
}

void FBatchSaver::Write(const FWriter& Writer, bool bWithNames, FUObjectPacketBuilder& Builder) const
{
	TArray64<uint8> Tmp;
	FUObjectPacketBuilder::FSection Out;

	// Write out FNames when using StableNames
	if (bWithNames)
	{
		Out = Builder.Enter(FMagics::Names);
		WriteStableNames(Out, Writer.GetUsedNames());
	}

	// Write schemas
	Out = Builder.Enter(FMagics::Schemas);
	Writer.WriteSchemas(Tmp);
	WriteNumAndArray(Out, TArrayView<const uint8, int64>(Tmp));
	Tmp.Reset();

	// Write objects
	Out = Builder.Enter(FMagics::Values);
	for (const FSavedObject& Object : SavedObjects)
	{
		WriteInt(Tmp, FMagics::SliceMarker);
		WriteInt(Tmp, Writer.GetWriteId(Object.Id).Get().Idx);
		Writer.WriteMembers(Tmp, Object.Id, *Object.Built);
		WriteSkippableSlice(Out, Tmp);
		Tmp.Reset();
	}

	// Write object terminator
	WriteSkippableSlice(Out, TConstArrayView64<uint8>());

	// Write object map that allows for empty objects/(indices) without built data, and what the load
	// should do with each of the exports they map
	Out = Builder.Enter(FMagics::ObjectMap);
	WriteNumAndArray(Out, ObjectMap);
	WriteNumAndArray(Out, ObjectPayloadTypes);

	// Write default instances on the side, keyed by object index (only objects that have one)
	Out = Builder.Enter(FMagics::Defaults);
	for (int32 DefaultIndex = 0; DefaultIndex < SavedDefaults.Num(); ++DefaultIndex)
	{
		const FSavedDefault& Default = SavedDefaults[DefaultIndex];
		WriteInt(Tmp, Default.ObjectIndex);
		WriteInt(Tmp, Writer.GetWriteId(Default.Id).Get().Idx);
		Writer.WriteMembers(Tmp, Default.Id, *Default.Built);
		WriteSkippableSlice(Out, Tmp);
		Tmp.Reset();
	}

	// Write default instance terminator
	WriteSkippableSlice(Out, TConstArrayView64<uint8>());

	// Write property bags
	Out = Builder.Enter(FMagics::PropBags);
	for (const FSavedObject& Object : SavedPropertyBags)
	{
		WriteInt(Tmp, Writer.GetWriteId(Object.Id).Get().Idx);
		Writer.WriteMembers(Tmp, Object.Id, *Object.Built);
		WriteSkippableSlice(Out, Tmp);
		Tmp.Reset();
	}

	// Write property bag terminator
	WriteSkippableSlice(Out, TConstArrayView64<uint8>());
}

FUObjectPacket SaveUObjectPacket(const FLinkerSave& LinkerSave, FUObjectPacketReport* OutReport)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SaveUObjectPacket);

	SchemaBindPendingDataDefinedTypes();

	FLinkerPropertyBatch Properties(LinkerSave);
	FLinkerPropertyBindings Customs(Properties, GUE.Customs);
	FBatchSaver BatchSaver(Customs.Overlay, LinkerSave.ExportMap.Num());
	FUnsupportedStructCache Cache(GUE.UnsupportedStructs, Customs.Overlay, GUE.Schemas);

	for (const FObjectExport& Export : LinkerSave.ExportMap)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SaveExport);

		if (UField* Field = Cast<UField>(Export.Object))
		{
			check(!FOverridableManager::Get().GetOverriddenProperties(Export.Object));
			const UClass* Class = FindEffectiveClass(Field->GetClass());
			checkf(Class, TEXT("UStruct and UEnum are custom bound so every field class has an effective class"));
			const FBindId Id = GUEIds.Indexer.IndexBindId(IndexType(Class));
			if (UStruct* Struct = Cast<UStruct>(Field))
			{
				CacheParametricProperties(Struct);
				BatchSaver.SaveStructMeta(Id, Struct);
			}
			else
			{
				BatchSaver.SaveEnumMeta(Id, CastChecked<UEnum>(Field));
			}
			continue;
		}

		const UClass* Class = FindEffectiveClass(Export.Object->GetClass());
		if (!Class)
		{
			FBindId Id = GUEIds.Indexer.IndexBindId(IndexType(Export.Object->GetClass()));
			BatchSaver.Skip(Id, Export.Object);
			if (OutReport)
			{
				OutReport->AddPropertyLessSkip(Id);
			}
			continue;
		}
		FBindId Id = GUEIds.Indexer.IndexBindId(IndexType(Class));
		check(GUE.Schemas.FindStruct(Id));
		if (Cache.IsUnsupported(Id))
		{
			BatchSaver.Skip(Id, Export.Object);
			if (OutReport)
			{
				OutReport->AddUnsupportedStructSkip(Cache.GetUnsupportedStructs(Id), Export.Object);
			}
		}
		else if (const FOverriddenPropertySet* Overriddes = FOverridableManager::Get().GetOverriddenProperties(Export.Object))
		{
			BatchSaver.SaveObjectWithOverrides(Id, Export.Object, *Overriddes, Export.Object->GetArchetype());
		}
		else
		{
			BatchSaver.Save(Id, Export.Object, Export.Object->GetArchetype(), EObjectPayloadType::Properties);
		}
	}

	BatchSaver.SavePropertyBags();

	TRACE_CPUPROFILER_EVENT_SCOPE(BatchWrite);
	FUObjectPacket Ret = BatchSaver.Write();

	return Ret;
}

} // namespace UE::Ness
