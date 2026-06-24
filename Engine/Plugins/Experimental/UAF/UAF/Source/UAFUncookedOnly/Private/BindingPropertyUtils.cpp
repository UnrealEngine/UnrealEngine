// Copyright Epic Games, Inc. All Rights Reserved.

#include "BindingPropertyUtils.h"

#include "AnimNextFunctionReference.h"
#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Class.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/UnrealType.h"

namespace UE::UAF::UncookedOnly
{
const FBindableValueBase* FUAFBindingSite::GetOwningBindable() const
{
	return OwningBindable;
}

TOptional<EUAFBindingSourceType> FUAFBindingSite::GetBindingType() const
{
	if (OwningBindable != nullptr)
	{
		if (const FUAFPropertyBinding* Binding = OwningBindable->GetBinding())
		{
			return Binding->SourceType;
		}
	}
	return {};
}

namespace
{
	// Bounds recursion into a bindable's binding (stored as a non-UPROPERTY TUniquePtr); guards cyclic data.
	constexpr int32 MaxVisitDepth = 16;
}

// Reports a match at this struct; for bindables, also recurses into the off-UPROPERTY TUniquePtr binding that reflection cannot reach.
void BindingPropertyUtils::HandleBindingProperty(const UStruct* InStructType, const void* InStructMemory, const UStruct* InMatchType, const FBindableVisitor& InVisit, const FUAFBindingSite& InSite, int32 InDepth)
{
	if (InStructType == nullptr || InStructMemory == nullptr)
	{
		return;
	}

	if (InStructType->IsChildOf(FBindableValueBase::StaticStruct()))
	{
		if (InStructType->IsChildOf(InMatchType))
		{
			InVisit(InStructMemory, InSite);
		}

		const FBindableValueBase& Bindable = *static_cast<const FBindableValueBase*>(InStructMemory);
		if (const FUAFPropertyBinding* Binding = Bindable.GetBinding())
		{
			FUAFBindingSite ChildSite = InSite;
			ChildSite.OwningBindable = &Bindable;
			ChildSite.BindableType = Cast<UScriptStruct>(InStructType);
			VisitStruct(FUAFPropertyBinding::StaticStruct(), Binding, InMatchType, InVisit, ChildSite, InDepth + 1);
		}
	}
	else if ((InStructType == FAnimNextFunctionReference::StaticStruct() || InStructType == FUAFPropertyBinding::StaticStruct())
				&& InStructType->IsChildOf(InMatchType))
	{
		InVisit(InStructMemory, InSite);
	}
}

void BindingPropertyUtils::VisitStruct(const UStruct* InStructType, const void* InStructMemory, const UStruct* InMatchType, const FBindableVisitor& InVisit, const FUAFBindingSite& InSite, int32 InDepth)
{
	if (InStructType == nullptr || InStructMemory == nullptr || InDepth > MaxVisitDepth)
	{
		return;
	}

	// FPropertyVisitor only descends children; report the struct value itself here.
	HandleBindingProperty(InStructType, InStructMemory, InMatchType, InVisit, InSite, InDepth);

	// Function refs are treated as leaves — nothing inside that matches any binding type.
	if (InStructType == FAnimNextFunctionReference::StaticStruct())
	{
		return;
	}

	InStructType->Visit(const_cast<void*>(InStructMemory),
		[&InMatchType, &InVisit, &InSite, InDepth](const FPropertyVisitorContext& Context) -> EPropertyVisitorControlFlow
		{
			const FProperty* Property = Context.Path.Top().Property;
			const void* Data = Context.Data.PropertyData;

			// Skip traversal of object/interface properties
			if (CastField<FObjectPropertyBase>(Property) || CastField<FInterfaceProperty>(Property))
			{
				return EPropertyVisitorControlFlow::StepOver;
			}

			// Guard against _highly unlikely_ cyclical properties
			if (Context.Path.Num() > MaxVisitDepth)
			{
				return EPropertyVisitorControlFlow::StepOver;
			}

			const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
			if (StructProperty == nullptr || Data == nullptr)
			{
				return EPropertyVisitorControlFlow::StepInto;
			}

			if (StructProperty->Struct == FAnimNextFunctionReference::StaticStruct())
			{
				HandleBindingProperty(StructProperty->Struct, Data, InMatchType, InVisit, InSite, InDepth);
				return EPropertyVisitorControlFlow::StepOver; // a reference is a leaf
			}

			// BindableValue its binding is stored a TUniquePtr so needs explicit handling
			if (StructProperty->Struct->IsChildOf(FBindableValueBase::StaticStruct()))
			{
				HandleBindingProperty(StructProperty->Struct, Data, InMatchType, InVisit, InSite, InDepth);
				return EPropertyVisitorControlFlow::StepInto;
			}

			if (StructProperty->Struct == TBaseStructure<FInstancedStruct>::Get())
			{
				// Handle FInstancedStruct explicitly as it might be a InMatchType, otherwise FPropertyVisitor only steps into the structs properties
				const FInstancedStruct& Instanced = *static_cast<const FInstancedStruct*>(Data);
				HandleBindingProperty(Instanced.GetScriptStruct(), Instanced.GetMemory(), InMatchType, InVisit, InSite, InDepth);
				return EPropertyVisitorControlFlow::StepInto;
			}

			return EPropertyVisitorControlFlow::StepInto;
		});
}

void BindingPropertyUtils::Visit(const UObject& InObject, const UStruct* InMatchType, FBindableVisitor InVisitor)
{
	if (InMatchType != nullptr)
	{
		VisitStruct(InObject.GetClass(), &InObject, InMatchType, InVisitor, FUAFBindingSite(), 0);
	}
}

void BindingPropertyUtils::Visit(const FInstancedStruct& InInstancedStruct, const UStruct* InMatchType, FBindableVisitor InVisitor)
{
	if (InMatchType != nullptr)
	{
		VisitStruct(InInstancedStruct.GetScriptStruct(), InInstancedStruct.GetMemory(), InMatchType, InVisitor, FUAFBindingSite(), 0);
	}
}

}
