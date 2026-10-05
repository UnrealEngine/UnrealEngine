// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessUObjectMetaBindingsInternal.h"
#include "NessInternalPrivateMemberPtr.h"
#include "NessPropertyBindingFactories.h"
#include "NessUObjectBindingsInternal.h"
#include "Misc/DefinePrivateMemberPtr.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/FieldPathProperty.h"
#include "UObject/ObjectPtr.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#include "StructUtils/UserDefinedStructEditorUtils.h"
#endif

// Temp hacks. Long-term either add FProperty getters for ctor/dtor/hash function pointers 
// and delegate APIs for non-intrusive serialization or integrate UE::Ness into Core/CoreUObject

UE_DEFINE_PRIVATE_MEMBER_PTR(TObjectPtr<UStruct>, GSuperStruct, UStruct, SuperStruct);

PRAGMA_DISABLE_DEPRECATION_WARNINGS
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(UClass_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(UClass, ClassDefaultObject, TObjectPtr<UObject>);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

#if WITH_METADATA
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(FField_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(FField,	MetaDataMap,					(TMap<FName, FString>*));
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()
#endif

NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(FProperty_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(FProperty, ElementSize,					int32);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FProperty, BlueprintReplicationCondition,	TEnumAsByte<ELifetimeCondition>);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FProperty, Offset_Internal,				int32);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(FBoolProperty_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(FBoolProperty, FieldSize,	uint8);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FBoolProperty, ByteOffset,	uint8);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FBoolProperty, ByteMask,	uint8);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FBoolProperty, FieldMask,	uint8);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(FEnumProperty_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(FEnumProperty, UnderlyingProp, FNumericProperty*);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FEnumProperty, Enum, TObjectPtr<UEnum>);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(FVerseFunctionProperty_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(FVerseFunctionProperty, SignatureFunction, TObjectPtr<UFunction>);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(FVerseClassProperty_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(FVerseClassProperty, bRequiresConcrete, bool);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FVerseClassProperty, bRequiresCastable, bool);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(UUserDefinedStruct_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(UUserDefinedStruct, DefaultStructInstance, FUserStructOnScopeIgnoreDefaults);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

PRAGMA_ENABLE_DEPRECATION_WARNINGS

namespace UE::Private::Serialization
{
COREUOBJECT_API void HashObject(UObjectBase* Object);
COREUOBJECT_API void UnhashObject(UObjectBase* Object);
} // namespace UE::Private::Serialization

////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Ness
{

static constexpr uint64 ParametricMask = CASTCLASS_FEnumProperty |
	CASTCLASS_FArrayProperty | CASTCLASS_FSetProperty | CASTCLASS_FMapProperty  | CASTCLASS_FOptionalProperty;

static FDualStructId GetPrimitivePropertyBindId(const FField* Property)
{
	const uint32 Index = static_cast<uint32>(FMath::CountTrailingZeros64(Property->GetClass()->GetId()));
	checkf(FPlatformMath::CountBits64(Property->GetClass()->GetId()) == 1, TEXT("'%s' (Id=%llx) is invalid"),
		*Property->GetFullName(), Property->GetClass()->GetId());
	checkf(GUE.Properties.PrimitiveIds[Index], TEXT("'%s' (Index=%u) is unbound"), *Property->GetFullName(), Index);
	return FDualStructId(GUE.Properties.PrimitiveIds[Index].Get());
}

static FInnerPropertyId MakeInnerProperty(const FField* Property)
{
	return { Property->GetClass()->GetFName(), GetPrimitivePropertyBindId(Property) };
}

static FInnerPropertyId MakeInnerProperty(const FField* Property, FDualStructId Id)
{
	return { Property->GetClass()->GetFName(), Id };
}

static FDualStructId MakeParametricId(FDualStructId Id, TConstArrayView<FInnerPropertyId> Inners)
{
	FType Type = GUE.Names.Resolve(Id);
	TArray<FType, TInlineAllocator<2>> Params;
	for (const FInnerPropertyId& Inner : Inners)
	{
		Params.Add(GUE.Names.Resolve(Inner.Id));
	}
	return FDualStructId(GUE.Names.IndexStruct(GUE.Names.MakeParametricType(Type, Params)));
}

static FInnerPropertyId MakeInnerProperty(FType InnerType)
{
	const FConcreteTypenameId ConcreteName = InnerType.Name.IsParametric()
		? GUE.Names.Resolve(InnerType.Name.AsParametric()).Name.Get()
		: InnerType.Name.AsConcrete();

	return { GUE.Names.ResolveName(ConcreteName.Id).ToName(), FDualStructId(GUE.Names.IndexStruct(InnerType)) };
}

////////////////////////////////////////////////////////////////////////////////////////////////

FPropertyBinding::FPropertyBinding(TPropertySpecifier<NumMembers>& Spec)
	: PropertyFlagsId(GetEnumId<Ids, EPropertyFlags>())
	, LifetimeConditionId(Ids::IndexEnum(GUE.Scopes.CoreUObject, "ELifetimeCondition")) // too early for GUE.DynamicIds.GetEnum
#if WITH_METADATA
	, MetaDataMapSerializer(Spec, MakeArrayView(&MemberIds[M::MetaDataMap], 1))
#endif
{
	// All FFields are FProperties so we can fold all FField members here for simplicity and efficiency
	Spec.Members[M::NamePrivate] = GUE.Structs.Name;
	Spec.Members[M::ArrayDim] = Specify<int32>();
	Spec.Members[M::ElementSize] = Specify<int32>();
	Spec.Members[M::PropertyFlags] = Specify<EPropertyFlags>(PropertyFlagsId);
	Spec.Members[M::RepIndex] = Specify<uint16>();
	// Todo: Cleanup TEnumAsByte reflection, for now specify/save/load the same enum8 type as the schema version, see FPropertyBinder::BindByte
	Spec.Members[M::BlueprintReplicationCondition] = FMemberSpec(ELeafType::Enum, ELeafWidth::B8, LifetimeConditionId);
#if WITH_METADATA
	Spec.Members[M::MetaDataMap] = MetaDataMapSerializer.SpecMember();
#endif
}

void FPropertyBinding::Save(FMemberBuilder& Dst, const FProperty& Src, const FProperty*, const FSaveContext& Ctx) const
{
	using namespace FProperty_Private;
	Dst.AddStruct(MemberIds[M::NamePrivate], GUE.Structs.Name, SaveStruct(&Src.NamePrivate, GUE.Structs.Name, Ctx));
	// Todo: Implement member-wise delta-serialization, depends on new SaveMemberDelta api
	Dst.Add(MemberIds[M::ArrayDim], Src.ArrayDim);
	Dst.Add(MemberIds[M::ElementSize], Src.*_ElementSize);
	EPropertyFlags SaveFlags = Src.PropertyFlags & ~CPF_ComputedFlags;
	Dst.AddEnum(MemberIds[M::PropertyFlags], PropertyFlagsId, SaveFlags);
	Dst.Add(MemberIds[M::RepIndex], Src.RepIndex);
	Dst.AddEnum<uint8>(MemberIds[M::BlueprintReplicationCondition], LifetimeConditionId, (Src.*_BlueprintReplicationCondition).GetIntValue());
#if WITH_METADATA
	using namespace FField_Private;
	if (const TMap<FName, FString>* MetaDataMap = Src.*_MetaDataMap; MetaDataMap && MetaDataMap->Num())
	{
		Dst.Add(MemberIds[M::MetaDataMap], MetaDataMapSerializer.SaveMember(*MetaDataMap, Ctx));
	}
#endif
}

void FPropertyBinding::Load(FProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	using namespace FProperty_Private;
	FMemberLoader Members(Src);
	LoadStruct(&Dst.NamePrivate, Members.GrabStruct());
	Dst.ArrayDim = Members.GrabLeaf().As<int32>();
	Dst.*_ElementSize = Members.GrabLeaf().As<int32>();
	EPropertyFlags LoadFlags = Members.GrabLeaf().As<EPropertyFlags>();
	Dst.PropertyFlags = (LoadFlags & ~CPF_ComputedFlags) | (Dst.PropertyFlags & CPF_ComputedFlags);
	Dst.RepIndex = Members.GrabLeaf().As<uint16>();
	Dst.*_BlueprintReplicationCondition = TEnumAsByte<ELifetimeCondition>(Members.GrabLeaf().AsUnderlyingValue<uint8>());
#if WITH_METADATA
	using namespace FField_Private;
	if (Members.HasMore() && Members.PeekName() == MemberIds[M::MetaDataMap])
	{
		TMap<FName, FString>*& MetaDataMap = Dst.*_MetaDataMap;
		if (!MetaDataMap)
		{
			MetaDataMap = new TMap<FName, FString>();
		}
		MetaDataMapSerializer.LoadMember(*MetaDataMap, Members);
	}
#endif
	Dst.*_Offset_Internal = 0;
	Dst.DestructorLinkNext = nullptr;
	check(!Members.HasMore());
}

FBoolPropertyBinding::FBoolPropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.Property;
	Spec.Members[M::FieldSize] = Specify<uint8>();
	Spec.Members[M::ByteOffset] = Specify<uint8>();
	Spec.Members[M::ByteMask] = Specify<uint8>();
	Spec.Members[M::FieldMask] = Specify<uint8>();
}

void FBoolPropertyBinding::Save(FMemberBuilder& Dst, const FBoolProperty& Src, const FBoolProperty* Default, const FSaveContext& Ctx) const
{
	using namespace FBoolProperty_Private;
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Properties.Property, Ctx);
	Dst.Add(MemberIds[M::FieldSize], Src.*_FieldSize);
	Dst.Add(MemberIds[M::ByteOffset], Src.*_ByteOffset);
	Dst.Add(MemberIds[M::ByteMask], Src.*_ByteMask);
	Dst.Add(MemberIds[M::FieldMask], Src.*_FieldMask);
}

void FBoolPropertyBinding::Load(FBoolProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	using namespace FBoolProperty_Private;
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	Dst.*_FieldSize = Members.GrabLeaf().As<uint8>();
	Dst.*_ByteOffset = Members.GrabLeaf().As<uint8>();
	Dst.*_ByteMask = Members.GrabLeaf().As<uint8>();
	Dst.*_FieldMask = Members.GrabLeaf().As<uint8>();
	check(!Members.HasMore());
}

FStructPropertyBinding::FStructPropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.Property;
	Spec.Members[M::Struct] = GUE.Structs.ObjectPtr;
}

