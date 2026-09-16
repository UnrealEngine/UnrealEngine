// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBindInterface.h"
#include "NessBindContainerHelper.h"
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
		Dst.AddStruct(GUE.Members.Object, GUE.Structs.ObjectPtr, SaveStruct(&ObjectRef, GUE.Structs.ObjectPtr, Ctx));
	}

	void Load(FScriptInterface& Dst, FStructLoadView Src) const
	{
		LoadSoleStruct(&Dst.GetObjectRef(), Src);
		UObject* Object = Dst.GetObject();
		Dst.SetInterface(Object ? Object->GetInterfaceAddress(InterfaceClass) : nullptr);
	}
};

FInterfaceBindings::FInterfaceBindings()
: ScriptInterface(GUE.Names.Resolve(GUE.Structs.ScriptInterface))
, Declaration(Declare({GUE.Structs.ScriptInterface, NoId, 0, EMemberPresence::RequireAll, {GUE.Members.Object}, {FMemberSpec(GUE.Structs.ObjectPtr)}}))
{}

FInterfaceBindings::~FInterfaceBindings()
{
	for (TPair<FBindId, FRefCountedCustomBinding*>& Cached : Bindings)
	{
		delete Cached.Value;
	}
}

FBindId FInterfaceBindings::Bind(FInterfaceProperty* Property)
{
	FType Class = IndexType(Property->InterfaceClass);
	FType UniqueBindName = GUE.Names.MakeParametricType(ScriptInterface, {Class});
	FBindId BindId = GUE.Names.IndexBindId(UniqueBindName);

	if (FRefCountedCustomBinding** Cached = Bindings.Find(BindId))
	{
		++(*Cached)->RefCount;
		return BindId;
	}

	FRefCountedCustomBinding* New = new FInterfaceBinding(Property->InterfaceClass);
	GUE.Customs.BindStruct(BindId, *New, FStructDeclarationPtr(Declaration), {});
	GUE.Defaults.BindZeroes(BindId, Property->GetElementSize(), Property->GetMinAlignment());
	Bindings.Emplace(BindId, New);
	return BindId;
}

void FInterfaceBindings::Unbind(FBindId Id)
{
	FRefCountedCustomBinding*& Cached = Bindings.FindChecked(Id);
	if (--Cached->RefCount == 0)
	{
		// Todo: leak, load plans
		//delete Cached;
		GUE.Customs.DropStruct(Id);
		GUE.Defaults.Drop(Id);
		Bindings.Remove(Id);
	}
}

} // namespace UE::Ness
