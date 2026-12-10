// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialBakeChannelMappingCustomization.h"

#include "MaterialBakeAsset.h"
#include "MaterialBakeValidation.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IMaterialBakingModule.h"
#include "IPropertyUtilities.h"
#include "Materials/MaterialInterface.h"
#include "PropertyHandle.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MaterialBakeChannelMappingCustomization"

namespace
{
	/** Finds the Material of the entry that owns a channel mapping, through the mapping's parent handles. */
	TSharedPtr<IPropertyHandle> FindEntryMaterialHandle(const TSharedRef<IPropertyHandle>& MappingHandle)
	{
		for (TSharedPtr<IPropertyHandle> Parent = MappingHandle->GetParentHandle(); Parent.IsValid(); Parent = Parent->GetParentHandle())
		{
			const FStructProperty* StructProperty = CastField<FStructProperty>(Parent->GetProperty());
			if (StructProperty != nullptr && StructProperty->Struct == FMaterialBakeEntry::StaticStruct())
			{
				return Parent->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMaterialBakeEntry, Material));
			}
		}
		return nullptr;
	}
}

TSharedRef<IPropertyTypeCustomization> UE::MaterialBakeTool::Private::FChannelMappingCustomization::MakeInstance()
{
	return MakeShared<FChannelMappingCustomization>();
}

void UE::MaterialBakeTool::Private::FChannelMappingCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		];
}

void UE::MaterialBakeTool::Private::FChannelMappingCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	SourceHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMaterialBakeChannelMapping, SourceProperty));
	const TSharedPtr<IPropertyHandle> TargetHandles[4] =
	{
		PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMaterialBakeChannelMapping, RTarget)),
		PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMaterialBakeChannelMapping, GTarget)),
		PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMaterialBakeChannelMapping, BTarget)),
		PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMaterialBakeChannelMapping, ATarget))
	};

	if (!SourceHandle.IsValid())
	{
		return;
	}

	MaterialHandle = FindEntryMaterialHandle(PropertyHandle);

	uint8 SourceValue = 0;
	const bool bHasSingleSource = SourceHandle->GetValue(SourceValue) == FPropertyAccess::Success;

	SourceOptions.Reset();
	TSharedPtr<EMaterialProperty> CurrentOption;
	for (int32 Value = 0; Value < MP_MAX; ++Value)
	{
		const EMaterialProperty Property = static_cast<EMaterialProperty>(Value);
		if (IMaterialBakingModule::IsPropertySupported(Property))
		{
			SourceOptions.Add(MakeShared<EMaterialProperty>(Property));
			if (bHasSingleSource && Value == SourceValue)
			{
				CurrentOption = SourceOptions.Last();
			}
		}
	}

	// Keep the property row, rather than adding a custom row, so undo, reset to default and copy/paste still work.
	ChildBuilder.AddProperty(SourceHandle.ToSharedRef())
		.CustomWidget()
		.NameContent()
		[
			SourceHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			SNew(SComboBox<TSharedPtr<EMaterialProperty>>)
			.OptionsSource(&SourceOptions)
			.InitiallySelectedItem(CurrentOption)
			// The value can change without the combo (undo, paste, reset to default), leaving its selection stale, so
			// report every pick, including the item it thinks is selected.
			.ReselectionTriggersOnSelectionChanged(true)
			.OnGenerateWidget(this, &FChannelMappingCustomization::MakeSourceOptionWidget)
			.OnSelectionChanged(this, &FChannelMappingCustomization::OnSourceSelected)
			[
				SNew(STextBlock)
				.Text(this, &FChannelMappingCustomization::GetSourceLabel)
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
		];

	// The rows shown depend on the source property, so rebuild them when it changes.
	const TWeakPtr<IPropertyUtilities> WeakUtilities = CustomizationUtils.GetPropertyUtilities();
	SourceHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([WeakUtilities]()
	{
		if (const TSharedPtr<IPropertyUtilities> Utilities = WeakUtilities.Pin())
		{
			Utilities->ForceRefresh();
		}
	}));

	// With several mappings selected that have different sources, show every row.
	const bool bSingleValue = bHasSingleSource && UMaterialBakeAsset::IsSingleValueProperty(static_cast<EMaterialProperty>(SourceValue));

	if (bSingleValue)
	{
		if (TargetHandles[0].IsValid())
		{
			ChildBuilder.AddProperty(TargetHandles[0].ToSharedRef())
				.DisplayName(LOCTEXT("ValueTargetName", "Value written to Texture Channel"))
				.ToolTip(LOCTEXT("ValueTargetTooltip", "Texture channel this property's value is written to. To write the value to several channels, add a mapping per channel."));
		}
		return;
	}

	for (const TSharedPtr<IPropertyHandle>& TargetHandle : TargetHandles)
	{
		if (TargetHandle.IsValid())
		{
			ChildBuilder.AddProperty(TargetHandle.ToSharedRef());
		}
	}
}