void FStructPropertyBinding::Save(FMemberBuilder& Dst, const FStructProperty& Src, const FStructProperty* Default, const FSaveContext& Ctx) const
{
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Properties.Property, Ctx);
	Dst.AddStruct(MemberIds[M::Struct], GUE.Structs.ObjectPtr, SaveStruct(&Src.Struct, GUE.Structs.ObjectPtr, Ctx));
}

void FStructPropertyBinding::Load(FStructProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	LoadStruct(&Dst.Struct, Members.GrabStruct());
	check(!Members.HasMore());
}

FClassPropertyBinding::FClassPropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.ObjectPropertyBase;
	Spec.Members[M::MetaClass] = GUE.Structs.ObjectPtr;
}

void FClassPropertyBinding::Save(FMemberBuilder& Dst, const FClassProperty& Src, const FClassProperty* Default, const FSaveContext& Ctx) const
{
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Properties.ObjectPropertyBase, Ctx);
	Dst.AddStruct(MemberIds[M::MetaClass], GUE.Structs.ObjectPtr, SaveStruct(&Src.MetaClass, GUE.Structs.ObjectPtr, Ctx));
}

void FClassPropertyBinding::Load(FClassProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	LoadStruct(&Dst.MetaClass, Members.GrabStruct());
	// Todo: AddReferencingProperty requires private header "UObject/LinkerPlaceholderClass.h"
	// #if USE_CIRCULAR_DEPENDENCY_LOAD_DEFERRING
	// 	if (ULinkerPlaceholderClass* PlaceholderClass = Cast<ULinkerPlaceholderClass>(Dst.MetaClass))
	// 	{
	// 		PlaceholderClass->AddReferencingProperty(&Dst);
	// 	}
	// #endif
	check(!Members.HasMore());
}

FInterfacePropertyBinding::FInterfacePropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.Property;
	Spec.Members[M::InterfaceClass] = GUE.Structs.ObjectPtr;
}

void FInterfacePropertyBinding::Save(FMemberBuilder& Dst, const FInterfaceProperty& Src, const FInterfaceProperty* Default, const FSaveContext& Ctx) const
{
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Properties.Property, Ctx);
	Dst.AddStruct(MemberIds[M::InterfaceClass], GUE.Structs.ObjectPtr, SaveStruct(&Src.InterfaceClass, GUE.Structs.ObjectPtr, Ctx));
}

void FInterfacePropertyBinding::Load(FInterfaceProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	LoadStruct(&Dst.InterfaceClass, Members.GrabStruct());
	check(!Members.HasMore());
}

FObjectPropertyBaseBinding::FObjectPropertyBaseBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.Property;
	Spec.Members[M::PropertyClass] = GUE.Structs.ObjectPtr;
}

void FObjectPropertyBaseBinding::Save(FMemberBuilder& Dst, const FObjectPropertyBase& Src, const FObjectPropertyBase* Default, const FSaveContext& Ctx) const
{
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Properties.Property, Ctx);
	Dst.AddStruct(MemberIds[M::PropertyClass], GUE.Structs.ObjectPtr, SaveStruct(&Src.PropertyClass, GUE.Structs.ObjectPtr, Ctx));
}

void FObjectPropertyBaseBinding::Load(FObjectPropertyBase& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	LoadStruct(&Dst.PropertyClass, Members.GrabStruct());
	check(!Members.HasMore());
}

FSoftClassPropertyBinding::FSoftClassPropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.SoftObjectProperty;
	Spec.Members[M::MetaClass] = GUE.Structs.ObjectPtr;
}

void FSoftClassPropertyBinding::Save(FMemberBuilder& Dst, const FSoftClassProperty& Src, const FSoftClassProperty* Default, const FSaveContext& Ctx) const
{
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Properties.SoftObjectProperty, Ctx);
	Dst.AddStruct(MemberIds[M::MetaClass], GUE.Structs.ObjectPtr, SaveStruct(&Src.MetaClass, GUE.Structs.ObjectPtr, Ctx));
}

void FSoftClassPropertyBinding::Load(FSoftClassProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	LoadStruct(&Dst.MetaClass, Members.GrabStruct());
	check(!Members.HasMore());
}

FFieldPathPropertyBinding::FFieldPathPropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.Property;
	Spec.Members[M::PropertyClass] = GUE.Structs.Name;
}

void FFieldPathPropertyBinding::Save(FMemberBuilder& Dst, const FFieldPathProperty& Src, const FFieldPathProperty*, const FSaveContext& Ctx) const
{
	SaveSuper(Dst, &Src, GUE.Properties.Property, Ctx);
	FName ClassName = Src.PropertyClass ? Src.PropertyClass->GetFName() : FName();
	Dst.AddStruct(MemberIds[M::PropertyClass], GUE.Structs.Name, SaveStruct(&ClassName, GUE.Structs.Name, Ctx));
}

void FFieldPathPropertyBinding::Load(FFieldPathProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	FName ClassName;
	LoadStruct(&ClassName, Members.GrabStruct());
	Dst.PropertyClass = ClassName.IsNone() ? nullptr : FFieldClass::GetNameToFieldClassMap().FindRef(ClassName);
	check(!Members.HasMore());
}

FDelegatePropertyBinding::FDelegatePropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.Property;
	Spec.Members[M::SignatureFunction] = GUE.Structs.ObjectPtr;
}

void FDelegatePropertyBinding::Save(FMemberBuilder& Dst, const FDelegateProperty& Src, const FDelegateProperty*, const FSaveContext& Ctx) const
{
	SaveSuper(Dst, &Src, GUE.Properties.Property, Ctx);
	Dst.AddStruct(MemberIds[M::SignatureFunction], GUE.Structs.ObjectPtr, SaveStruct(&Src.SignatureFunction, GUE.Structs.ObjectPtr, Ctx));
}

void FDelegatePropertyBinding::Load(FDelegateProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	LoadStruct(&Dst.SignatureFunction, Members.GrabStruct());
	check(!Members.HasMore());
}

FMulticastDelegatePropertyBinding::FMulticastDelegatePropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.Property;
	Spec.Members[M::SignatureFunction] = GUE.Structs.ObjectPtr;
}

void FMulticastDelegatePropertyBinding::Save(FMemberBuilder& Dst, const FMulticastDelegateProperty& Src, const FMulticastDelegateProperty*, const FSaveContext& Ctx) const
{
	SaveSuper(Dst, &Src, GUE.Properties.Property, Ctx);
	Dst.AddStruct(MemberIds[M::SignatureFunction], GUE.Structs.ObjectPtr, SaveStruct(&Src.SignatureFunction, GUE.Structs.ObjectPtr, Ctx));
}

