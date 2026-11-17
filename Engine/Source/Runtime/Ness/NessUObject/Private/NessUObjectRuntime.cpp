// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessUObjectRuntime.h"
#include "NessBindEnum.h"
#include "NessLog.h"
#include "NessPropertyBindingFactories.h"
#include "NessUObjectDynamicIdsInternal.h"
#include "Logging/StructuredLog.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/Class.h"

namespace Ness::UE
{

struct FDefaultStruct
{
	UScriptStruct::ICppStructOps&		Ops;
	alignas(16) uint8					Instance[0];
};

static FDefaultStruct* NewDefaultStruct(UScriptStruct::ICppStructOps& Ops)
{
	check(Ops.GetAlignment() <= 16);
	uint32 Size = sizeof(FDefaultStruct) + Ops.GetSize();
	FDefaultStruct Header = {Ops};
	FDefaultStruct* Out = new (FMemory::MallocZeroed(Size)) FDefaultStruct(Header);
	Ops.Construct(Out->Instance);
	return Out;
}

inline void	DeleteDefaultStruct(uint8* Instance)
{
	FDefaultStruct* Struct = reinterpret_cast<FDefaultStruct*>(Instance - offsetof(FDefaultStruct, Instance));
	if (Struct->Ops.HasDestructor())
	{
		Struct->Ops.Destruct(Instance);
	}
	FMemory::Free(Struct);
}

static constexpr uint64			DefaultInstanceStaticMask = 1;
inline FDefaultInstance			MakeStaticInstance(const void* Static)			{ return { reinterpret_cast<uint64>(Static) | DefaultInstanceStaticMask }; }
inline FDefaultInstance			MakeDefaultInstance(FDefaultStruct* Default)	{ return { reinterpret_cast<uint64>(Default->Instance) }; }
inline uint8*					GetInstance(FDefaultInstance Instance)			{ return reinterpret_cast<uint8*>(Instance.Ptr & ~DefaultInstanceStaticMask); }
inline void						DeleteInstance(FDefaultInstance Instance)
{
	if (!(Instance.Ptr & DefaultInstanceStaticMask))
	{
		DeleteDefaultStruct(reinterpret_cast<uint8*>(Instance.Ptr));
	}
}

void FDefaultStructs::ReserveZeroes(SIZE_T Size, uint32 Alignment)
{
	Size +=  FMath::Max<int32>(0, Alignment - 16);
	Size = FMath::Max<SIZE_T>(FMath::RoundUpToPowerOfTwo64(Size), 4096);
	if (Zeroes.GetSize() < Size)
	{
		if (Zeroes.GetData())
		{
			RetiredZeroes.Add(Zeroes.GetData());
		}
		Zeroes = FMutableMemoryView(FMemory::MallocZeroed(Size, 16), Size);
	}
}

FDefaultStructs::~FDefaultStructs()
{
	for (TPair<FBindId, FDefaultInstance> Instance : Instances)
	{
		DeleteInstance(Instance.Value);
	}

	for (void* Retired : RetiredZeroes)
	{
		FMemory::Free(Retired);
	}
	FMemory::Free(Zeroes.GetData());
}

inline bool Flip(FBitReference Bit)
{
	Bit = !Bit;
	return Bit;
}

void FDefaultStructs::ReserveFlags(uint32 Idx)
{
	if (Idx >= static_cast<uint32>(Instanced.Num()))
	{
		Instanced.SetNum(FMath::RoundUpToPowerOfTwo(Idx + 1), false);
		Bound.SetNum(Instanced.Num(), false);
	}
}

void FDefaultStructs::Bind(FBindId Id, const UScriptStruct* Struct)
{
	const EStructFlags Flags = Struct->StructFlags;
	const SIZE_T Size = Struct->GetStructureSize();
	const uint32 Alignment = Struct->GetMinAlignment();
	UScriptStruct::ICppStructOps* Ops = Struct->GetCppStructOps();

	ReserveFlags(Id.Idx);
	verifyf(Flip(Bound[Id.Idx]), TEXT("'%s' already bound"), *GIds.Debug.Print(Id));

	if (const UUserDefinedStruct* UserStruct = Cast<UUserDefinedStruct>(Struct))
	{
		const void* DefaultInstance = UserStruct->GetDefaultInstance();
		check(DefaultInstance);
		if (FMemory::MemIsZero(DefaultInstance, Size))
		{
			ReserveZeroes(Size, Alignment);
		}
		else
		{
			Instanced[Id.Idx] = true;
			Instances.Emplace(Id, MakeStaticInstance(DefaultInstance));
		}
	}
	else if (!!(Flags & STRUCT_ZeroConstructor) || Ops == nullptr)
	{
		ReserveZeroes(Size, Alignment);
	}
	else
	{
		check(Ops->GetSize() == Size);
		FDefaultStruct* Default = NewDefaultStruct(*Ops);
		if (FMemory::MemIsZero(Default->Instance, Size))
		{
			DeleteDefaultStruct(Default->Instance);
			ReserveZeroes(Size, Alignment);
		}
		else
		{
			Instanced[Id.Idx] = true;
			Instances.Add(Id, MakeDefaultInstance(Default));
		}
	}
}

void FDefaultStructs::BindZeroes(FBindId Id, SIZE_T Size, uint32 Alignment)
{
	ReserveFlags(Id.Idx);
	verifyf(Flip(Bound[Id.Idx]), TEXT("'%s' already bound"), *GIds.Debug.Print(Id));
	ReserveZeroes(Size, Alignment);
}

void FDefaultStructs::BindStatic(FBindId Id, const void* Struct)
{
	ReserveFlags(Id.Idx);
	verifyf(Flip(Bound[Id.Idx]), TEXT("'%s' already bound"), *GIds.Debug.Print(Id));
	check(!Instanced[Id.Idx]);
	check(GetInstance(MakeStaticInstance(Struct)) == Struct);

	Instanced[Id.Idx] = true;
	Instances.Add(Id, MakeStaticInstance(Struct));
}

void FDefaultStructs::Drop(FBindId Id)
{
	verifyf(!Flip(Bound[Id.Idx]), TEXT("'%s' isn't bound"), *GIds.Debug.Print(Id));
	if (Instanced[Id.Idx])
	{
		Instanced[Id.Idx] = false;
		DeleteInstance(Instances.FindAndRemoveChecked(Id));
	}
}

const void* FDefaultStructs::Find(FBindId Id)
{
	if (Id.Idx < static_cast<uint32>(Bound.Num()) && Bound[Id.Idx])
	{
		return Instanced[Id.Idx] ? GetInstance(Instances.FindChecked(Id)) : Zeroes.GetData(); 
	}
	static TSet<FBindId> MissingDefaults;
	if (!MissingDefaults.Contains(Id))
	{
		UE_LOGFMT(LogNessUObject, Display, "'{Struct}' lacks default", *GIds.Debug.Print(Id));
		MissingDefaults.Add(Id);
	}
	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////

// temporary non-intrusive mapping from UEnum->FEnumId and UStruct->FBindId,
// these ids will be owned directly by UEnum and UStruct in a future integration
// Private to this file, everyone else resolves ids through IDynamicIds on FBindContext
struct FGlobalDynamicIds final : IDynamicIds
{
	void			AddEnum(const UEnum* Enum, FEnumId Id)
	{
		if (const FEnumId* OldId = Enums.Find(Enum))
		{
			EnumOwners.Remove(*OldId);
		}
		Enums.Add(Enum, Id);
		EnumOwners.Add(Id, Enum);
	}

	void			AddStruct(const UStruct* Struct, FBindId Id)
	{
		// Don't store the new id when adding a duplicated schema for a nested schema struct a in custom binding.
		// Todo: Can be cleaned up when interleaving custom binding members with schema members.
		if (!Structs.Contains(Struct))
		{
			Structs.Add(Struct, FDualStructId(Id));
			StructOwners.Add(Id, Struct);
		}
	}

	FEnumId			GetEnum(const UEnum* Enum) const				{ return Enums.FindChecked(Enum); }
	FDualStructId	GetStruct(const UStruct* Struct) const			{ return Structs.FindChecked(Struct); }

	FOptionalBindId	DropStruct(const UStruct* Struct)
	{
		FDualStructId Id(FStructId{});
		if (Structs.RemoveAndCopyValue(Struct, Id))
		{
			StructOwners.Remove(Id);
			return FBindId(Id);
		}
		return NoId;
	}

	FOptionalEnumId	DropEnum(const UEnum* Enum)
	{
		FEnumId Id;
		if (Enums.RemoveAndCopyValue(Enum, Id))
		{
			EnumOwners.Remove(Id);
			return Id;
		}
		return NoId;
	}

	FOptionalBindId	FindStruct(const UStruct* Struct) const
	{
		if (const FDualStructId* Id = Structs.Find(Struct))
		{
			return FBindId(*Id);
		}
		return NoId;
	}

	FOptionalEnumId	FindEnum(const UEnum* Enum) const
	{
		if (const FEnumId* Id = Enums.Find(Enum))
		{
			return *Id;
		}
		return NoId;
	}

	const UStruct*	FindStructOwner(FBindId Id) const				{ return StructOwners.FindRef(Id); }
	const UEnum*	FindEnumOwner(FEnumId Id) const					{ return EnumOwners.FindRef(Id); }

private:
	virtual FDualStructId	GetStruct(const void* Struct) const override { return Structs.FindChecked(static_cast<const UStruct*>(Struct)); }
	virtual FEnumId			GetEnum(const void* Enum) const override { return Enums.FindChecked(static_cast<const UEnum*>(Enum)); }

	TMap<const UEnum*, FEnumId> Enums;
	TMap<const UStruct*, FDualStructId> Structs;
	TMap<FEnumId, const UEnum*> EnumOwners;
	TMap<FBindId, const UStruct*> StructOwners;
};

static FGlobalDynamicIds GUEDynamicIds;

void			AddDynamicEnum(const UEnum* Enum, FEnumId Id) { GUEDynamicIds.AddEnum(Enum, Id); }
FOptionalEnumId	DropDynamicEnum(const UEnum* Enum) { return GUEDynamicIds.DropEnum(Enum); }
FOptionalEnumId	FindDynamicEnum(const UEnum* Enum) { return GUEDynamicIds.FindEnum(Enum); }
const UEnum*	FindDynamicEnumOwner(FEnumId Id) { return GUEDynamicIds.FindEnumOwner(Id); }
void			AddDynamicStruct(const UStruct* Struct, FBindId Id) { GUEDynamicIds.AddStruct(Struct, Id); }
FOptionalBindId	DropDynamicStruct(const UStruct* Struct) { return GUEDynamicIds.DropStruct(Struct); }
FOptionalBindId	FindDynamicStruct(const UStruct* Struct) { return GUEDynamicIds.FindStruct(Struct); }
const UStruct*	FindDynamicStructOwner(FBindId Id) { return GUEDynamicIds.FindStructOwner(Id); }

const IDynamicIds& GetUEDynamicIds() { return GUEDynamicIds; }

////////////////////////////////////////////////////////////////////////////////////////////////

FGlobals::FGlobals(const FGlobalIds& Ids)
: Enums(Ids.Debug)
, Schemas(Ids.Debug)
, Metadata(Ids.Debug)
, Customs(Ids.Debug)
, Factories(MakeUnique<FPropertyBindingFactories>())
{}

FGlobals::~FGlobals() = default;

// Keep these definitions together so the global ids outlive the global runtime bindings
FGlobalIds GIds;
FGlobals GUE(GIds);

FBindContext FDefaultRuntime::MakeBindContext(const FCustomBindings& Customs)
{
	return FBindContext{FBindings{GUE.Schemas, Customs}, GUEDynamicIds};
}

////////////////////////////////////////////////////////////////////////////////////////////////

struct FStructMetadata::FEntry
{
	bool IsValid() const
	{
		return !MemberFlags.IsEmpty();
	}

	void Reset()
	{
		MemberFlags.Empty();
		StructFlags = CPF_None;
	}

	EPropertyFlags StructFlags = CPF_None;	// Cached union of MemberFlags
	TArray<EPropertyFlags> MemberFlags;
};

FStructMetadata::FStructMetadata(FDebugIds In)
: Debug(In)
{}

FStructMetadata::~FStructMetadata() = default;

void FStructMetadata::BindMetadata(FBindId Id, TConstArrayView<EPropertyFlags> Members)
{
	if (Id.Idx >= static_cast<uint32>(Entries.Num()))
	{
		Entries.SetNum(Id.Idx + 1);
	}
	checkf(!Entries[Id.Idx].IsValid(), TEXT("'%s' metadata already bound"), *Debug.Print(Id));

	EPropertyFlags StructFlags = CPF_None;
	for (EPropertyFlags Flags : Members)
	{
		StructFlags |= Flags;
	}
	Entries[Id.Idx] = { StructFlags, TArray<EPropertyFlags>(Members) };
}

void FStructMetadata::DropMetadata(FBindId Id)
{
	checkf(Id.Idx < (uint32)Entries.Num(), TEXT("'%s' is unbound"), *Debug.Print(Id));
	Entries[Id.Idx].Reset();
}

EPropertyFlags FStructMetadata::GetStructFlags(FBindId Id) const
{
	checkf(Id.Idx < (uint32)Entries.Num(), TEXT("'%s' is unbound"), *Debug.Print(Id));
	return Entries[Id.Idx].StructFlags;
}

TConstArrayView<EPropertyFlags> FStructMetadata::GetMemberFlags(FBindId Id) const
{
	checkf(Id.Idx < (uint32)Entries.Num(), TEXT("'%s' is unbound"), *Debug.Print(Id));
	return Entries[Id.Idx].MemberFlags;
}

////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace Ness::UE