const UMaterialInterface* UE::MaterialBakeTool::Private::FChannelMappingCustomization::GetNamingMaterial() const
{
	// With several entries selected that have different materials, there's no single set of pin names to use.
	UObject* Material = nullptr;
	if (!MaterialHandle.IsValid() || MaterialHandle->GetValue(Material) != FPropertyAccess::Success)
	{
		return nullptr;
	}
	return Cast<UMaterialInterface>(Material);
}

FText UE::MaterialBakeTool::Private::FChannelMappingCustomization::GetSourceLabel() const
{
	uint8 SourceValue = 0;
	switch (SourceHandle->GetValue(SourceValue))
	{
		case FPropertyAccess::Success:
			return UMaterialBakeAsset::GetPropertyDisplayName(static_cast<EMaterialProperty>(SourceValue), GetNamingMaterial());
		case FPropertyAccess::MultipleValues:
			return LOCTEXT("MultipleValues", "Multiple Values");
		default:
			return FText::GetEmpty();
	}
}

bool UE::MaterialBakeTool::Private::FChannelMappingCustomization::IsPropertyUsed(EMaterialProperty Property) const
{
	const UMaterialInterface* Material = GetNamingMaterial();
	return Material == nullptr || IsPropertyUsedByBake(Material, Property);
}

TSharedRef<SWidget> UE::MaterialBakeTool::Private::FChannelMappingCustomization::MakeSourceOptionWidget(TSharedPtr<EMaterialProperty> Option) const
{
	const EMaterialProperty Property = *Option;

	// Unused properties stay selectable: the bake gives their default value, which can still be what's wanted.
	return SNew(STextBlock)
		.Text_Lambda([this, Property]()
		{
			return UMaterialBakeAsset::GetPropertyDisplayName(Property, GetNamingMaterial());
		})
		.ColorAndOpacity_Lambda([this, Property]()
		{
			return IsPropertyUsed(Property) ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground();
		})
		.ToolTipText_Lambda([this, Property]()
		{
			if (IsPropertyUsed(Property))
			{
				return FText::GetEmpty();
			}
			return FText::Format(LOCTEXT("UnusedPropertyTooltip", "This material doesn't use {0} with its blend mode and shading model, so the bake writes the default value."),
				UMaterialBakeAsset::GetPropertyDisplayName(Property, GetNamingMaterial()));
		})
		.Font(IDetailLayoutBuilder::GetDetailFont());
}

void UE::MaterialBakeTool::Private::FChannelMappingCustomization::OnSourceSelected(TSharedPtr<EMaterialProperty> Option, ESelectInfo::Type SelectInfo)
{
	if (!Option.IsValid())
	{
		return;
	}

	// Picking the current value again shouldn't add an undo step.
	uint8 SourceValue = 0;
	if (SourceHandle->GetValue(SourceValue) == FPropertyAccess::Success && SourceValue == static_cast<uint8>(*Option))
	{
		return;
	}

	SourceHandle->SetValue(static_cast<uint8>(*Option));
}

#undef LOCTEXT_NAMESPACE