void FMulticastDelegatePropertyBinding::Load(FMulticastDelegateProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	LoadStruct(&Dst.SignatureFunction, Members.GrabStruct());
	check(!Members.HasMore());
}

FVerseStringPropertyBinding::FVerseStringPropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.Property;
	Spec.Members[M::InnerClass] = GUE.Structs.Name;
	Spec.Members[M::Inner] = SpecDynamicStruct; // Todo: Make FVerseStringPropertyBinding parametric too?
}

void FVerseStringPropertyBinding::Save(FMemberBuilder& Dst, const FVerseStringProperty& Src, const FVerseStringProperty* Default, const FSaveContext& Ctx) const
{
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Properties.Property, Ctx);
	const FName InnerClass = Src.Inner->GetClass()->GetFName();
	Dst.AddStruct(MemberIds[M::InnerClass], GUE.Structs.Name, SaveStruct(&InnerClass, GUE.Structs.Name, Ctx));
	const FDualStructId InnerId = GUE.Factories->Fields.Get(Src.Inner);
	Dst.AddStruct(MemberIds[M::Inner], InnerId, SaveStruct(Src.Inner, InnerId, Ctx));
}

void FVerseStringPropertyBinding::Load(FVerseStringProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	check(Method == ECustomLoadMethod::Assign);
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);

	FName InnerClass;
	LoadStruct(&InnerClass, Members.GrabStruct());
	check(!Dst.Inner);
	Dst.Inner = CastField<FProperty>(FField::Construct(InnerClass, &Dst, FName()));
	LoadStruct(Dst.Inner, Members.GrabStruct());
	check(!Members.HasMore());
}

FVerseFunctionPropertyBinding::FVerseFunctionPropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.Property;
	Spec.Members[M::SignatureFunction] = GUE.Structs.ObjectPtr;
}

void FVerseFunctionPropertyBinding::Save(FMemberBuilder& Dst, const FVerseFunctionProperty& Src, const FVerseFunctionProperty*, const FSaveContext& Ctx) const
{
	using namespace FVerseFunctionProperty_Private;
	SaveSuper(Dst, &Src, GUE.Properties.Property, Ctx);
	Dst.AddStruct(MemberIds[M::SignatureFunction], GUE.Structs.ObjectPtr, SaveStruct(&(Src.*_SignatureFunction), GUE.Structs.ObjectPtr, Ctx));
}

void FVerseFunctionPropertyBinding::Load(FVerseFunctionProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	using namespace FVerseFunctionProperty_Private;
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	LoadStruct(&(Dst.*_SignatureFunction), Members.GrabStruct());
	check(!Members.HasMore());
}

FVerseClassPropertyBinding::FVerseClassPropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.ClassProperty;
	Spec.Members[M::bRequiresConcrete] = Specify<bool>();
	Spec.Members[M::bRequiresCastable] = Specify<bool>();
}

void FVerseClassPropertyBinding::Save(FMemberBuilder& Dst, const FVerseClassProperty& Src, const FVerseClassProperty* Default, const FSaveContext& Ctx) const
{
	using namespace FVerseClassProperty_Private;
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Properties.ClassProperty, Ctx);
	Dst.Add(MemberIds[M::bRequiresConcrete], Src.*_bRequiresConcrete);
	Dst.Add(MemberIds[M::bRequiresCastable], Src.*_bRequiresCastable);
}

void FVerseClassPropertyBinding::Load(FVerseClassProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	using namespace FVerseClassProperty_Private;
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	Dst.*_bRequiresConcrete = Members.GrabLeaf().As<bool>();
	Dst.*_bRequiresCastable = Members.GrabLeaf().As<bool>();
	check(!Members.HasMore());
}

////////////////////////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////////////////////////////

FArrayPropertyBinding::FArrayPropertyBinding(FInnerPropertyId InInner)
	: Inner(InInner)
	, MemberSpecs(Inner.Id)
{}

void FArrayPropertyBinding::SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx)
{
	const FArrayProperty& Property = *static_cast<const FArrayProperty*>(Src);
	const FArrayProperty* Default = static_cast<const FArrayProperty*>(Base.Get());
	SaveSuperDelta(Dst, &Property, Base.Super(), GUE.Properties.Property, Ctx);
	// Todo: Replace with new SaveMemberDelta api
	Dst.AddStruct(MemberIds[M::Inner], Inner.Id,
		SaveStructDelta(Property.Inner, FBaseline{Default ? Default->Inner : nullptr}, Inner.Id, Ctx));
}

void FArrayPropertyBinding::LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	check(Method == ECustomLoadMethod::Assign);
	FArrayProperty& Property = *static_cast<FArrayProperty*>(Dst);
	FMemberLoader Members(Src);
	TryLoadSuper(&Property, Members);

	check(!Property.Inner);
	Property.Inner = CastField<FProperty>(FField::Construct(Inner.Name, &Property, FName()));
	LoadStruct(Property.Inner, Members.GrabStruct());

	check(!Members.HasMore());
}

////////////////////////////////////////////////////////////////////////////////////////////////

FSetPropertyBinding::FSetPropertyBinding(FInnerPropertyId InElement)
	: Element(InElement)
	, MemberSpecs(Element.Id)
{}

void FSetPropertyBinding::SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx)
{
	const FSetProperty& Property = *static_cast<const FSetProperty*>(Src);
	const FSetProperty* Default = static_cast<const FSetProperty*>(Base.Get());
	SaveSuperDelta(Dst, &Property, Base.Super(), GUE.Properties.Property, Ctx);
	Dst.AddStruct(MemberIds[M::Element], Element.Id,
		SaveStructDelta(Property.ElementProp, FBaseline{Default ? Default->ElementProp : nullptr}, Element.Id, Ctx));
}

void FSetPropertyBinding::LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	check(Method == ECustomLoadMethod::Assign);
	FSetProperty& Property = *static_cast<FSetProperty*>(Dst);
	FMemberLoader Members(Src);
	TryLoadSuper(&Property, Members);

	check(!Property.ElementProp);
	Property.ElementProp = CastField<FProperty>(FField::Construct(Element.Name, &Property, FName()));
	LoadStruct(Property.ElementProp, Members.GrabStruct());

	check(!Members.HasMore());
}

////////////////////////////////////////////////////////////////////////////////////////////////

FMapPropertyBinding::FMapPropertyBinding(FInnerPropertyId InKey, FInnerPropertyId InValue)
	: Key(InKey)
	, Value(InValue)
	, MemberSpecs(Key.Id, Value.Id)
{}

void FMapPropertyBinding::SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx)
{
	const FMapProperty& Property = *static_cast<const FMapProperty*>(Src);
	const FMapProperty* Default = static_cast<const FMapProperty*>(Base.Get());
	SaveSuperDelta(Dst, &Property, Base.Super(), GUE.Properties.Property, Ctx);
	Dst.AddStruct(MemberIds[M::Key], Key.Id,
		SaveStructDelta(Property.KeyProp, FBaseline{Default ? Default->KeyProp : nullptr}, Key.Id, Ctx));
	Dst.AddStruct(MemberIds[M::Value], Value.Id,
		SaveStructDelta(Property.ValueProp, FBaseline{Default ? Default->ValueProp : nullptr}, Value.Id, Ctx));
}

void FMapPropertyBinding::LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	check(Method == ECustomLoadMethod::Assign);
	FMapProperty& Property = *static_cast<FMapProperty*>(Dst);
	FMemberLoader Members(Src);
	TryLoadSuper(&Property, Members);

	check(!Property.KeyProp);
	Property.KeyProp = CastField<FProperty>(FField::Construct(Key.Name, &Property, FName()));
	LoadStruct(Property.KeyProp, Members.GrabStruct());

	check(!Property.ValueProp);
	Property.ValueProp = CastField<FProperty>(FField::Construct(Value.Name, &Property, FName()));
	LoadStruct(Property.ValueProp, Members.GrabStruct());

	check(!Members.HasMore());
}

////////////////////////////////////////////////////////////////////////////////////////////////

FOptionalPropertyBinding::FOptionalPropertyBinding(FInnerPropertyId InValue)
	: Value(InValue)
	, MemberSpecs(Value.Id)
{}

