// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBind.h"
#include "NessUObjectRuntime.h"
#include "RigVMCore/RigVMPropertyBag.h"

namespace UE::Ness::RigVM
{

// Custom binding for FRigVMPropertyBag that delegates all serialization to its
// FInstancedPropertyBag super, then rebuilds the transient linked-property cache
// via Refresh() once the persistent state has loaded. FRigVMPropertyBag adds no
// persistent members of its own, so the super carries the entire payload.
struct FRigVMPropertyBagBinding : ICustomBinding
{
	FStructDeclarationPtr Declare(FBindId Id)
	{
		return UE::Ness::Declare(FStructSpec{ LowerCast(Id), GUEIds.Structs.InstancedPropertyBag, 0, EMemberPresence::AllowSparse, TConstArrayView<FMemberId>{}, TConstArrayView<FMemberSpec>{} });
	}

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		SaveSuperDelta(Dst, Src, Base.Super(), GUEIds.Structs.InstancedPropertyBag, Ctx);
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		FMemberLoader Members(Src);
		TryLoadSuper(Dst, Members);
		check(!Members.HasMore());
		static_cast<FRigVMPropertyBag*>(Dst)->Refresh();
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext& Ctx) const override
	{
		return DiffStructs(A, B, GUEIds.Structs.InstancedPropertyBag, Ctx);
	}
};

} // namespace UE::Ness::RigVM

////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Ness
{

enum class EBindMode : uint8;

void CustomBindRigVMTypes(EBindMode Mode)
{
	using namespace RigVM;

	// todo: can't use TScopedStructBinding yet, it requires at least one member
	// todo: ownership / memory leak
	const FBindId Id = GetStructId<FDefaultRuntime::Ids, FRigVMPropertyBag>();
	FRigVMPropertyBagBinding* Leak = new FRigVMPropertyBagBinding();
	FDefaultRuntime::GetCustoms().BindStruct(Id, *Leak, Leak->Declare(Id), {});
}

} // namespace UE::Ness

