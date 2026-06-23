// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Array.h"
#include "PlainPropsBind.h"
#include "PlainPropsBuild.h"
#include "PlainPropsLoad.h"
#include "PlainPropsLoadMember.h"
#include "PlainPropsSave.h"
#include "PlainPropsUObjectRuntime.h"
#include "StructUtils/PropertyBag.h"

class FArchive;
class FLinkerSave;
class FPackageOffsetTable;
class FText;
class UClass;
class UStruct;
struct FOverriddenPropertySet;

namespace PlainProps::UE
{

class FSensitiveName;
class FUObjectPacket;

////////////////////////////////////////////////////////////////////////////////
inline constexpr uint32 Magics[] = {
	0xFEEDF00D, // [0] Header + stable names
	0xABCD1234, // [1] Schemas
	0xDADADAAA, // [2] Objects
	0x99887766, // [3] Per-object slice marker
	0xF0F1F2F3, // [4] Object map
	0xDEFA17DE, // [5] Default instances
	0xBA6BA6BA  // [6] Property bags
};



////////////////////////////////////////////////////////////////////////////////
FUObjectPacket	CreateUObjectPacket(const FLinkerSave& LinkerSave, TArray<FText>* OutTexts=nullptr);
void			WriteUObjectPacket(FArchive&, const FUObjectPacket&);
void			WriteUObjectPacket(FLinkerSave&, const FUObjectPacket&);
int64			FindUObjectPacket(const FLinkerLoad&);
FUObjectPacket	ReadUObjectPacket(const FLinkerSave&);
FUObjectPacket	ReadUObjectPacket(FArchive&, const FPackageOffsetTable* =nullptr);
FUObjectPacket	ReadUObjectPacket(FLinkerLoad&, int64 Pos=-1);



////////////////////////////////////////////////////////////////////////////////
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

private:
					FUObjectPacket(const FUObjectPacket&) = delete;
					FUObjectPacket& operator = (const FUObjectPacket&) = delete;
	FBufferType		Data;
};



////////////////////////////////////////////////////////////////////////////////
template<typename Binding>
struct TInstancedStructTypeHandleBinding : ICustomBinding
{
	FMemberId	ExportMember;
	FMemberId	IndexMember;

	bool				bBound = false;
	FCustomBindings&	Customs;	

	TInstancedStructTypeHandleBinding(FCustomBindings& InCustoms)
		: ExportMember(GUE.Names.NameMember(FName("Export")))
		, IndexMember(GUE.Names.NameMember(FName("Index")))
		, bBound(false)
		, Customs(InCustoms)
	{
		// Memory batch can bind as regular ObjectPtr so avoid binding if already bound
		if (!Customs.FindStruct(GUE.Structs.InstancedStructTypeHandle))
		{
			Customs.BindStruct(GUE.Structs.InstancedStructTypeHandle, *this, Declare(), {});
			bBound = true;
		}
	}

	~TInstancedStructTypeHandleBinding()
	{
		if (bBound)
		{
			Customs.DropStruct(GUE.Structs.InstancedStructTypeHandle);
			bBound = false;
		}
	}

	FStructDeclarationPtr Declare() const
	{
		const FMemberId		Names[] = { ExportMember, IndexMember };
		const FMemberSpec	Specs[] = { FMemberSpec(GUE.Structs.ObjectPtr), Specify<int32>() };
		return PlainProps::Declare({ LowerCast(FBindId(GUE.Structs.InstancedStructTypeHandle)), NoId, 0, EMemberPresence::AllowSparse, Names, Specs });
	}

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline, const FSaveContext& Ctx) override
	{
		const UScriptStruct* Struct = *static_cast<const UScriptStruct* const*>(Src);
		static_cast<Binding*>(this)->Save(Dst, Struct, Ctx);
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod) const override
	{
		const UScriptStruct*& Out = *static_cast<const UScriptStruct**>(Dst);
		static_cast<const Binding*>(this)->Load(Out, Src);
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override
	{
		return *static_cast<const UScriptStruct* const*>(A) != *static_cast<const UScriptStruct* const*>(B);
	}
};

struct FInstancedStructTypeHandleSaveBinding final : public TInstancedStructTypeHandleBinding<FInstancedStructTypeHandleSaveBinding>
{
	FInstancedStructTypeHandleSaveBinding(FCustomBindings& InCustoms)
		: TInstancedStructTypeHandleBinding(InCustoms)
	{
	}

	void Save(FMemberBuilder& Dst, const UScriptStruct* Src, const FSaveContext& Ctx);
	void Load(const UScriptStruct*& Dst, FStructLoadView Src) const { unimplemented(); }

	struct FSavedPropertyBag
	{
		const UPropertyBag*	Bag;
		FBuiltStruct*		Built;
	};
	TArray<FSavedPropertyBag> PropertyBags;
};

struct FInstancedStructTypeHandleLoadBinding final : public TInstancedStructTypeHandleBinding<FInstancedStructTypeHandleLoadBinding>
{
	FInstancedStructTypeHandleLoadBinding(FCustomBindings& InCustoms)
		: TInstancedStructTypeHandleBinding(InCustoms)
	{
	}

	void Save(FMemberBuilder& Dst, const UScriptStruct* Src, const FSaveContext& Ctx) { unimplemented(); }
	void Load(const UScriptStruct*& Dst, FStructLoadView Src) const;

	TArray<const UPropertyBag*> PropertyBags;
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
	TArray64<uint8>	Write(TArray<FStructId>* OutRuntimeIds = nullptr) const;

private:
	struct FSavedObject;
	struct FSavedDefault;

	FBuiltStruct* SaveImpl(FBindId Id, const UStruct* Class, const UObject* Object, const UStruct* ArchClass, const UObject* Arch);
	void WriteStableNames(TArray64<uint8>& Out, TConstArrayView<FNameId> UsedNames) const;

	FInstancedStructTypeHandleSaveBinding		InstancedStructTypeHandleBinding;
	TArray<FSavedObject>						SavedObjects;
	TArray<uint32>								ObjectMap;
	TArray<FSavedDefault>						SavedDefaults;
	mutable FScratchAllocator					Scratch;
	FSaveContext								FlatCtx;
	FSaveContext								DeltaCtx;
};



////////////////////////////////////////////////////////////////////////////////
class FBatchLoader
{
public:
	static inline int32 NumMetaBound = 0;
	static inline int32 NumLoaded = 0;
	static inline int32 NumPropertyBags = 0;
	static inline int32 NumPlansUpdated = 0;

	FBatchLoader(FCustomBindings& InCustoms, FMemoryView Data, TPair<FSensitiveName, FSensitiveName> RemapNames);
	~FBatchLoader();
	void Load(UObject* Dst, int32 ObjectIndex);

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
	void ReadStableNames(FByteReader& It);

	FInstancedStructTypeHandleLoadBinding			InstancedStructTypeHandleBinding;
	const FCustomBindings&							Customs;
	const FSchemaBatch*								TranslatedSchemas = nullptr;
	TArray<FSensitiveName>							Names;
	TArray<FStructId>								LoadStructIds;
	TArray<FStructView>								Objects;
	TConstArrayView<uint32>							ObjectMap;
	TMap<int32, FStructView>						DefaultInstanceViews;
	FLoadBatchPtr									Plans;
};

} // namespace PlainProps::UE