void FOptionalPropertyBinding::SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx)
{
	const FOptionalProperty& Property = *static_cast<const FOptionalProperty*>(Src);
	const FOptionalProperty* Default = static_cast<const FOptionalProperty*>(Base.Get());
	SaveSuperDelta(Dst, &Property, Base.Super(), GUE.Properties.Property, Ctx);
	Dst.AddStruct(MemberIds[M::Value], Value.Id,
		SaveStructDelta(Property.GetValueProperty(), FBaseline{Default ? Default->GetValueProperty() : nullptr}, Value.Id, Ctx));
}

void FOptionalPropertyBinding::LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	check(Method == ECustomLoadMethod::Assign);
	FOptionalProperty& Property = *static_cast<FOptionalProperty*>(Dst);
	FMemberLoader Members(Src);
	TryLoadSuper(&Property, Members);

	FProperty* ValueProp = CastField<FProperty>(FField::Construct(Value.Name, &Property, FName()));
	LoadStruct(ValueProp, Members.GrabStruct());
	Property.SetValueProperty(ValueProp); // SetValueProperty checks that the optional was previously unset

	check(!Members.HasMore());
}

FBytePropertyBinding::FBytePropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Super = GUE.Properties.Property;
	Spec.Members[M::Enum] = GUE.Structs.ObjectPtr;
}

void FBytePropertyBinding::Save(FMemberBuilder& Dst, const FByteProperty& Src, const FByteProperty* Default, const FSaveContext& Ctx) const
{
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Properties.Property, Ctx);
	Dst.AddStruct(MemberIds[M::Enum], GUE.Structs.ObjectPtr, SaveStruct(&Src.Enum, GUE.Structs.ObjectPtr, Ctx));
}

void FBytePropertyBinding::Load(FByteProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	LoadStruct(&Dst.Enum, Members.GrabStruct());
	check(!Members.HasMore());
}

////////////////////////////////////////////////////////////////////////////////////////////////

FEnumPropertyBinding::FEnumPropertyBinding(FInnerPropertyId InUnderlying)
	: Underlying(InUnderlying)
	, MemberSpecs(Underlying.Id, GUE.Structs.ObjectPtr)
{}

void FEnumPropertyBinding::SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx)
{
	using namespace FEnumProperty_Private;
	const FEnumProperty& Property = *static_cast<const FEnumProperty*>(Src);
	const FEnumProperty* Default = static_cast<const FEnumProperty*>(Base.Get());
	SaveSuper(Dst, &Property, GUE.Properties.Property, Ctx);
	Dst.AddStruct(MemberIds[M::Underlying], Underlying.Id,
		SaveStructDelta(Property.*_UnderlyingProp, FBaseline{Default ? Default->*_UnderlyingProp : nullptr}, Underlying.Id, Ctx));
	Dst.AddStruct(MemberIds[M::Enum], GUE.Structs.ObjectPtr, SaveStruct(&(Property.*_Enum), GUE.Structs.ObjectPtr, Ctx));
}

void FEnumPropertyBinding::LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	using namespace FEnumProperty_Private;
	check(Method == ECustomLoadMethod::Assign);
	FEnumProperty& Property = *static_cast<FEnumProperty*>(Dst);
	FMemberLoader Members(Src);
	TryLoadSuper(&Property, Members);

	check(!(Property.*_UnderlyingProp));
	Property.*_UnderlyingProp = CastField<FNumericProperty>(FField::Construct(Underlying.Name, &Property, FName()));
	LoadStruct(Property.*_UnderlyingProp, Members.GrabStruct());

	LoadStruct(&(Property.*_Enum), Members.GrabStruct());
	check(!Members.HasMore());
}

////////////////////////////////////////////////////////////////////////////////////////////////

UEnumBinding::UEnumBinding(TPropertySpecifier<NumMembers>& Spec)
: NamesSerializer(Spec, MakeArrayView(&MemberIds[M::Names], 1))
, CppFormId(GetEnumId<Ids, ECppForm>())
, UnderlyingTypeId(GetEnumId<Ids, EUnderlyingType>())
{
	Spec.Members[M::Names] = NamesSerializer.SpecMember();
	Spec.Members[M::CppForm] = Specify<ECppForm>(CppFormId);
	Spec.Members[M::UnderlyingType] = Specify<EUnderlyingType>(UnderlyingTypeId);
}


void UEnumBinding::Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext& Ctx) const
{
	const int32 NumNames = Src.NumEnums();
	TArray<TPair<FName, int64>> NameValuePairs;
	NameValuePairs.Reserve(NumNames);
	for (int32 Index = 0; Index < NumNames; ++Index)
	{
		NameValuePairs.Emplace(Src.GetNameByIndex(Index), Src.GetValueByIndex(Index));
	}

	Dst.Add(MemberIds[M::Names], NamesSerializer.SaveMember(NameValuePairs, Ctx));
	Dst.AddEnum(MemberIds[M::CppForm], CppFormId, Src.GetCppForm());
	Dst.AddEnum(MemberIds[M::UnderlyingType], UnderlyingTypeId, Src.GetUnderlyingType());
}

void UEnumBinding::Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	check(Method == ECustomLoadMethod::Assign);
	FMemberLoader Members(Src);

	TArray<TPair<FName, int64>> NameValuePairs;
	NamesSerializer.LoadMember(NameValuePairs, Members);

	const ECppForm CppForm = Members.GrabLeaf().As<ECppForm>();
	const EUnderlyingType UnderlyingType = Members.GrabLeaf().As<EUnderlyingType>();
	check(!Members.HasMore());

	// Call the base UEnum::SetEnums so child class overrides are bypassed.
	Dst.UEnum::SetEnums(NameValuePairs, CppForm, UnderlyingType, EEnumFlags::None, UEnum::EAddMaxKeyIfMissing::No);
}

UStructBinding::UStructBinding(TPropertySpecifier<NumMembers>& Spec)
: StructChildPropertyId(GetStructDualId<Ids, FStructChildProperty>())
{
	Spec.Members[M::SuperStruct] = GUE.Structs.ObjectPtr;
	// Children is an array of UFields, these are always UFunction references
	Spec.Members[M::Children] = DefaultRangeOf(GUE.Structs.ObjectPtr);
	// ChildProperties is a linked list of FField, save as a range of FStructChildProperty
	Spec.Members[M::ChildProperties] = DefaultRangeOf(StructChildPropertyId);
}

FTypedRange UStructBinding::SaveChildrenStatic(FBindId Id, const UField* Children, const FSaveContext& Ctx)
{
	int32 Num = 0;
	for (const UField* Child = Children; Child; Child = Child->Next, ++Num);

	FStructRangeSaver Out(Ctx.Scratch, Num);
	for (const UField* Child = Children; Child; Child = Child->Next)
	{
		Out.AddItem(SaveStruct(&Child, Id, Ctx));
	}
	return Out.Finalize(MakeStructRangeSchema(DefaultRangeMax, Id));
}

FTypedRange UStructBinding::SaveChildPropertiesStatic(FBindId Id, FField* ChildProperties, const FSaveContext& Ctx)
{
	int32 Num = 0;
	for (const FField* Child = ChildProperties; Child; Child = Child->Next, ++Num);

	FStructRangeSaver Out(Ctx.Scratch, Num);
	for (FField* Child = ChildProperties; Child; Child = Child->Next)
	{
		const FStructChildProperty Item{ .Field = Child };
		Out.AddItem(SaveStruct(&Item, Id, Ctx));
	}
	return Out.Finalize(MakeStructRangeSchema(DefaultRangeMax, Id));
}

void UStructBinding::Save(FMemberBuilder& Dst, const UStruct& Src, const UStruct*, const FSaveContext& Ctx) const
{
	Dst.AddStruct(MemberIds[M::SuperStruct], GUE.Structs.ObjectPtr, SaveStruct(&(Src.*GSuperStruct), GUE.Structs.ObjectPtr, Ctx));
	if (Src.Children)
	{
		Dst.AddRange(MemberIds[M::Children], SaveChildrenStatic(GUE.Structs.ObjectPtr, Src.Children, Ctx));
	}
	if (Src.ChildProperties)
	{
		Dst.AddRange(MemberIds[M::ChildProperties], SaveChildPropertiesStatic(StructChildPropertyId, Src.ChildProperties, Ctx));
	}
}

void UStructBinding::LoadChildrenStatic(TObjectPtr<UField>& Children, FStructRangeLoadView Src)
{
	Children = nullptr;
	UField* Previous = nullptr;
	for (FStructLoadView SrcIt : Src)
	{
		TObjectPtr<UField> Current;
		LoadStruct(&Current, SrcIt);
		if (Current)
		{
			if (!Children)
			{
				Children = Current;
			}
			if (Previous)
			{
				Previous->Next = Current;
			}
			Previous = Current;
		}
	}
	if (Previous)
	{
		Previous->Next = nullptr;
	}
}

