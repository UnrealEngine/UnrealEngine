// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBindInterface.h"
#include "NessBindContainerHelper.h"
#include "NessPropertyBindingFactories.h"
#include "NessUObjectBindingsInternal.h"
#include "UObject/UnrealType.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////////////////////

struct FInterfaceBinding final : FRefCountedCustomBinding
{
	explicit FInterfaceBinding(UClass* Class) : InterfaceClass(Class) {}

	const TObjectPtr<UClass> InterfaceClass;

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		const void* Default = Base.Get();
		if (!Default || DiffCustom(Src, Default, Ctx))
		{
			Save(Dst, *static_cast<const FScriptInterface*>(Src), Ctx);
		}
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		check(Method == ECustomLoadMethod::Assign);
		Load(*static_cast<FScriptInterface*>(Dst), Src);
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override
	{
		return *static_cast<const FScriptInterface*>(A) != *static_cast<const FScriptInterface*>(B);
	}

	void Save(FMemberBuilder& Dst, const FScriptInterface& Src, const FSaveContext& Ctx) const
	{
		const TObjectPtr<UObject>& ObjectRef = const_cast<FScriptInterface&>(Src).GetObjectRef();
		Dst.AddStruct(GUEIds.Members.Object, GUEIds.Structs.ObjectPtr, SaveStruct(&ObjectRef, GUEIds.Structs.ObjectPtr, Ctx));
	}

	void Load(FScriptInterface& Dst, FStructLoadView Src) const
	{
		LoadSoleStruct(&Dst.GetObjectRef(), Src);
		UObject* Object = Dst.GetObject();
		Dst.SetInterface(Object ? Object->GetInterfaceAddress(InterfaceClass) : nullptr);
	}
};

FInterfaceBindings::FInterfaceBindings()
: ScriptInterface(GUEIds.Indexer.Resolve(GUEIds.Structs.ScriptInterface))
, Declaration(Declare({GUEIds.Structs.ScriptInterface, NoId, 0, EMemberPresence::RequireAll, {GUEIds.Members.Object}, {FMemberSpec(GUEIds.Structs.ObjectPtr)}}))
{}

FInterfaceBindings::~FInterfaceBindings() = default;

FBindId FInterfaceBindings::Bind(FInterfaceProperty* Property)
{
	FType Class = IndexType(Property->InterfaceClass);
	FType UniqueBindName = GUEIds.Indexer.MakeParametricType(ScriptInterface, {Class});
	FBindId BindId = GUEIds.Indexer.IndexBindId(UniqueBindName);

	if (TUniquePtr<FRefCountedCustomBinding>* Cached = Bindings.Find(BindId))
	{
		++(*Cached)->RefCount;
		return BindId;
	}

	FRefCountedCustomBinding* New = new FInterfaceBinding(Property->InterfaceClass);
	GUE.Customs.BindStruct(BindId, *New, FStructDeclarationPtr(Declaration), {});
	GUE.Defaults.BindZeroes(BindId, Property->GetElementSize(), Property->GetMinAlignment());
	Bindings.Emplace(BindId, TUniquePtr<FRefCountedCustomBinding>(New));
	return BindId;
}

void FInterfaceBindings::Unbind(FBindId Id)
{
	TUniquePtr<FRefCountedCustomBinding>& Cached = Bindings.FindChecked(Id);
	if (--Cached->RefCount == 0)
	{
		GUE.Customs.DropStruct(Id);
		GUE.Defaults.Drop(Id);
		GUE.Factories->ExpiredBindings.Push(MoveTemp(Cached));
		Bindings.Remove(Id);
	}
}

} // namespace UE::Ness
