// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeBindingQuery.h"

#include "PropertyBindingPath.h"
#include "PropertyBindingBindingCollectionOwner.h"
#include "StateTreeAnyEnum.h"
#include "StateTreeCompiler.h"
#include "StateTreeDelegate.h"
#include "StateTreeNodeBase.h"
#include "StateTreePropertyRef.h"
#include "StateTreePropertyRefHelpers.h"
#include "StateTreeState.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/SharedStruct.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StateTreeBindingQuery)

#define LOCTEXT_NAMESPACE "StateTreeEditor"

namespace UE::StateTree::Editor::Bindings
{

bool IsDelegateDispatcherProperty(const FProperty* InProperty)
{
	if (const FStructProperty* StructProperty = CastField<FStructProperty>(InProperty))
	{
		return StructProperty->Struct == FStateTreeDelegateDispatcher::StaticStruct();
	}

	return false;
}

bool IsDelegateListenerProperty(const FProperty* InProperty)
{
	if (const FStructProperty* StructProperty = CastField<FStructProperty>(InProperty))
	{
		return StructProperty->Struct == FStateTreeDelegateListener::StaticStruct()
			|| StructProperty->Struct == FStateTreeTransitionDelegateListener::StaticStruct();
	}

	return false;
}

namespace Private
{

const FLazyName AllowAnyBindingName(TEXT("AllowAnyBinding"));

FStateTreeBindingCompatibilityResult MakePropertyCompatibilityResult(
	const EPropertyCompatibility InCompatibility,
	const FProperty& InSourceProperty,
	const FProperty& InTargetProperty,
	const bool bExplainIncompatibility)
{
	if (InCompatibility != EPropertyCompatibility::Incompatible)
	{
		return FStateTreeBindingCompatibilityResult::MakeCompatible(InCompatibility);
	}

	if (!bExplainIncompatibility)
	{
		return {};
	}

	return FStateTreeBindingCompatibilityResult::MakeIncompatible(FText::Format(
		LOCTEXT("BindingPropertyTypesIncompatible", "'{0}' ({1}) cannot be copied into '{2}' ({3})."),
		InSourceProperty.GetDisplayNameText(), FText::AsCultureInvariant(InSourceProperty.GetCPPType()),
		InTargetProperty.GetDisplayNameText(), FText::AsCultureInvariant(InTargetProperty.GetCPPType())));
}

/** Node struct values can be swapped at runtime, so a binding may not point through one. */
bool IsNodeStructProperty(const FProperty* InProperty, const void* InValue)
{
	const FStructProperty* StructProperty = CastField<FStructProperty>(InProperty);
	if (StructProperty == nullptr)
	{
		return false;
	}

	const UScriptStruct* Struct = StructProperty->Struct;
	if (InValue != nullptr)
	{
		if (StructProperty->Struct == TBaseStructure<FInstancedStruct>::Get())
		{
			Struct = static_cast<const FInstancedStruct*>(InValue)->GetScriptStruct();
		}
		else if (StructProperty->Struct == TBaseStructure<FSharedStruct>::Get())
		{
			Struct = static_cast<const FSharedStruct*>(InValue)->GetScriptStruct();
		}
	}

	return Struct != nullptr && Struct->IsChildOf<FStateTreeNodeBase>();
}

bool ResolvePath(
	const IPropertyBindingBindingCollectionOwner& InBindingsOwner,
	const FPropertyBindingPath& InPath,
	FPropertyBindingDataView& OutDataView,
	TArray<FPropertyBindingPathIndirection>& OutIndirections,
	FString* OutError)
{
	if (!InBindingsOwner.GetBindingDataViewByID(InPath.GetStructID(), OutDataView))
	{
		if (OutError != nullptr)
		{
			*OutError = FString::Printf(TEXT("No data found for ID %s."), *LexToString(InPath.GetStructID()));
		}

		return false;
	}

	return InPath.ResolveIndirectionsWithValue(OutDataView, OutIndirections, OutError, /*bHandleRedirects*/ true);
}

} // namespace Private

FStateTreeEditorResult CanBeBindingTarget(const IPropertyBindingBindingCollectionOwner& InBindingsOwner, const FPropertyBindingPath& InTargetPath)
{
	FString ResolveError;
	FPropertyBindingDataView DataView;
	TArray<FPropertyBindingPathIndirection> Indirections;
	if (!Private::ResolvePath(InBindingsOwner, InTargetPath, DataView, Indirections, &ResolveError))
	{
		return FStateTreeEditorResult::MakeFailure(FText::AsCultureInvariant(ResolveError));
	}

	if (Indirections.IsEmpty())
	{
		return FStateTreeEditorResult::MakeFailure(
			LOCTEXT("BindingTargetIsStruct", "The path points at a struct rather than a property."));
	}

	// The ID-bearing property handle represents the first property in the path, not its leaf.
	const FProperty* RootProperty = Indirections[0].GetProperty();
	const bool bIsPropertyRef = PropertyRefHelpers::IsPropertyRef(*RootProperty);
	const bool bIsDelegateListener = IsDelegateListenerProperty(RootProperty);

	// Property refs and listeners do not depend on a node definition's value staying constant.
	if (!bIsPropertyRef && !bIsDelegateListener)
	{
		if (DataView.GetStruct()->IsChildOf<FStateTreeNodeBase>())
		{
			return FStateTreeEditorResult::MakeFailure(
				LOCTEXT("BindingTargetOnNodeStruct", "Node definition properties only support property reference and delegate listener bindings."));
		}

		for (const FPropertyBindingPathIndirection& Indirection : Indirections)
		{
			const void* PropertyValue = Indirection.GetContainerAddress() != nullptr ? Indirection.GetPropertyAddress() : nullptr;
			if (Private::IsNodeStructProperty(Indirection.GetProperty(), PropertyValue))
			{
				return FStateTreeEditorResult::MakeFailure(FText::Format(
					LOCTEXT("BindingTargetBehindNodeStruct", "'{0}' is reached through a node struct, whose value is not constant at runtime."),
					FText::AsCultureInvariant(InTargetPath.ToString())));
			}
		}
	}

	const EStateTreePropertyUsage Usage = UE::StateTree::GetUsageFromMetaData(RootProperty);
	if (Usage == EStateTreePropertyUsage::Input || Usage == EStateTreePropertyUsage::Context)
	{
		if (InTargetPath.NumSegments() != 1)
		{
			return FStateTreeEditorResult::MakeFailure(FText::Format(
				LOCTEXT("BindingTargetNotTopLevel", "'{0}' is a property with usage {1}, which can only be bound at the top level."),
				FText::AsCultureInvariant(InTargetPath.ToString()), UEnum::GetDisplayValueAsText(Usage)));
		}
	}

	return FStateTreeEditorResult::MakeSuccess();
}

namespace Private
{

FStateTreeBindingCompatibilityResult EvaluatePropertiesCompatibility(
	const FProperty& InSourceProperty,
	const FProperty& InTargetProperty,
	const void* InSourceValue,
	const void* InTargetValue,
	const bool bExplainIncompatibility)
{
	if (const FStructProperty* TargetStructProperty = CastField<FStructProperty>(&InTargetProperty))
	{
		// FStateTreeAnyEnum is a struct that stands in for an enum, and which enum it accepts depends
		// on its value, so it cannot be settled by GetPropertyCompatibility on type alone.
		if (TargetStructProperty->Struct == FStateTreeAnyEnum::StaticStruct())
		{
			const bool bAllowAnyBinding = InTargetProperty.HasMetaData(Private::AllowAnyBindingName);
			if (InTargetValue == nullptr)
			{
				if (!bExplainIncompatibility)
				{
					return {};
				}

				return FStateTreeBindingCompatibilityResult::MakeIncompatible(FText::Format(
					LOCTEXT("BindingEnumValueUnavailable", "Cannot check '{0}' because its enum value is unavailable."),
					InTargetProperty.GetDisplayNameText()));
			}

			const FStateTreeAnyEnum* TargetAnyEnum = static_cast<const FStateTreeAnyEnum*>(InTargetValue);
			auto CheckEnumCompatibility = [bAllowAnyBinding, TargetAnyEnum, &InTargetProperty, bExplainIncompatibility](const UEnum* InSourceEnum)
			{
				if (bAllowAnyBinding || TargetAnyEnum->Enum == InSourceEnum)
				{
					return FStateTreeBindingCompatibilityResult::MakeCompatible();
				}

				if (!bExplainIncompatibility)
				{
					return FStateTreeBindingCompatibilityResult();
				}

				const FText SourceEnumName = InSourceEnum
					? FText::AsCultureInvariant(InSourceEnum->GetName())
					: LOCTEXT("BindingEnumUnset", "unset");
				const FText TargetEnumName = TargetAnyEnum->Enum
					? FText::AsCultureInvariant(TargetAnyEnum->Enum->GetName())
					: LOCTEXT("BindingEnumUnset", "unset");
				return FStateTreeBindingCompatibilityResult::MakeIncompatible(FText::Format(
					LOCTEXT("BindingEnumMismatch", "Enum '{0}' cannot bind to '{1}', which expects enum '{2}'."),
					SourceEnumName, InTargetProperty.GetDisplayNameText(), TargetEnumName));
			};

			if (const FByteProperty* SourceByteProperty = CastField<FByteProperty>(&InSourceProperty))
			{
				if (UEnum* Enum = SourceByteProperty->GetIntPropertyEnum())
				{
					return CheckEnumCompatibility(Enum);
				}
			}
			else if (const FEnumProperty* SourceEnumProperty = CastField<FEnumProperty>(&InSourceProperty))
			{
				return CheckEnumCompatibility(SourceEnumProperty->GetEnum());
			}
		}
		else if (TargetStructProperty->Struct == FStateTreeStructRef::StaticStruct())
		{
			FString BaseStructName;
			const UScriptStruct* TargetBaseStruct = Compiler::GetBaseStructFromMetaData(&InTargetProperty, BaseStructName);

			if (const FStructProperty* SourceStructProperty = CastField<FStructProperty>(&InSourceProperty))
			{
				const UScriptStruct* SourceStruct = SourceStructProperty->Struct;
				if (SourceStruct == TBaseStructure<FStateTreeStructRef>::Get())
				{
					FString SourceBaseStructName;
					SourceStruct = Compiler::GetBaseStructFromMetaData(SourceStructProperty, SourceBaseStructName);
				}

				if (SourceStruct != nullptr && TargetBaseStruct != nullptr && SourceStruct->IsChildOf(TargetBaseStruct))
				{
					return FStateTreeBindingCompatibilityResult::MakeCompatible();
				}

				if (!bExplainIncompatibility)
				{
					return {};
				}

				if (TargetBaseStruct == nullptr)
				{
					return FStateTreeBindingCompatibilityResult::MakeIncompatible(FText::Format(
						LOCTEXT("BindingTargetBaseStructUnavailable", "Cannot resolve the base struct for reference '{0}'."),
						InTargetProperty.GetDisplayNameText()));
				}

				if (SourceStruct == nullptr)
				{
					return FStateTreeBindingCompatibilityResult::MakeIncompatible(FText::Format(
						LOCTEXT("BindingSourceBaseStructUnavailable", "Cannot resolve the source struct for '{0}'."),
						InSourceProperty.GetDisplayNameText()));
				}

				return FStateTreeBindingCompatibilityResult::MakeIncompatible(FText::Format(
					LOCTEXT("BindingStructRefMismatch", "Struct '{0}' is not derived from '{1}', required by reference '{2}'."),
					FText::AsCultureInvariant(SourceStruct->GetName()),
					FText::AsCultureInvariant(TargetBaseStruct->GetName()), InTargetProperty.GetDisplayNameText()));
			}
		}
		else if (PropertyRefHelpers::IsPropertyRef(*TargetStructProperty))
		{
			if (InTargetValue == nullptr)
			{
				if (!bExplainIncompatibility)
				{
					return {};
				}

				return FStateTreeBindingCompatibilityResult::MakeIncompatible(FText::Format(
					LOCTEXT("BindingPropertyRefValueUnavailable", "Cannot check '{0}' because its property-reference value is unavailable."),
					InTargetProperty.GetDisplayNameText()));
			}

			if (PropertyRefHelpers::IsPropertyRefCompatibleWithProperty(*TargetStructProperty, InSourceProperty, InTargetValue, InSourceValue))
			{
				return FStateTreeBindingCompatibilityResult::MakeCompatible();
			}

			if (!bExplainIncompatibility)
			{
				return {};
			}

			return FStateTreeBindingCompatibilityResult::MakeIncompatible(FText::Format(
				LOCTEXT("BindingPropertyRefMismatch", "'{0}' ({1}) does not match the reference type declared by '{2}'."),
				InSourceProperty.GetDisplayNameText(), FText::AsCultureInvariant(InSourceProperty.GetCPPType()),
				InTargetProperty.GetDisplayNameText()));
		}
		else if (IsDelegateListenerProperty(TargetStructProperty))
		{
			if (IsDelegateDispatcherProperty(&InSourceProperty))
			{
				return FStateTreeBindingCompatibilityResult::MakeCompatible();
			}

			if (!bExplainIncompatibility)
			{
				return {};
			}

			return FStateTreeBindingCompatibilityResult::MakeIncompatible(FText::Format(
				LOCTEXT("BindingDelegateDispatcherRequired", "Listener '{0}' requires a delegate dispatcher; '{1}' is not a dispatcher."),
				InTargetProperty.GetDisplayNameText(), InSourceProperty.GetDisplayNameText()));
		}
	}

	return Private::MakePropertyCompatibilityResult(
		UE::PropertyBinding::GetPropertyCompatibility(&InSourceProperty, &InTargetProperty), InSourceProperty, InTargetProperty, bExplainIncompatibility);
}

FStateTreeBindingCompatibilityResult EvaluateOutputPropertiesCompatibility(
	const FProperty& InOutputProperty,
	const FProperty& InDestinationProperty,
	const bool bExplainIncompatibility)
{
	auto IsUnsupportedStructType = [](const FProperty& InProperty)
	{
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(&InProperty))
		{
			return StructProperty->Struct->IsChildOf<FStateTreeDelegateDispatcher>()
				|| StructProperty->Struct->IsChildOf<FStateTreeDelegateListener>()
				|| StructProperty->Struct->IsChildOf<FStateTreePropertyRef>();
		}

		return false;
	};