void UStructBinding::LoadChildPropertiesStatic(UStruct& Dst, FStructRangeLoadView Src)
{
	Dst.ChildProperties = nullptr;
	FField* Previous = nullptr;
	for (FStructLoadView SrcIt : Src)
	{
		FStructChildProperty Item{ .Owner = &Dst };
		LoadStruct(&Item, SrcIt);
		check(Item.Field);
		if (!Dst.ChildProperties)
		{
			Dst.ChildProperties = Item.Field;
		}
		if (Previous)
		{
			Previous->Next = Item.Field;
		}
		Previous = Item.Field;
	}
	if (Previous)
	{
		Previous->Next = nullptr;
	}
}

void UStructBinding::Load(UStruct& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	using namespace UClass_Private;

	FMemberLoader Members(Src);
	LoadStruct(&(Dst.*GSuperStruct), Members.GrabStruct());
#if USTRUCT_FAST_ISCHILDOF_IMPL == USTRUCT_ISCHILDOF_STRUCTARRAY
	((FStructBaseChain*)&Dst)->ReinitializeBaseChainArray();
#endif
	if (Members.HasMore())
	{
		check(Members.PeekKind() == EMemberKind::Range);
		if (Members.PeekName() == MemberIds[M::Children])
		{
			LoadChildrenStatic(Dst.Children, Members.GrabRange().AsStructs());
		}
	}
	if (Members.HasMore())
	{
		check(Members.PeekKind() == EMemberKind::Range);
		check(Members.PeekName() == MemberIds[M::ChildProperties]);
		LoadChildPropertiesStatic(Dst, Members.GrabRange().AsStructs());
	}
	// UStruct::Serialize links right after serializing all FProperties for types but UClasses. 
	// Link should be called from the loader
	check(!Members.HasMore());
}

UClassBinding::UClassBinding(TPropertySpecifier<NumMembers>& Spec)
: ClassFlagsId(GetEnumId<Ids, EClassFlags>())
, ImplementedInterfaceId(GetStructDualId<Ids, FImplementedInterface>())
{
	Spec.Super = GUE.Structs.Struct;
	Spec.Members[M::ClassFlags] = Specify<EClassFlags>(ClassFlagsId);
	Spec.Members[M::ClassWithin] = GUE.Structs.ObjectPtr;
	Spec.Members[M::ClassConfigName] = GUE.Structs.Name;
#if WITH_EDITORONLY_DATA
	Spec.Members[M::ClassGeneratedBy] = GUE.Structs.ObjectPtr;
#endif
	Spec.Members[M::Interfaces] = DefaultRangeOf(ImplementedInterfaceId);
}

FTypedRange UClassBinding::SaveInterfacesStatic(FBindId Id, TConstArrayView<FImplementedInterface> Interfaces, const FSaveContext& Ctx)
{
	FStructRangeSaver Out(Ctx.Scratch, Interfaces.Num());
	for (const FImplementedInterface& Interface : Interfaces)
	{
		Out.AddItem(SaveStruct(&Interface, Id, Ctx));
	}
	return Out.Finalize(MakeStructRangeSchema(DefaultRangeMax, Id));
}

void UClassBinding::LoadInterfacesStatic(TArray<FImplementedInterface>& Interfaces, FStructRangeLoadView Src)
{
	Interfaces.SetNum(static_cast<int32>(Src.Num()));
	FImplementedInterface* DstIt = Interfaces.GetData();
	for (FStructLoadView SrcIt : Src)
	{
		LoadStruct(DstIt++, SrcIt);
	}
}

void UClassBinding::Save(FMemberBuilder& Dst, const UClass& Src, const UClass* Default, const FSaveContext& Ctx) const
{
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Structs.Struct, Ctx);
	EClassFlags SavedClassFlags = Src.ClassFlags & ~CLASS_ShouldNeverBeLoaded;
	Dst.AddEnum(MemberIds[M::ClassFlags], ClassFlagsId, SavedClassFlags);
	Dst.AddStruct(MemberIds[M::ClassWithin], GUE.Structs.ObjectPtr, SaveStruct(&Src.ClassWithin, GUE.Structs.ObjectPtr, Ctx));
	Dst.AddStruct(MemberIds[M::ClassConfigName], GUE.Structs.Name, SaveStruct(&Src.ClassConfigName, GUE.Structs.Name, Ctx));
#if WITH_EDITORONLY_DATA
	Dst.AddStruct(MemberIds[M::ClassGeneratedBy], GUE.Structs.ObjectPtr, SaveStruct(&Src.ClassGeneratedBy, GUE.Structs.ObjectPtr, Ctx));
#endif
	if (Src.Interfaces.Num())
	{
		Dst.AddRange(MemberIds[M::Interfaces], SaveInterfacesStatic(ImplementedInterfaceId, Src.Interfaces, Ctx));
	}
}

void UClassBinding::Load(UClass& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);

	::UE::Private::Serialization::UnhashObject(&Dst);
	TryLoadSuper(&Dst, Members);
	::UE::Private::Serialization::HashObject(&Dst);

	// UClass::Serialize calls Super::Serialize here to serialize all FProperties without yet calling Link

	EClassFlags LoadedClassFlags = Members.GrabLeaf().As<EClassFlags>();
	Dst.ClassFlags = LoadedClassFlags & ~CLASS_ShouldNeverBeLoaded;
	LoadStruct(&Dst.ClassWithin, Members.GrabStruct());
	LoadStruct(&Dst.ClassConfigName, Members.GrabStruct());
#if WITH_EDITORONLY_DATA
	LoadStruct(&Dst.ClassGeneratedBy, Members.GrabStruct());
#endif

	// Generate the FuncMap on load, its only dependencies are the already loaded UFunction children.
	// In UClass::Serialize the FuncMap is explicitly serialized before the class flags.
	for (UField* Child = Dst.Children; Child; Child = Child->Next)
	{
		UFunction* Function = CastChecked<UFunction>(Child);
		Dst.AddFunctionToFunctionMap(Function, Function->GetFName());
	}

	// UClass::Serialize calls Link here AFTER serializing all FProperties and class flags,
	// but BEFORE serializing the Interfaces and ClassDefaultObject.

	// Don't save and load ClassDefaultObject from this base custom binding.
	// It is explicitly loaded via LoadDefaultInstance right after Link has been called by the loader.

	// Todo: Since VER_UE4_UCLASS_SERIALIZE_INTERFACES_AFTER_LINKING UClass::Serialize very explicitly 
	// serializes the interfaces AFTER calling Link, maybe this can be moved to the DefaultInstance binding?
	// Loading them here in the base custom binding for now, it probably breaks in the case of circular dependencies.
	if (Members.HasMore())
	{
		check(Members.PeekKind() == EMemberKind::Range);
		if (Members.PeekName() == MemberIds[M::Interfaces])
		{
			LoadInterfacesStatic(Dst.Interfaces, Members.GrabRange().AsStructs());
		}
	}
	
	// Todo: Since VER_UE4_ADD_COOKED_TO_UCLASS the legacy system serializes a cooked bool,
	// this should already be known on the package level.
	Dst.bCooked = false;
}

UFunctionBinding::UFunctionBinding(TPropertySpecifier<NumMembers>& Spec)
: FunctionFlagsId(GetEnumId<Ids, EFunctionFlags>())
{
	Spec.Super = GUE.Structs.Struct;
	Spec.Members[M::FunctionFlags] = Specify<EFunctionFlags>(FunctionFlagsId);
	Spec.Members[M::EventGraphFunction] = GUE.Structs.ObjectPtr;
	Spec.Members[M::EventGraphCallOffset] = Specify<int32>();
}

void UFunctionBinding::Save(FMemberBuilder& Dst, const UFunction& Src, const UFunction* Default, const FSaveContext& Ctx) const
{
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Structs.Struct, Ctx);
	Dst.AddEnum(MemberIds[M::FunctionFlags], FunctionFlagsId, Src.FunctionFlags);
	Dst.AddStruct(MemberIds[M::EventGraphFunction], GUE.Structs.ObjectPtr, SaveStruct(&Src.EventGraphFunction, GUE.Structs.ObjectPtr, Ctx));
	Dst.Add(MemberIds[M::EventGraphCallOffset], Src.EventGraphCallOffset);
}

