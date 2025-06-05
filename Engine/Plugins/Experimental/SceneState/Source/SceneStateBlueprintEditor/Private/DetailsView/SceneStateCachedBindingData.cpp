// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateCachedBindingData.h"
#include "EdGraphSchema_K2.h"
#include "IPropertyAccessEditor.h"
#include "PropertyBindingDataView.h"
#include "SceneStateBindingDesc.h"
#include "SceneStatePropertyReference.h"
#include "SceneStatePropertyReferenceMetadata.h"
#include "SceneStatePropertyReferenceUtils.h"

#define LOCTEXT_NAMESPACE "SceneStateCachedBindingData"

namespace UE::SceneState::Editor
{

void FSceneStateCachedBindingData::UpdatePropertyReferenceTooltip(const FProperty& InProperty, FTextBuilder& InOutTextBuilder) const
{
	if (InProperty.HasMetaData(Metadata::IsRefToArray))
	{
		InOutTextBuilder.AppendLineFormat(LOCTEXT("PropertyRefBindingTooltipArray", "Supported types are Array of {0}")
			, FText::FromString(InProperty.GetMetaData(Metadata::RefType)));
	}
	else
	{
		InOutTextBuilder.AppendLineFormat(LOCTEXT("PropertyRefBindingTooltip", "Supported types are {0}")
			, FText::FromString(InProperty.GetMetaData(Metadata::RefType)));

		if (InProperty.HasMetaData(Metadata::CanRefToArray))
		{
			InOutTextBuilder.AppendLine(LOCTEXT("PropertyRefBindingTooltipCanSupportArray", "Supports Arrays"));
		}
	}
}

bool FSceneStateCachedBindingData::GetPinTypeAndIconForProperty(const FProperty& InProperty, FPropertyBindingDataView InTargetDataView, FEdGraphPinType& OutPinType, FName& OutIconName) const
{
	if (UE::SceneState::IsPropertyReference(&InProperty))
	{
		OutPinType = GetPropertyReferencePinType(&InProperty);
		OutIconName = TEXT("Kismet.Tabs.Variables");
		return true;
	}
	return false;
}

bool FSceneStateCachedBindingData::IsPropertyReference(const FProperty& InProperty)
{
	return UE::SceneState::IsPropertyReference(&InProperty);
}

void FSceneStateCachedBindingData::AddPropertyInfoOverride(const FProperty& InProperty, TArray<TSharedPtr<const UE::PropertyBinding::FPropertyInfoOverride>>& OutPropertyInfoOverrides) const
{
	const FStructProperty* StructProperty = CastField<const FStructProperty>(&InProperty);
	if (!StructProperty || !StructProperty->Struct)
	{
		return;
	}

	// Add the PropertyRef property type with its RefType
	if (StructProperty->Struct->IsChildOf<FSceneStatePropertyReference>())
	{
		TArray<FEdGraphPinType, TInlineAllocator<1>> PinTypes = GetPropertyReferencePinTypes(&InProperty);

		// If Property supports Arrays, add the Array version of these pin types
		const bool bCanRefToArray = GetPropertyHandle()->HasMetaData(Metadata::CanRefToArray);

		OutPropertyInfoOverrides.Reserve(OutPropertyInfoOverrides.Num() + PinTypes.Num());

		for (FEdGraphPinType& PinType : PinTypes)
		{
			if (bCanRefToArray)
			{
				PinType.ContainerType = EPinContainerType::Array;
			}


			TSharedRef<UE::PropertyBinding::FPropertyInfoOverride> PropertyInfoOverride = MakeShared<UE::PropertyBinding::FPropertyInfoOverride>();
			PropertyInfoOverride->PinType = PinType;

			FString TypeName;
			if (UObject* SubCategoryObject = PinType.PinSubCategoryObject.Get())
			{
				TypeName = SubCategoryObject->GetName();
			}
			else
			{
				TypeName = PinType.PinCategory.ToString() + TEXT(" ") + PinType.PinSubCategory.ToString();
			}

			PropertyInfoOverride->TypeNameText = FText::FromString(TypeName);
			OutPropertyInfoOverrides.Emplace(MoveTemp(PropertyInfoOverride));
		}
	}
}

bool FSceneStateCachedBindingData::DeterminePropertiesCompatibilityInternal(const FProperty* InSourceProperty, const FProperty* InTargetProperty, const void* InSourcePropertyValue, const void* InTargetPropertyValue, bool& bOutAreCompatible) const
{
	if (UE::SceneState::IsPropertyReference(InTargetProperty))
	{
		bOutAreCompatible = UE::SceneState::IsPropertyReferenceCompatible(InTargetProperty, InSourceProperty);
		return true;
	}
	return false;
}

} // UE::SceneState::Editor

#undef LOCTEXT_NAMESPACE
