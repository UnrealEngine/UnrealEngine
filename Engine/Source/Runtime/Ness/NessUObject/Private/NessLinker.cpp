// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessLinker.h"
#include "Logging/StructuredLog.h"
#include "NessLoadMember.h"
#include "NessSpecify.h"
#include "NessUObjectBindings.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/LinkerLoad.h"
#include "UObject/LinkerSave.h"

namespace UE::Private::Serialization
{

COREUOBJECT_API bool IsUnsaveable(const FLinkerSave&, const UObject*);
COREUOBJECT_API UObject* ResolveResource(FLinkerLoad&, FPackageIndex);

}

namespace Ness::UE
{

FLinkerPropertyBatch::FLinkerPropertyBatch(FLinkerPropertyBatchSaveState& InSaveState)
: SaveState(&InSaveState)
{
}

FLinkerPropertyBatch::FLinkerPropertyBatch(FLinkerPropertyBatchLoadState& InLoadState)
: LoadState(&InLoadState)
{
}

FSoleMemberSpec FLinkerPropertyBatch::Spec(Tag<FName>, FDeclId Id)
{
	return {Id, GIds.Members.Id, Specify<uint64>()};
}

void FLinkerPropertyBatch::Save(FMemberBuilder& Out, FName In, const FSaveContext&)
{
	// see FLinkerSave::MapName
	int32 Index = SaveState->Linker.NameIndices.FindRef(In.GetDisplayIndex(), INDEX_NONE);
	int32 Number = In.GetNumber();
	uint64 Id;
	if (Index == INDEX_NONE)
	{
		UE_LOGFMT(LogNessUObject, Warning, "FName '{Name}' has not been harvested during save.", In);
		Id = 6666666; // temp: make these names easy to identify when looking at text output
	}
	else
	{
		Id = ((uint64(Number) << 32) | Index);
	}
	Out.Add(GIds.Members.Id, Id);
}

void FLinkerPropertyBatch::Load(FName& Out, FStructLoadView In)
{
	uint64 Id;
	LoadSole<uint64>(&Id, In);
	if (Id != 6666666) // todo: 6666666 is prototype code
	{
		int32 Index = Id & 0xFFFFFFFF;
		int32 Number = Id >> 32;
		FNameEntryId Entry = LoadState->Linker.NameMap[Index];
		FName Name = FName::CreateFromDisplayId(Entry, Number);
		Out = Name;
	}
	else
	{
		Out = FName();
	}
}

FSoleMemberSpec FLinkerPropertyBatch::Spec(Tag<FObjectHandle>, FDeclId Id)
{
	return {Id, GIds.Members.Id, Specify<int32>()};
}

int32 FLinkerPropertyBatch::MapObject(const UObject* Object) const
{
	// see FLinkerSave::MapObject
	FPackageIndex Index = SaveState->Linker.ObjectIndicesMap.FindRef(Object);
	int32 Idx = *reinterpret_cast<int32*>(&Index);
	if (Object && Index.IsNull())
	{
		if (!::UE::Private::Serialization::IsUnsaveable(SaveState->Linker, Object))
		{
			UE_LOGFMT(LogNessUObject, Warning, "UObject '{Object}' reference has not been harvested during save.", Object->GetFullName());
			Idx = 9999999; // temp: make these objects easy to identify when looking at text output
		}
	}
	return Idx;
}

UObject* FLinkerPropertyBatch::ResolveObject(int32 Idx) const
{
	Idx = (Idx == 9999999) ? 0 : Idx; // todo: 9999999 is prototype code
	const FPackageIndex PackageIdx = *reinterpret_cast<const FPackageIndex*>(&Idx);
	if (PackageIdx.IsNull())
	{
		return nullptr;
	}

	UObject* Object = PackageIdx.IsImport()
		? LoadState->Linker.ImportMap[PackageIdx.ToImport()].XObject
		: LoadState->Linker.ExportMap[PackageIdx.ToExport()].Object;
	return Object ? Object : ::UE::Private::Serialization::ResolveResource(LoadState->Linker, PackageIdx);
}

void FLinkerPropertyBatch::Save(FMemberBuilder& Out, const FObjectHandle& In, const FSaveContext&)
{
	Out.Add(GIds.Members.Id, MapObject(FObjectPtr(In).Get()));
}

void FLinkerPropertyBatch::Load(FObjectHandle& Out, FStructLoadView In)
{
	int32 Idx;
	LoadSole<int32>(&Idx, In);
	Out = ::UE::CoreUObject::Private::MakeObjectHandle(ResolveObject(Idx));
}

int32 FLinkerPropertyBatch::MapPropertyBag(const UPropertyBag* PropertyBag)
{
	return SaveState->PropertyBags.FindOrAdd(PropertyBag);
}

const UPropertyBag* FLinkerPropertyBatch::ResolvePropertyBag(int32 Idx) const
{
	const TArray<const UPropertyBag*>& PropertyBags = LoadState->PropertyBags;
	checkf(PropertyBags.IsValidIndex(Idx), TEXT("Ness PropertyBag index %d out of range (%d)."), Idx, PropertyBags.Num());
	return PropertyBags[Idx];
}

FStructSpec FLinkerPropertyBatch::Spec(Tag<TObjectPtr<const UScriptStruct>>, FDeclId Id)
{
	// Use same 'Id' member as ObjectPtr and ClassPtr for a normal export/import reference
	static const FMemberId		Names[] = { GIds.Members.Id, GIds.Members.PropertyBag };
	static const FMemberSpec	Types[] = { Specify<int32>(), Specify<int32>() };
	return { Id, NoId, 0, EMemberPresence::AllowSparse, Names, Types };
}

void FLinkerPropertyBatch::Save(FMemberBuilder& Out, TObjectPtr<const UScriptStruct> In, const FSaveContext&)
{
	if (const UPropertyBag* PropertyBag = Cast<UPropertyBag>(In.Get()))
	{
		Out.Add(GIds.Members.PropertyBag, MapPropertyBag(PropertyBag));
	}
	else
	{
		Out.Add(GIds.Members.Id, MapObject(In.Get()));
	}
}

void FLinkerPropertyBatch::Load(TObjectPtr<const UScriptStruct>& Out, FStructLoadView In)
{
	FMemberLoader It(In);
	checkSlow(It.HasMore()); // Sparse without a default struct
	const bool bPropertyBag = It.PeekName() == GIds.Members.PropertyBag;
	const int32 Index = It.GrabLeaf().AsS32();
	Out = bPropertyBag ? ResolvePropertyBag(Index) : Cast<UScriptStruct>(ResolveObject(Index));
}

FSoleMemberSpec FLinkerPropertyBatch::Spec(Tag<FWeakObjectPtr>, FDeclId Id)
{
	return Spec(Tag<FObjectHandle>{}, Id);
}

void FLinkerPropertyBatch::Save(FMemberBuilder& Out, const FWeakObjectPtr& In, const FSaveContext& Ctx)
{
	UObject* Object = In.Get(true);
	Save(Out, ::UE::CoreUObject::Private::MakeObjectHandle(Object), Ctx);
}

void FLinkerPropertyBatch::Load(FWeakObjectPtr& Out, FStructLoadView In)
{
	FObjectHandle Handle;
	Load(Handle, In);
	Out = ::UE::CoreUObject::Private::ResolveObjectHandle(Handle);
}

FSoleMemberSpec FLinkerPropertyBatch::Spec(Tag<FSoftObjectPath>, FDeclId Id)
{
	return {Id, GIds.Members.Id, Specify<int32>()};
}

void FLinkerPropertyBatch::Save(FMemberBuilder& Out, const FSoftObjectPath& In, const FSaveContext& Ctx)
{
	// We assume IsUsingSoftObjectPathTable and call GetIndexInSoftObjectPathTable without checking for
	// it, which will assert if not valid. LinkerSaves not configured to use IsUsingSoftObjectPathTable
	// are not yet supported.
	int32 Idx = SaveState->Linker.GetIndexInSoftObjectPathTable(In);
	if (Idx == INDEX_NONE)
	{
		UE_LOGFMT(LogNessUObject, Warning, "SoftObjectPath {Path} is not mapped.", In);
	}
	Out.Add(GIds.Members.Id, Idx);
}

void FLinkerPropertyBatch::Load(FSoftObjectPath& Out, FStructLoadView In)
{
	int32 Idx;
	LoadSole<int32>(&Idx, In);
	if (Idx != INDEX_NONE)
	{
		check(Idx < LoadState->Linker.SoftObjectPathList.Num());
		Out = LoadState->Linker.SoftObjectPathList[Idx];
	}
	else
	{
		Out.Reset();
	}
}

FSoleMemberSpec FLinkerPropertyBatch::Spec(Tag<FSoftObjectPtr>, FDeclId Id)
{
	return Spec(Tag<FSoftObjectPath>{}, Id);
}

void FLinkerPropertyBatch::Save(FMemberBuilder& Out, const FSoftObjectPtr& In, const FSaveContext& Ctx)
{
	return Save(Out, In.ToSoftObjectPath(), Ctx);
}

void FLinkerPropertyBatch::Load(FSoftObjectPtr& Out, FStructLoadView In)
{
	FSoftObjectPath Temp;
	Load(Temp, In);
	Out = Temp;
}

FSoleMemberSpec FLinkerPropertyBatch::Spec(Tag<FLazyObjectPtr>, FDeclId Id)
{
	return {Id, GIds.Members.Id, FMemberSpec(GIds.Structs.Guid)};
}

void FLinkerPropertyBatch::Save(FMemberBuilder& Out, const FLazyObjectPtr& In, const FSaveContext& Ctx)
{
	FBuiltStruct* Guid = SaveStruct(&In.GetUniqueID(), GIds.Structs.Guid, Ctx);
	Out.AddStruct(GIds.Members.Id, GIds.Structs.Guid, Guid);
}

void FLinkerPropertyBatch::Load(FLazyObjectPtr& Out, FStructLoadView In)
{
	Out.ResetWeakPtr();
	LoadSoleStruct(&Out.GetUniqueID(), In);
}

} // namespace Ness::UE