void UFunctionBinding::Load(UFunction& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	Dst.FunctionFlags = Members.GrabLeaf().As<EFunctionFlags>();
	LoadStruct(&Dst.EventGraphFunction, Members.GrabStruct());
	Dst.EventGraphCallOffset = Members.GrabLeaf().As<int32>();
	// Link should be called from the loader
	check(!Members.HasMore());
}

UScriptStructBinding::UScriptStructBinding(TPropertySpecifier<NumMembers>& Spec)
: StructFlagsId(GetEnumId<Ids, EStructFlags>())
{
	Spec.Super = GUE.Structs.Struct;
	Spec.Members[M::StructFlags] = Specify<EStructFlags>(StructFlagsId);
}

void UScriptStructBinding::Save(FMemberBuilder& Dst, const UScriptStruct& Src, const UScriptStruct* Default, const FSaveContext& Ctx) const
{
	SaveSuperDelta(Dst, &Src, FBaseline(Default), GUE.Structs.Struct, Ctx);
	EStructFlags SavedStructFlags = EStructFlags(Src.StructFlags & ~STRUCT_ComputedFlags);
	Dst.AddEnum(MemberIds[M::StructFlags], StructFlagsId, SavedStructFlags);
}

void UScriptStructBinding::Load(UScriptStruct& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	TryLoadSuper(&Dst, Members);
	EStructFlags LoadedStructFlags = Members.GrabLeaf().As<EStructFlags>();
	Dst.StructFlags = EStructFlags((LoadedStructFlags & ~STRUCT_ComputedFlags) | (Dst.StructFlags & STRUCT_ComputedFlags));
	// Link should be called from the loader
	check(!Members.HasMore());
}

////////////////////////////////////////////////////////////////////////////////////////////////

static FProperty* ConstructDefaultProperty(FInnerPropertyId Inner, FFieldVariant Owner)
{
	FProperty* Property = CastField<FProperty>(FField::Construct(Inner.Name, Owner, FName()));
	const FType Type = GUE.Names.Resolve(Inner.Id);
	if (!Type.Name.IsParametric())
	{
		return Property;
	}

	// MakeInnerProperty may index new names and invalidate the parameter view
	const TArray<FType, TInlineAllocator<2>> Parameters(GUE.Names.Resolve(Type.Name.AsParametric()).GetParameters());
	const uint64 Flags = Property->GetCastFlags();
	if (HasAny<CASTCLASS_FEnumProperty>(Flags))
	{
		using namespace FEnumProperty_Private;
		(*static_cast<FEnumProperty*>(Property)).*_UnderlyingProp = CastField<FNumericProperty>(ConstructDefaultProperty(MakeInnerProperty(Parameters[0]), Property));
	}
	else if (HasAny<CASTCLASS_FArrayProperty>(Flags))
	{
		static_cast<FArrayProperty*>(Property)->Inner = ConstructDefaultProperty(MakeInnerProperty(Parameters[0]), Property);
	}
	else if (HasAny<CASTCLASS_FSetProperty>(Flags))
	{
		static_cast<FSetProperty*>(Property)->ElementProp = ConstructDefaultProperty(MakeInnerProperty(Parameters[0]), Property);
	}
	else if (HasAny<CASTCLASS_FMapProperty>(Flags))
	{
		FMapProperty* MapProperty = static_cast<FMapProperty*>(Property);
		MapProperty->KeyProp = ConstructDefaultProperty(MakeInnerProperty(Parameters[0]), Property);
		MapProperty->ValueProp = ConstructDefaultProperty(MakeInnerProperty(Parameters[1]), Property);
	}
	else
	{
		checkSlow(HasAny<CASTCLASS_FOptionalProperty>(Flags));
		static_cast<FOptionalProperty*>(Property)->SetValueProperty(ConstructDefaultProperty(MakeInnerProperty(Parameters[0]), Property));
	}
	return Property;
}

FDualStructId FFieldBindings::BindEnum(FInnerPropertyId Underlying)
{
	if (const FDualStructId* Cached = EnumBindings.Find(Underlying.Id))
	{
		return *Cached;
	}

	// Todo: Ownership / memory leak
	FEnumPropertyBinding& Binding = *new FEnumPropertyBinding(Underlying);
	FDualStructId ParametricId = MakeParametricId(GUE.Properties.EnumProperty, {&Underlying, 1});

	using namespace FEnumProperty_Private;
	TUniquePtr<FEnumProperty> DefaultProp(new FEnumProperty(FFieldVariant{}, FName{}));
	(*DefaultProp).*_UnderlyingProp = CastField<FNumericProperty>(ConstructDefaultProperty(Underlying, DefaultProp.Get()));

	GUE.Customs.BindStruct(ParametricId, Binding,
		{ ParametricId, GUE.Properties.Property, 0, EMemberPresence::AllowSparse, Binding.MemberIds, Binding.MemberSpecs }, {});
	GUE.Defaults.BindStatic(ParametricId, DefaultProp.Get());
	DefaultProperties.Emplace(DefaultProp.Release());
	EnumBindings.Add(Underlying.Id, ParametricId);
	return ParametricId;
}

FDualStructId FFieldBindings::BindArray(FInnerPropertyId Inner)
{
	if (const FDualStructId* Cached = ArrayBindings.Find(Inner.Id))
	{
		return *Cached;
	}

	// Todo: Ownership / memory leak
	FArrayPropertyBinding& Binding = *new FArrayPropertyBinding(Inner);
	FDualStructId ParametricId = MakeParametricId(GUE.Properties.ArrayProperty, {&Inner, 1});

	TUniquePtr<FArrayProperty> DefaultProp(new FArrayProperty(FFieldVariant{}, FName{}));
	DefaultProp->Inner = ConstructDefaultProperty(Inner, DefaultProp.Get());

	GUE.Customs.BindStruct(ParametricId, Binding,
		{ ParametricId, GUE.Properties.Property, 0, EMemberPresence::AllowSparse, Binding.MemberIds, Binding.MemberSpecs }, {});
	GUE.Defaults.BindStatic(ParametricId, DefaultProp.Get());
	DefaultProperties.Emplace(DefaultProp.Release());
	ArrayBindings.Add(Inner.Id, ParametricId);
	return ParametricId;
}

FDualStructId FFieldBindings::BindSet(FInnerPropertyId Element)
{
	if (const FDualStructId* Cached = SetBindings.Find(Element.Id))
	{
		return *Cached;
	}

	// Todo: Ownership / memory leak
	FSetPropertyBinding& Binding = *new FSetPropertyBinding(Element);
	FDualStructId ParametricId = MakeParametricId(GUE.Properties.SetProperty, {&Element, 1});

	TUniquePtr<FSetProperty> DefaultProp(new FSetProperty(FFieldVariant{}, FName{}));
	DefaultProp->ElementProp = ConstructDefaultProperty(Element, DefaultProp.Get());

	GUE.Customs.BindStruct(ParametricId, Binding,
		{ ParametricId, GUE.Properties.Property, 0, EMemberPresence::AllowSparse, Binding.MemberIds, Binding.MemberSpecs }, {});
	GUE.Defaults.BindStatic(ParametricId, DefaultProp.Get());
	DefaultProperties.Emplace(DefaultProp.Release());
	SetBindings.Add(Element.Id, ParametricId);
	return ParametricId;
}

static uint64 MakeMapBindingKey(FDualStructId Key, FDualStructId Value)
{
	return (static_cast<uint64>(FStructId(Key).Idx) << 32) | FStructId(Value).Idx;
}

FDualStructId FFieldBindings::BindMap(FInnerPropertyId Key, FInnerPropertyId Value)
{
	const uint64 CacheKey = MakeMapBindingKey(Key.Id, Value.Id);
	if (const FDualStructId* Cached = MapBindings.Find(CacheKey))
	{
		return *Cached;
	}

	// Todo: Ownership / memory leak
	FMapPropertyBinding& Binding = *new FMapPropertyBinding(Key, Value);
	FDualStructId ParametricId = MakeParametricId(GUE.Properties.MapProperty, {Key, Value});

	TUniquePtr<FMapProperty> DefaultProp(new FMapProperty(FFieldVariant{}, FName{}));
	DefaultProp->KeyProp = ConstructDefaultProperty(Key, DefaultProp.Get());
	DefaultProp->ValueProp = ConstructDefaultProperty(Value, DefaultProp.Get());

	GUE.Customs.BindStruct(ParametricId, Binding,
		{ ParametricId, GUE.Properties.Property, 0, EMemberPresence::AllowSparse, Binding.MemberIds, Binding.MemberSpecs }, {});
	GUE.Defaults.BindStatic(ParametricId, DefaultProp.Get());
	DefaultProperties.Emplace(DefaultProp.Release());
	MapBindings.Add(CacheKey, ParametricId);
	return ParametricId;
}

