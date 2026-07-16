// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseNessBindings.h"
#include "NessSpecify.h"
#include "NessSaveMember.h"
#include "NessLoadMember.h"
#include "Misc/DefinePrivateMemberPtr.h"
#include "UObject/DynamicallyTypedValue.h"
#include "PropertyReference.h"
#include "VerseFunction.h"
#include "VerseRuntimeType.h"

#if WITH_VERSE_BPVM
UE_DEFINE_PRIVATE_MEMBER_PTR(TObjectPtr<UObject>, GVerseFunctionSelfObject, FVerseFunction, SelfObject);
UE_DEFINE_PRIVATE_MEMBER_PTR(FName, GVerseFunctionName, FVerseFunction, FunctionName);
#endif

using namespace ::UE::Verse;

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////////////////////

FVerseRuntimeTypeBindingScope::FVerseRuntimeTypeBindingScope()
: Null(GUE.VerseTypenames.Null)
, Logic(GUE.VerseTypenames.Logic)
, Int64(GUE.VerseTypenames.Int64)
, Float(GUE.VerseTypenames.Float)
, Char8(GUE.VerseTypenames.Char8)
, Char32(GUE.VerseTypenames.Char32)
, Function(GUE.VerseTypenames.Function)
{
}

static FDualStructId BindDynamicType(const ::UE::FDynamicallyTypedValueType& Type)
{
	if (&Type == &::UE::FDynamicallyTypedValue::NullType())
	{
		return GUE.VerseTypenames.Null;
	}
	else
	{
		// Todo: Currently, aside from the Null type, all remaining FDynamicallyTypedValueType sub-classes
		// are FRuntimeType classes. We might need to make this cast more robust in the future.
		const ::UE::Verse::FRuntimeType& RuntimeType = static_cast<const ::UE::Verse::FRuntimeType&>(Type);

		using EKind = FRuntimeType::EKind;

		switch (RuntimeType.Kind)
		{
		case EKind::Logic:    return GUE.VerseTypenames.Logic;
		case EKind::Int64:    return GUE.VerseTypenames.Int64;
		case EKind::Float:    return GUE.VerseTypenames.Float;
		case EKind::Char8:    return GUE.VerseTypenames.Char8;
		case EKind::Char32:   return GUE.VerseTypenames.Char32;

#if !WITH_VERSE_VM
		case EKind::Function: return GUE.VerseTypenames.Function;
#endif

		default: break;
		}

		// Todo: handle parametric types here by binding on demand and using
		// a cache to avoid re-binding the same parametric type.

		checkf(false, TEXT("Unhandled Verse type kind %u"), (uint8)RuntimeType.Kind);
	}

	return FDualStructId(FStructId{});
}

////////////////////////////////////////////////////////////////////////////////////////////////

#if WITH_VERSE_BPVM
FVerseFunctionBinding::FVerseFunctionBinding(TPropertySpecifier<2>& Out)
: MemberIds{GUE.Members.Object, GUE.Members.Function}
{
	Out.SetMembers(GUE.Structs.ObjectPtr, GUE.Structs.Name);
}

void FVerseFunctionBinding::Save(FMemberBuilder& Dst, const FVerseFunction& Src, const FVerseFunction* Default, const FSaveContext& Ctx) const
{
	if (!(Src.*GVerseFunctionName).IsNone())
	{
		// Todo: There is currently an issue where the FunctionName field of FVerseFunction
		// can be either mangled or unmangled. This is because FunctionName is mutable and 
		// lazily resolved by FindFunction(). We can keep this consistent by calling IsValid
		// here so that the name we save is always mangled. However, FVerseFunction::FindFunction
		// will set the name to None when Find fails.
		//Src.IsValid();

		Dst.AddStruct(GUE.Members.Object, GUE.Structs.ObjectPtr, SaveStruct(&(Src.*GVerseFunctionSelfObject), GUE.Structs.ObjectPtr, Ctx));
		Dst.AddStruct(GUE.Members.Function, GUE.Structs.Name, SaveStruct(&(Src.*GVerseFunctionName), GUE.Structs.Name, Ctx));
	}
}

void FVerseFunctionBinding::Load(FVerseFunction& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	if (Members.HasMore())
	{
		LoadStruct(&(Dst.*GVerseFunctionSelfObject), Members.GrabStruct());
		LoadStruct(&(Dst.*GVerseFunctionName), Members.GrabStruct());
	}
	else
	{
		Dst.*GVerseFunctionSelfObject = nullptr;
		Dst.*GVerseFunctionName = NAME_None;
	}
}

bool FVerseFunctionBinding::Diff(const FVerseFunction& A, const FVerseFunction& B, const FBindContext&)
{
	return !(A == B);
}
#else // Verse VM
FVerseFunctionBinding::FVerseFunctionBinding(TPropertySpecifier<1>& Spec)
: MemberIds{GUE.Members.Value}
{
	Spec.Members[0] = SpecDynamicStruct;
}

void FVerseFunctionBinding::Save(FMemberBuilder& Dst, const FVerseFunction& Src, const FVerseFunction* Default, const FSaveContext& Ctx) const
{
	unimplemented();
}

void FVerseFunctionBinding::Load(FVerseFunction& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	unimplemented();
}

bool FVerseFunctionBinding::Diff(const FVerseFunction& A, const FVerseFunction& B, const FBindContext&)
{
	unimplemented();
	return false;
}
#endif // WITH_VERSE_BPVM

////////////////////////////////////////////////////////////////////////////////////////////////

FReferencePropertyBinding::FReferencePropertyBinding(TPropertySpecifier<1>& Spec)
: MemberIds{GUE.Members.Value}
{
	Spec.Members[0] = SpecDynamicStruct;
}

void FReferencePropertyBinding::Save(FMemberBuilder& Dst, const FReferencePropertyValue& Src, const FReferencePropertyValue* Default, const FSaveContext& Ctx) const
{
	// FReferencePropertyValue holds raw in-memory pointers that cannot be serialized.
	// A Verse coroutine should never be suspended while holding a live reference, so 
	// this value must always be cleared to null before serialization.
	check(Src.Property == nullptr);
	check(Src.PropertyAddress == nullptr);
}

void FReferencePropertyBinding::Load(FReferencePropertyValue& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	// Always initialize to null on load — we don't care about raw pointers from a previous session.
	Dst = {};
}

bool FReferencePropertyBinding::Diff(const FReferencePropertyValue& A, const FReferencePropertyValue& B, const FBindContext&)
{
	return A.Property != B.Property || A.PropertyAddress != B.PropertyAddress;
}

////////////////////////////////////////////////////////////////////////////////////////////////

FDynamicallyTypedValueBinding::FDynamicallyTypedValueBinding(TPropertySpecifier<1>& Spec)
: MemberIds{ GUE.Members.Value }
{
	Spec.Members[0] = SpecDynamicStruct;
}

void FDynamicallyTypedValueBinding::Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext& Ctx) const
{
	FDualStructId StructId = BindDynamicType(Src.GetType());
	Dst.AddStruct(MemberIds[0], StructId, SaveStruct(&Src, StructId, Ctx));
}

void FDynamicallyTypedValueBinding::Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);	
	LoadStruct(&Dst, Members.GrabStruct());
}

bool FDynamicallyTypedValueBinding::Diff(const ::UE::FDynamicallyTypedValue& A, const ::UE::FDynamicallyTypedValue& B, const FBindContext&)
{
	return !FRuntimeTypeDynamic::Get().AreIdentical(&A, &B);
}

} // namespace UE::Ness
