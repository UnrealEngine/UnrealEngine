// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateCachedBindingData.h"
#include "EdGraphSchema_K2.h"
#include "IPropertyAccessEditor.h"
#include "Kismet2/StructureEditorUtils.h"
#include "Misc/EnumerateRange.h"
#include "PropertyBindingBindableStructDescriptor.h"
#include "PropertyBindingDataView.h"
#include "SceneStateBindingDesc.h"
#include "SceneStateBlueprintPropertyReference.h"
#include "SceneStatePropertyReference.h"
#include "SceneStatePropertyReferenceMetadata.h"
#include "SceneStatePropertyReferenceUtils.h"
#include "StructUtils/UserDefinedStruct.h"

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

bool FSceneStateCachedBindingData::GetPinTypeAndIconForProperty(const FProperty& InProperty, FPropertyBindingDataView InTargetDataView, FEdGraphPinType& OutPinType, const FSlateBrush*& OutIconBrush) const
{
	if (UE::SceneState::IsPropertyReference(&InProperty) && InTargetDataView.IsValid())
	{
		// Use internal type to construct PinType if it's property of PropertyRef type.
		TArray<FPropertyBindingPathIndirection> TargetIndirections;
		if (ensure(GetTargetPath().ResolveIndirectionsWithValue(InTargetDataView, TargetIndirections)))
		{
			OutPinType = GetPropertyReferencePinType(&InProperty, TargetIndirections.Last().GetPropertyAddress());
		}
		OutIconBrush = FAppStyle::GetBrush("Kismet.Tabs.Variables");
		return true;
	}
	return false;
}

bool FSceneStateCachedBindingData::IsPropertyReference(const FProperty& InProperty)
{
	return UE::SceneState::IsPropertyReference(&InProperty);
}

void FSceneStateCachedBindingData::UpdateSourcePropertyPath(TConstStructView<FPropertyBindingBindableStructDescriptor> InDescriptor, const FPropertyBindingPath& InSourcePath, FString& OutString)
{
	const FPropertyBindingBindableStructDescriptor* Descriptor = InDescriptor.GetPtr();
	if (!Descriptor || !Descriptor->Struct)
	{
		return;
	}

	TArray<FPropertyBindingPathIndirection> Indirections;
	if (!InSourcePath.ResolveIndirections(Descriptor->Struct, Indirections))
	{
		return;
	}

	FStringBuilderBase Result;
	for (TEnumerateRef<const FPropertyBindingPathSegment> Segment : EnumerateRange(InSourcePath.GetSegments()))
	{
		const int32 SegmentIndex = Segment.GetIndex();

		const FPropertyBindingPathIndirection* Indirection = Indirections.FindByPredicate(
			[SegmentIndex](const FPropertyBindingPathIndirection& InIndirection)
			{
				return InIndirection.GetPathSegmentIndex() == SegmentIndex;
			});

		if (!ensure(Indirection))
		{
			return;
		}

		if (SegmentIndex > 0)
		{
			Result += TEXT(".");
		}

		if (const UUserDefinedStruct* CurrentUserDefinedStruct = Cast<const UUserDefinedStruct>(Indirection->GetContainerStruct()))
		{
			const FString FriendlyName = FStructureEditorUtils::GetVariableFriendlyNameForProperty(CurrentUserDefinedStruct, Indirection->GetProperty());
			if (!FriendlyName.IsEmpty())
			{
				Result += FriendlyName;
			}
			else
			{
				Result += Segment->GetName().ToString();
			}
		}
		else
		{
			Result += Segment->GetName().ToString();
		}

		if (Segment->GetArrayIndex() >= 0)
		{
			Result += FString::Printf(TEXT("[%d]"), Segment->GetArrayIndex());
		}
	}

	OutString = Result.ToString();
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
		void* PropertyRefAddress = nullptr;

		// Passed in InProperty comes from GetPropertyHandle
		if (const IPropertyHandle* PropertyRefHandle = GetPropertyHandle())
		{
			PropertyRefHandle->GetValueData(PropertyRefAddress);
		}

		TArray<FEdGraphPinType, TInlineAllocator<1>> PropertyReferenceInfo = GetPropertyReferencePinTypes(&InProperty, PropertyRefAddress);
		OutPropertyInfoOverrides.Reserve(OutPropertyInfoOverrides.Num() + PropertyReferenceInfo.Num());

		for (const FEdGraphPinType& PinType : PropertyReferenceInfo)
		{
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
		bOutAreCompatible = UE::SceneState::IsPropertyReferenceCompatible(InTargetProperty, InTargetPropertyValue, InSourceProperty, InSourcePropertyValue);
		return true;
	}
	return false;
}

} // UE::SceneState::Editor

#undef LOCTEXT_NAMESPACE
