// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessBindBatch.h"
#include "NessSpecify.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Optional.h"
#include "Ness/NessPackageBatchResolver.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/ObjectHandle.h"
#include "UObject/ObjectPtr.h"

////////////////////////////////////////////////////////////////////////////////
class FLinkerLoad;
class FLinkerSave;
class UPropertyBag;
class UScriptStruct;
struct FLazyObjectPtr;
struct FSoftObjectPath;
struct FSoftObjectPtr;
struct FWeakObjectPtr;

namespace Ness
{
class FMemberBuilder;
struct FSaveContext;
struct FStructLoadView;
} // namespace Ness
namespace Ness::UE
{

////////////////////////////////////////////////////////////////////////////////

// What the save decided the load should do with an export, a payload kind and optionally the Incomplete flag.
// Stored per export in the packet's object map section.
enum class EObjectPayloadType : uint8
{
	None		= 0,		// nothing saved, the legacy stream carries the whole export
	Properties	= 1 << 0,	// the export's property block
	Full		= 1 << 1,	// the whole object, loaded through the object override: meta types and exports with no Serialize override
	Incomplete	= 1 << 7,	// flag, the payload reaches unsupported structs, the load skips it and the legacy stream carries the whole export
};
ENUM_CLASS_FLAGS(EObjectPayloadType);

////////////////////////////////////////////////////////////////////////////////

// TDedupTable, holds values that are de-duplicated while saving, and referenced by index when loading.
template<typename T>
class TDedupTable
{
public:
	template<typename U>
	int32 FindOrAdd(U&& Value)
	{
		return Values.Emplace(Forward<U>(Value)).AsInteger();
	}

	const TSet<T>&	GetValues() const	{ return Values; }

private:
	TSet<T>			Values;
};

EPackageBatchKind GetPackageBatchKind(const FLinkerSave& Linker);

struct FPackageBatchSaveState
{
	const FLinkerSave&						Linker;
	TDedupTable<const UPropertyBag*>		PropertyBags;
};

struct FPackageBatchLoadState
{
	const IPackageBatchResolver&			Resolver;
	TArray<const UPropertyBag*>				PropertyBags;
};

class FLinkerResolver final : public IPackageBatchResolver
{
public:
	explicit FLinkerResolver(FLinkerLoad& InLinker);

	virtual EPackageBatchKind	GetBatchKind() const override;
	virtual FName				ResolveName(uint32 Index, uint32 Number) const override;
	virtual UObject*			ResolveObject(int32 Index) const override;
	virtual FSoftObjectPath		ResolveSoftObjectPath(int32 Index) const override;

private:
	FLinkerLoad&			Linker;
};

////////////////////////////////////////////////////////////////////////////////

struct FPackagePropertyBatch
{
	template<typename T> using Tag = TId<T>;

	explicit FPackagePropertyBatch(FPackageBatchSaveState& InSaveState);
	explicit FPackagePropertyBatch(FPackageBatchLoadState& InLoadState);

	static FSoleMemberSpec Spec(Tag<FLazyObjectPtr>, FDeclId Id);
	static FSoleMemberSpec Spec(Tag<FName>, FDeclId Id);
	static FSoleMemberSpec Spec(Tag<FObjectHandle>, FDeclId Id);
	static FStructSpec Spec(Tag<TObjectPtr<const UScriptStruct>>, FDeclId Id);
	static FSoleMemberSpec Spec(Tag<FWeakObjectPtr>, FDeclId Id);

	static void Load(FLazyObjectPtr& Out, FStructLoadView In);
	void Load(FName& Out, FStructLoadView In);
	void Load(FObjectHandle& Out, FStructLoadView In);
	void Load(TObjectPtr<const UScriptStruct>& Out, FStructLoadView In);
	void Load(FWeakObjectPtr& Out, FStructLoadView In);

	static void Save(FMemberBuilder& Out, const FLazyObjectPtr& In, const FSaveContext& Ctx);
	void Save(FMemberBuilder& Out, FName In, const FSaveContext&);
	void Save(FMemberBuilder& Out, const FObjectHandle& In, const FSaveContext&);
	void Save(FMemberBuilder& Out, TObjectPtr<const UScriptStruct> In, const FSaveContext&);
	void Save(FMemberBuilder& Out, const FWeakObjectPtr& In, const FSaveContext& Ctx);

protected:
	FPackageBatchSaveState*			SaveState = nullptr;
	FPackageBatchLoadState*			LoadState = nullptr;

private:
	int32					MapObject(TObjectPtr<const UObject> Object) const;
	UObject*				ResolveObject(int32 Idx) const;
	int32					MapPropertyBag(const UPropertyBag* PropertyBag);
	const UPropertyBag*		ResolvePropertyBag(int32 Idx) const;
};

// Saves the property types that reference linker tables as indices into those tables and resolves them on load
struct FSourcePropertyBatch : FPackagePropertyBatch
{
	using FPackagePropertyBatch::FPackagePropertyBatch;
	using FPackagePropertyBatch::Spec;
	using FPackagePropertyBatch::Load;
	using FPackagePropertyBatch::Save;

	static FSoleMemberSpec Spec(Tag<FSoftObjectPath>, FDeclId Id);
	static FSoleMemberSpec Spec(Tag<FSoftObjectPtr>, FDeclId Id);

	void Load(FSoftObjectPath& Out, FStructLoadView In);
	void Load(FSoftObjectPtr& Out, FStructLoadView In);

	void Save(FMemberBuilder& Out, const FSoftObjectPath& In, const FSaveContext& Ctx);
	void Save(FMemberBuilder& Out, const FSoftObjectPtr& In, const FSaveContext& Ctx);
};

struct FCookedPropertyBatch : FPackagePropertyBatch
{
	using FPackagePropertyBatch::FPackagePropertyBatch;
	using FPackagePropertyBatch::Spec;
	using FPackagePropertyBatch::Load;
	using FPackagePropertyBatch::Save;

	static FSoleMemberSpec Spec(Tag<FSoftObjectPtr>, FDeclId Id);
	static void Load(FSoftObjectPtr& Out, FStructLoadView In);
	static void Save(FMemberBuilder& Out, const FSoftObjectPtr& In, const FSaveContext& Ctx);
};

struct FSourcePropertyBindings : TCustomPropertyBindings<FSourcePropertyBatch>
{
	using TCustomPropertyBindings<FSourcePropertyBatch>::TCustomPropertyBindings;
};

struct FCookedPropertyBindings : TCustomPropertyBindings<FCookedPropertyBatch>
{
	using TCustomPropertyBindings<FCookedPropertyBatch>::TCustomPropertyBindings;
};

struct FPackagePropertyBindings
{
	template<typename StateType>
	FPackagePropertyBindings(EPackageBatchKind Kind, const FCustomBindings& Customs, StateType& State)
	{
		switch (Kind)
		{
		case EPackageBatchKind::Source:	Source.Emplace(Customs, State); break;
		case EPackageBatchKind::Cooked:	Cooked.Emplace(Customs, State); break;
		}
	}

	const FCustomBindings& GetOverlay() const { return Source ? Source->Overlay : Cooked->Overlay; }

private:
	TOptional<FSourcePropertyBindings>	Source;
	TOptional<FCookedPropertyBindings>	Cooked;
};

} // namespace Ness::UE