FDualStructId FFieldBindings::BindOptional(FInnerPropertyId Value)
{
	if (const FDualStructId* Cached = OptionalBindings.Find(Value.Id))
	{
		return *Cached;
	}

	// Todo: Ownership / memory leak
	FOptionalPropertyBinding& Binding = *new FOptionalPropertyBinding(Value);
	FDualStructId ParametricId = MakeParametricId(GUE.Properties.OptionalProperty, {&Value, 1});

	TUniquePtr<FOptionalProperty> DefaultProp(new FOptionalProperty(FFieldVariant{}, FName{}));
	DefaultProp->SetValueProperty(ConstructDefaultProperty(Value, DefaultProp.Get()));

	GUE.Customs.BindStruct(ParametricId, Binding,
		{ ParametricId, GUE.Properties.Property, 0, EMemberPresence::AllowSparse, Binding.MemberIds, Binding.MemberSpecs }, {});
	GUE.Defaults.BindStatic(ParametricId, DefaultProp.Get());
	DefaultProperties.Emplace(DefaultProp.Release());
	OptionalBindings.Add(Value.Id, ParametricId);
	return ParametricId;
}

FFieldBindings::FFieldBindings()
: NamedPropertyIds({
	{ "VerseFunctionProperty",		GUE.Properties.VerseFunctionProperty },
	{ "VerseDynamicProperty",		GUE.Properties.VerseDynamicProperty },
	{ "VerseClassProperty",			GUE.Properties.VerseClassProperty },
	{ "ReferenceProperty",			GUE.Properties.ReferenceProperty },		// Verse reference + FProperty*
	{ "VerseRuntimeTypeProperty",	GUE.Properties.Property },				// Adds no members to FProperty
	})
{}

FDualStructId FFieldBindings::Bind(const FField* Property)
{
	uint64 Flags = Property->GetCastFlags();
	if (HasAny<ParametricMask>(Flags))
	{
		if (HasAny<CASTCLASS_FEnumProperty>(Flags))
		{
			using namespace FEnumProperty_Private;
			const FEnumProperty* EnumProp = static_cast<const FEnumProperty*>(Property);
			return BindEnum(MakeInnerProperty(EnumProp->*_UnderlyingProp));
		}
		// All container properties can contain a parametric inner property (e.g an enum property)
		if (HasAny<CASTCLASS_FArrayProperty>(Flags))
		{
			const FArrayProperty* ArrayProp = static_cast<const FArrayProperty*>(Property);
			FDualStructId InnerId = Bind(ArrayProp->Inner);
			return BindArray(MakeInnerProperty(ArrayProp->Inner, InnerId));
		}
		if (HasAny<CASTCLASS_FSetProperty>(Flags))
		{
			const FSetProperty* SetProp = static_cast<const FSetProperty*>(Property);
			FDualStructId ElementId = Bind(SetProp->ElementProp);
			return BindSet(MakeInnerProperty(SetProp->ElementProp, ElementId));
		}
		if (HasAny<CASTCLASS_FMapProperty>(Flags))
		{
			const FMapProperty* MapProp = static_cast<const FMapProperty*>(Property);
			FDualStructId KeyId = Bind(MapProp->KeyProp);
			FDualStructId ValueId = Bind(MapProp->ValueProp);
			return BindMap(MakeInnerProperty(MapProp->KeyProp, KeyId), MakeInnerProperty(MapProp->ValueProp, ValueId));
		}
		checkSlow(HasAny<CASTCLASS_FOptionalProperty>(Flags));
		{
			const FOptionalProperty* OptProp = static_cast<const FOptionalProperty*>(Property);
			FDualStructId ValueId = Bind(OptProp->GetValueProperty());
			return BindOptional(MakeInnerProperty(OptProp->GetValueProperty(), ValueId));
		}
	}
	return GetPropertyClassBindId(Property);
}

FDualStructId FFieldBindings::Get(const FField* Property) const
{
	uint64 Flags = Property->GetCastFlags();
	if (!HasAny<ParametricMask>(Flags))
	{
		return GetPropertyClassBindId(Property);
	}

	const FDualStructId* Found = nullptr;
	if (HasAny<CASTCLASS_FEnumProperty>(Flags))
	{
		using namespace FEnumProperty_Private;
		Found = EnumBindings.Find(Get(static_cast<const FEnumProperty*>(Property)->*_UnderlyingProp));
	}
	else if (HasAny<CASTCLASS_FArrayProperty>(Flags))
	{
		Found = ArrayBindings.Find(Get(static_cast<const FArrayProperty*>(Property)->Inner));
	}
	else if (HasAny<CASTCLASS_FSetProperty>(Flags))
	{
		Found = SetBindings.Find(Get(static_cast<const FSetProperty*>(Property)->ElementProp));
	}
	else if (HasAny<CASTCLASS_FMapProperty>(Flags))
	{
		const FMapProperty* MapProp = static_cast<const FMapProperty*>(Property);
		Found = MapBindings.Find(MakeMapBindingKey(Get(MapProp->KeyProp), Get(MapProp->ValueProp)));
	}
	else
	{
		checkSlow(HasAny<CASTCLASS_FOptionalProperty>(Flags));
		Found = OptionalBindings.Find(Get(static_cast<const FOptionalProperty*>(Property)->GetValueProperty()));
	}
	checkf(Found, TEXT("'%s' has not been bound"), *Property->GetFullName());
	return *Found;
}

FDualStructId FFieldBindings::GetPropertyClassBindId(const FField* Property) const
{
	const FFieldClass* Class = Property->GetClass();
	if (Class->GetId() != 0)
	{
		return GetPrimitivePropertyBindId(Property);
	}

	const FDualStructId* Found = NamedPropertyIds.Find(Class->GetFName());
	checkf(Found, TEXT("'%s' has no property class binding"), *Property->GetFullName());
	return Found ? *Found : GUE.Properties.Property;
}

FDualStructId FFieldBindings::BindFromSchema(FDualStructId Id)
{
	if (GUE.Customs.FindStruct(Id))
	{
		return Id;
	}

	const FType Type = GUE.Names.Resolve(Id);
	check(Type.Name.IsParametric());

	const FParametricTypeView ParametricType = GUE.Names.Resolve(Type.Name.AsParametric());
	check(ParametricType.Name);
	const TConstArrayView<FType> ParameterTypesView(ParametricType.GetParameters());
	const FDualStructId ContainerId(GUE.Names.IndexStruct({ Type.Scope, FTypenameId(ParametricType.Name.Get()) }));

	if (ContainerId == GUE.Properties.EnumProperty)
	{
		check(ParameterTypesView.Num() == 1);
		return BindEnum(MakeInnerProperty(ParameterTypesView[0]));
	}

	// All container properties can contain a parametric inner property (e.g an enum property).
	// The ParameterTypesView may be invalidated by the BindFromSchema/MakeParametricType calls.
	const TArray<FType, TInlineAllocator<2>> ParameterTypes(ParameterTypesView);
	for (FType Parameter : ParameterTypes)
	{
		BindFromSchema(FDualStructId(GUE.Names.IndexStruct(Parameter)));
	}

	if (ContainerId == GUE.Properties.ArrayProperty)
	{
		check(ParameterTypes.Num() == 1);
		return BindArray(MakeInnerProperty(ParameterTypes[0]));
	}
	if (ContainerId == GUE.Properties.SetProperty)
	{
		check(ParameterTypes.Num() == 1);
		return BindSet(MakeInnerProperty(ParameterTypes[0]));
	}
	if (ContainerId == GUE.Properties.MapProperty)
	{
		check(ParameterTypes.Num() == 2);
		return BindMap(MakeInnerProperty(ParameterTypes[0]), MakeInnerProperty(ParameterTypes[1]));
	}
	check(ContainerId == GUE.Properties.OptionalProperty);
	check(ParameterTypes.Num() == 1);
	return BindOptional(MakeInnerProperty(ParameterTypes[0]));
}

////////////////////////////////////////////////////////////////////////////////////////////////

FStructChildPropertyBinding::FStructChildPropertyBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Members[M::Class] = GUE.Structs.Name;
	Spec.Members[M::Property] = SpecDynamicStruct;
}