	if (IsUnsupportedStructType(InOutputProperty))
	{
		if (!bExplainIncompatibility)
		{
			return {};
		}

		return FStateTreeBindingCompatibilityResult::MakeIncompatible(FText::Format(
			LOCTEXT("BindingOutputTypeUnsupported", "'{0}' cannot be an output source: delegate and property-reference structs are unsupported."),
			InOutputProperty.GetDisplayNameText()));
	}

	if (IsUnsupportedStructType(InDestinationProperty))
	{
		if (!bExplainIncompatibility)
		{
			return {};
		}

		return FStateTreeBindingCompatibilityResult::MakeIncompatible(FText::Format(
			LOCTEXT("BindingOutputDestinationUnsupported", "'{0}' cannot be an output destination: delegate and property-reference structs are unsupported."),
			InDestinationProperty.GetDisplayNameText()));
	}

	return Private::MakePropertyCompatibilityResult(
		UE::PropertyBinding::GetPropertyCompatibility(&InOutputProperty, &InDestinationProperty), InOutputProperty, InDestinationProperty, bExplainIncompatibility);
}

} // namespace Private

EPropertyCompatibility GetPropertyCompatibility(
	const FProperty& InSourceProperty,
	const FProperty& InTargetProperty,
	const void* InSourceValue,
	const void* InTargetValue)
{
	return Private::EvaluatePropertiesCompatibility(InSourceProperty, InTargetProperty, InSourceValue, InTargetValue, false).Compatibility;
}

EPropertyCompatibility GetOutputPropertyCompatibility(const FProperty& InOutputProperty, const FProperty& InDestinationProperty)
{
	return Private::EvaluateOutputPropertiesCompatibility(InOutputProperty, InDestinationProperty, false).Compatibility;
}

FStateTreeBindingCompatibilityResult ArePropertiesCompatible(
	const FProperty& InSourceProperty,
	const FProperty& InTargetProperty,
	const void* InSourceValue,
	const void* InTargetValue)
{
	return Private::EvaluatePropertiesCompatibility(InSourceProperty, InTargetProperty, InSourceValue, InTargetValue, true);
}

FStateTreeBindingCompatibilityResult AreOutputPropertiesCompatible(const FProperty& InOutputProperty, const FProperty& InDestinationProperty)
{
	return Private::EvaluateOutputPropertiesCompatibility(InOutputProperty, InDestinationProperty, true);
}

} // namespace UE::StateTree::Editor::Bindings

#undef LOCTEXT_NAMESPACE
