// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyMetadataCustomization.h"

#include "CineAssembly.h"
#include "CineAssemblySchema.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"
#include "PropertyCustomizationHelpers.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<IPropertyTypeCustomization> FCineAssemblyMetadataCustomization::MakeInstance()
{
	return MakeShareable(new FCineAssemblyMetadataCustomization);
}

void FCineAssemblyMetadataCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow.NameContent()
		[
			InPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			InPropertyHandle->CreatePropertyValueWidget()
		];
}

void FCineAssemblyMetadataCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	// Get the schema object that owns the metadata struct being customized
	TArray<TWeakObjectPtr<UObject>> CustomizedObjects = CustomizationUtils.GetPropertyUtilities()->GetSelectedObjects();
	if (CustomizedObjects.Num() != 1)
	{
		return;
	}

	UCineAssemblySchema* Schema = Cast<UCineAssemblySchema>(CustomizedObjects[0].Get());

	// Add all of the existing reflected properties of the metadata struct
	uint32 NumChildren;
	PropertyHandle->GetNumChildren(NumChildren);

	for (uint32 Index = 0; Index < NumChildren; ++Index)
	{
		TSharedRef<IPropertyHandle> ChildPropertyHandle = PropertyHandle->GetChildHandle(Index).ToSharedRef();
		ChildBuilder.AddProperty(ChildPropertyHandle).ShowPropertyButtons(false);
	}

	// Add a "Default Value" property, based on the metadata type
	int32 ArrayIndex = PropertyHandle->GetArrayIndex();
	if (Schema->AssemblyMetadata.IsValidIndex(ArrayIndex))
	{
		FAssemblyMetadataDesc& MetadataDesc = Schema->AssemblyMetadata[ArrayIndex];

		// Create a widget switcher that can display the appropriate widget based on the metadata type
		TSharedPtr<IPropertyHandle> MetadataTypeHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FAssemblyMetadataDesc, Type));

		MetadataTypeHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([&MetadataDesc]()
			{
				if ((MetadataDesc.Type == ECineAssemblyMetadataType::String) ||
					(MetadataDesc.Type == ECineAssemblyMetadataType::AssetPath) ||
					(MetadataDesc.Type == ECineAssemblyMetadataType::CineAssembly))
				{
					MetadataDesc.DefaultValue.Set<FString>(TEXT(""));
				}
				else if (MetadataDesc.Type == ECineAssemblyMetadataType::Bool)
				{
					MetadataDesc.DefaultValue.Set<bool>(false);
				}
				else if (MetadataDesc.Type == ECineAssemblyMetadataType::Number)
				{
					MetadataDesc.DefaultValue.Set<double>(0);
				}
				else
				{
					checkNoEntry();
				}
			}));

		TSharedPtr<SWidgetSwitcher> DefaultValueWidget = SNew(SWidgetSwitcher)
			.WidgetIndex_Lambda([MetadataTypeHandle]()
				{
					uint8 Value;
					MetadataTypeHandle->GetValue(Value);
					return Value;
				});

		DefaultValueWidget->AddSlot((uint8)ECineAssemblyMetadataType::String)
			[
				SNew(SBox)
					.MaxDesiredHeight(120.0f)
					[
						SNew(SMultiLineEditableTextBox)
							.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
							.AutoWrapText(true)
							.Text_Lambda([&MetadataDesc]() -> FText
								{
									if (const FString* Value = MetadataDesc.DefaultValue.TryGet<FString>())
									{
										return FText::FromString(*Value);
									}
									return FText::GetEmpty();
								})
							.OnTextCommitted_Lambda([&MetadataDesc](const FText& InText, ETextCommit::Type InCommitType)
								{
									MetadataDesc.DefaultValue.Set<FString>(InText.ToString());
								})
					]
			];

		DefaultValueWidget->AddSlot((uint8)ECineAssemblyMetadataType::Bool)
			[
				SNew(SCheckBox)
					.IsChecked_Lambda([&MetadataDesc]() -> ECheckBoxState
						{
							if (const bool* Value = MetadataDesc.DefaultValue.TryGet<bool>())
							{
								return *Value ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
							}
							return ECheckBoxState::Unchecked;
						})
					.OnCheckStateChanged_Lambda([&MetadataDesc](ECheckBoxState CheckBoxState)
						{
							const bool Value = (CheckBoxState == ECheckBoxState::Checked);
							MetadataDesc.DefaultValue.Set<bool>(Value);
						})
			];

		DefaultValueWidget->AddSlot((uint8)ECineAssemblyMetadataType::Number)
			[
				SNew(SNumericEntryBox<double>)
					.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					.Value_Lambda([&MetadataDesc]() -> double
						{
							if (const double* Value = MetadataDesc.DefaultValue.TryGet<double>())
							{
								return *Value;
							}
							return 0;
						})
					.OnValueChanged_Lambda([&MetadataDesc](double InValue)
						{
							MetadataDesc.DefaultValue.Set<double>(InValue);
						})
			];

		DefaultValueWidget->AddSlot((uint8)ECineAssemblyMetadataType::AssetPath)
			[
				SNew(SObjectPropertyEntryBox)
					.ThumbnailPool(CustomizationUtils.GetThumbnailPool())
					.AllowCreate(true)
					.OnShouldFilterAsset_Lambda([&MetadataDesc](const FAssetData& InAssetData) -> bool
						{
							// Filter out all assets that do not match the selected Asset Class for this metadata struct
							if (MetadataDesc.AssetClass.IsNull())
							{
								return true;
							}
							return (InAssetData.AssetClassPath != MetadataDesc.AssetClass.GetAssetPath());
						})
					.ObjectPath_Lambda([&MetadataDesc]() -> FString
						{
							if (const FString* Value = MetadataDesc.DefaultValue.TryGet<FString>())
							{
								return *Value;
							}
							return FString();
						})
					.OnObjectChanged_Lambda([&MetadataDesc](const FAssetData& InAssetData)
						{
							MetadataDesc.DefaultValue.Set<FString>(InAssetData.GetObjectPathString());
						})
			];

		DefaultValueWidget->AddSlot((uint8)ECineAssemblyMetadataType::CineAssembly)
			[
				SNew(SObjectPropertyEntryBox)
					.AllowedClass(UCineAssembly::StaticClass())
					.ThumbnailPool(CustomizationUtils.GetThumbnailPool())
					.AllowCreate(true)
					.OnShouldFilterAsset_Lambda([&MetadataDesc](const FAssetData& InAssetData) -> bool
						{
							// Filter out all Cine Assembly assets that do not match the selected Schema Type for this metadata struct
							const FAssetDataTagMapSharedView::FFindTagResult AssemblyType = InAssetData.TagsAndValues.FindTag(UCineAssembly::AssetRegistryTag_AssemblyType);
							if (AssemblyType.IsSet())
							{
								return !AssemblyType.GetValue().Equals(MetadataDesc.SchemaType.GetAssetName());
							}
							return true;
						})
					.ObjectPath_Lambda([&MetadataDesc]() -> FString
						{
							if (const FString* Value = MetadataDesc.DefaultValue.TryGet<FString>())
							{
								return *Value;
							}
							return FString();
						})
					.OnObjectChanged_Lambda([&MetadataDesc](const FAssetData& InAssetData)
						{
							MetadataDesc.DefaultValue.Set<FString>(InAssetData.GetObjectPathString());
						})
			];

		ChildBuilder.AddCustomRow(FText::GetEmpty())
			.NameContent()
			[
				SNew(STextBlock)
					.Text(NSLOCTEXT("CineAssemblyMetadataCustomization", "DefaultValueText", "Default Value"))
					.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
			]
			.ValueContent()
			[
				DefaultValueWidget.ToSharedRef()
			];
	}
}