void FStructChildPropertyBinding::Save(FMemberBuilder& Dst, const FStructChildProperty& Src, const FStructChildProperty*, const FSaveContext& Ctx) const
{
	const FName ClassName = Src.Field->GetClass()->GetFName();
	Dst.AddStruct(MemberIds[M::Class], GUE.Structs.Name, SaveStruct(&ClassName, GUE.Structs.Name, Ctx));

	const FDualStructId Id = GUE.Factories->Fields.Get(Src.Field);
	Dst.AddStruct(MemberIds[M::Property], Id, SaveStruct(Src.Field, Id, Ctx));
}

void FStructChildPropertyBinding::Load(FStructChildProperty& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	check(Method == ECustomLoadMethod::Assign);
	FMemberLoader Members(Src);

	FName ClassName;
	LoadStruct(&ClassName, Members.GrabStruct());
	Dst.Field = FField::Construct(ClassName, Dst.Owner, FName());
	check(Dst.Field);
	LoadStruct(Dst.Field, Members.GrabStruct());
	check(!Members.HasMore());
}

enum class EStructDefaultInstanceKind : uint8 { None, UserDefinedStruct, Class };

struct FUserDefinedStructDefaultInstanceBinding : ICustomBinding
{
	const FDualStructId StructId;

	explicit FUserDefinedStructDefaultInstanceBinding(const UUserDefinedStruct* Struct)
		: StructId(GUE.DynamicIds.GetStruct(Struct))
	{}

	FStructDeclarationPtr Declare(FBindId DefaultInstanceId)
	{
		return UE::Ness::Declare(FSoleMemberSpec(LowerCast(DefaultInstanceId), GUE.Members.DefaultStructInstance, FMemberSpec(StructId)));
	}

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		const UUserDefinedStruct* UserDefinedStruct = static_cast<const UUserDefinedStruct*>(Src);
		if (!ensure(UserDefinedStruct->Status == UDSS_UpToDate))
		{
			return;
		}
		
		const uint8* DefaultInstance = UserDefinedStruct->GetDefaultInstance();
		check(DefaultInstance);
		Dst.AddStruct(GUE.Members.DefaultStructInstance, StructId, SaveStruct(DefaultInstance, StructId, Ctx));
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		UUserDefinedStruct* UserDefinedStruct = static_cast<UUserDefinedStruct*>(Dst);
		if (!ensure(UserDefinedStruct->Status == UDSS_UpToDate))
		{
			return;
		}

		using namespace UUserDefinedStruct_Private;
		check(Method == ECustomLoadMethod::Assign);
		FMemberLoader Members(Src);
		check(Members.PeekName() == GUE.Members.DefaultStructInstance);

		FUserStructOnScopeIgnoreDefaults& DefaultInstance = (*UserDefinedStruct).*_DefaultStructInstance;
		check(!DefaultInstance.IsValid());
		DefaultInstance.Recreate(UserDefinedStruct);
		check(DefaultInstance.IsValid());
		LoadStruct(DefaultInstance.GetStructMemory(), Members.GrabStruct());

		UserDefinedStruct->UpdateStructFlags();
#if WITH_EDITOR
		if (UserDefinedStruct->EditorData)
		{
			if (UUserDefinedStructEditorDataBase* UserDefinedStructEditorData = Cast<UUserDefinedStructEditorDataBase>(UserDefinedStruct->EditorData))
			{
				UserDefinedStructEditorData->ReinitializeDefaultInstance();
			}
		}
#endif
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override
	{
		return A != B;
	}
};

struct FClassDefaultInstanceBinding final : ICustomBinding
{
	FStructDeclarationPtr Declare(FBindId DefaultInstanceId)
	{
		return UE::Ness::Declare(FSoleMemberSpec(LowerCast(DefaultInstanceId), GUE.Members.ClassDefaultObject, FMemberSpec(GUE.Structs.ObjectPtr)));
	}

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		using namespace UClass_Private;
		const UClass* Class = static_cast<const UClass*>(Src);
		Dst.AddStruct(GUE.Members.ClassDefaultObject, GUE.Structs.ObjectPtr, SaveStruct(&((*Class).*_ClassDefaultObject), GUE.Structs.ObjectPtr, Ctx));
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		check(Method == ECustomLoadMethod::Assign);
		FMemberLoader Members(Src);
		check(Members.PeekName() == GUE.Members.ClassDefaultObject);

		using namespace UClass_Private;
		UClass* Class = static_cast<UClass*>(Dst);
		LoadStruct(&((*Class).*_ClassDefaultObject), Members.GrabStruct());
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override
	{
		return A != B;
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

FPropertyBagContainerTypesBinding::FPropertyBagContainerTypesBinding(TPropertySpecifier<1>& Spec)
: ContainerTypeEnumId(GUE.Names.IndexEnum({ GUE.Scopes.CoreUObject, GUE.Names.MakeTypename("EPropertyBagContainerType") }))
, MemberIds{FUEIds::IndexMember("Types")}
{
	Spec.Members[0] = DefaultRangeOf(Specify<EPropertyBagContainerType>(ContainerTypeEnumId));
}

void FPropertyBagContainerTypesBinding::Save(FMemberBuilder& Dst, const FPropertyBagContainerTypes& Src, const FPropertyBagContainerTypes* /*Default*/, const FSaveContext& Ctx) const
{
	if (Src.Num() > 0)
	{
		Dst.AddRange(MemberIds[0], BuildEnumRange(Ctx.Scratch, ContainerTypeEnumId, MakeArrayView(Src.begin(), static_cast<int32>(Src.Num()))));
	}
}

void FPropertyBagContainerTypesBinding::Load(FPropertyBagContainerTypes& Dst, FStructLoadView Src, ECustomLoadMethod) const
{
	Dst.Reset();

	FMemberLoader It(Src);
	if (It.HasMore())
	{
		check(It.PeekName() == MemberIds[0]);
		for (EPropertyBagContainerType Type : It.GrabRange().AsLeaves().As<EPropertyBagContainerType>())
		{
			Dst.Add(Type);
		}
	}
	check(!It.HasMore());
}

bool FPropertyBagContainerTypesBinding::Diff(const FPropertyBagContainerTypes& A, const FPropertyBagContainerTypes& B, const FBindContext&)
{
	return !(A == B);
}

static EStructDefaultInstanceKind GetStructDefaultInstanceKind(const UStruct* Struct)
{
	if (const UUserDefinedStruct* UDS = Cast<UUserDefinedStruct>(Struct))
	{
		return EStructDefaultInstanceKind::UserDefinedStruct;
	}
	else if (const UClass* Class = Cast<UClass>(Struct))
	{
		return EStructDefaultInstanceKind::Class;
	}
	return EStructDefaultInstanceKind::None;
}

bool HasStructDefaultInstance(const UStruct* Struct)
{
	return GetStructDefaultInstanceKind(Struct) != EStructDefaultInstanceKind::None;
}

void BindStructDefaultInstance(const UStruct* Struct)
{
	const FBindId DefaultInstanceId = GUE.Names.IndexBindId(IndexStructDefaultInstance(Struct));
	if (GUE.Customs.FindStruct(DefaultInstanceId))
	{
		return;
	}

	switch (GetStructDefaultInstanceKind(Struct))
	{
	case EStructDefaultInstanceKind::Class:
		{
			static FClassDefaultInstanceBinding ClassDefaultInstanceBinding;
			GUE.Customs.BindStruct(DefaultInstanceId, ClassDefaultInstanceBinding, ClassDefaultInstanceBinding.Declare(DefaultInstanceId), {});
		}
		break;
	case EStructDefaultInstanceKind::UserDefinedStruct:
		{
			// Todo: Ownership / memory leak
			FUserDefinedStructDefaultInstanceBinding* Leak = new FUserDefinedStructDefaultInstanceBinding(Cast<UUserDefinedStruct>(Struct));
			GUE.Customs.BindStruct(DefaultInstanceId, *Leak, Leak->Declare(DefaultInstanceId), {});
		}
		break;
	default:
		break;
	}
}

void CacheParametricProperties(const UStruct* Struct)
{
	// Only parametric FProperty schemas (e.g. ArrayProperty<BoolProperty>) are bound on demand, the rest at startup
	for (const FField* Child = Struct->ChildProperties; Child; Child = Child->Next)
	{
		GUE.Factories->Fields.Bind(Child);
	}
}

} // namespace UE::Ness

////////////////////////////////////////////////////////////////////////////////////////////////
