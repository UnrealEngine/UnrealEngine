// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBind.h"
#include "NessBindBatch.h"
#include "NessUObjectBindingsInternal.h"
#include "NessUObjectRuntime.h"
#include "UObject/LazyObjectPtr.h"
#include "UObject/LinkerSave.h"
#include "UObject/ObjectHandle.h"

////////////////////////////////////////////////////////////////////////////////
class FLinkerLoad;
class FLinkerSave;
struct FLazyObjectPtr;
struct FSoftObjectPath;
struct FSoftObjectPtr;
struct FWeakObjectPtr;

namespace UE::Ness
{

class FMemberBuilder;
struct FDeclId;
struct FSaveContext;
struct FSoleMemberSpec;
struct FStructLoadView;

////////////////////////////////////////////////////////////////////////////////
struct FLinkerPropertyBatch
{
	explicit FLinkerPropertyBatch() = default;
	explicit FLinkerPropertyBatch(const FLinkerSave& InLinkerSave);
	explicit FLinkerPropertyBatch(FLinkerLoad& InLinkerLoad);

	static FSoleMemberSpec Spec(FLazyObjectPtr*, FDeclId Id);	
	static FSoleMemberSpec Spec(FName*, FDeclId Id);
	static FSoleMemberSpec Spec(FObjectHandle*, FDeclId Id);
	static FSoleMemberSpec Spec(FSoftObjectPath*, FDeclId Id);
	static FSoleMemberSpec Spec(FSoftObjectPtr*, FDeclId Id);
	static FSoleMemberSpec Spec(FWeakObjectPtr*, FDeclId Id);

	static void Load(FLazyObjectPtr& Out, FStructLoadView In);
	void Load(FName& Out, FStructLoadView In);
	void Load(FObjectHandle& Out, FStructLoadView In);
	void Load(FSoftObjectPath& Out, FStructLoadView In);
	void Load(FSoftObjectPtr& Out, FStructLoadView In);
	void Load(FWeakObjectPtr& Out, FStructLoadView In);

	static void Save(FMemberBuilder& Out, const FLazyObjectPtr& In, const FSaveContext& Ctx);
	void Save(FMemberBuilder& Out, FName In, const FSaveContext&);
	void Save(FMemberBuilder& Out, const FObjectHandle& In, const FSaveContext&);
	void Save(FMemberBuilder& Out, const FSoftObjectPath& In, const FSaveContext& Ctx);
	void Save(FMemberBuilder& Out, const FSoftObjectPtr& In, const FSaveContext& Ctx);
	void Save(FMemberBuilder& Out, const FWeakObjectPtr& In, const FSaveContext& Ctx);

private:
	int32		MapObject(const UObject* Object) const;
	UObject*	ResolveObject(int32 Idx) const;

	union
	{
		const FLinkerSave* LinkerSave = nullptr;
		FLinkerLoad* LinkerLoad;
		const FLinker* Linker;
	};
};

struct FLinkerPropertyBindings
	: public TCustomPropertyBindings<FLinkerPropertyBatch>
{
	FLinkerPropertyBindings(FLinkerPropertyBatch& Batch, const FCustomBindings& Underlay)
	: TCustomPropertyBindings<FLinkerPropertyBatch>(Batch, Underlay)
	, SoftObjectPath(Batch)
	{
		Bind(GUEIds.Structs.SoftObjectPath, SoftObjectPath);
	}
	
	TCustomPropertyBinding<FSoftObjectPath, FLinkerPropertyBatch> SoftObjectPath;
};

} // namespace UE::Ness
