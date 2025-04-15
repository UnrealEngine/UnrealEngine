// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyCustomization.h"

#include "CineAssembly.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "PropertyCustomizationHelpers.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CineAssemblyCustomization"

TSharedRef<IDetailCustomization> FCineAssemblyCustomization::MakeInstance()
{
	return MakeShared<FCineAssemblyCustomization>();
}

void FCineAssemblyCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
	DetailBuilder.GetObjectsBeingCustomized(CustomizedObjects);

	// Ensure that we are only customizing one object
	if (CustomizedObjects.Num() != 1)
	{
		return;
	}

	UCineAssembly* CustomizedCineAssembly = Cast<UCineAssembly>(CustomizedObjects[0]);

	if (const UCineAssemblySchema* BaseSchema = CustomizedCineAssembly->GetSchema())
	{
		// 'Edit' the target level category to get it to appear first in the details view
		DetailBuilder.EditCategory("TargetLevel", LOCTEXT("TargetLevelCategoryName", "Target Level"));

		// Add a new category for Schema Metadata properties
		const FText CategoryName = FText::Format(LOCTEXT("SchemaMetadataCategoryName", "{0} Metadata"), FText::FromString(BaseSchema->SchemaName));
		IDetailCategoryBuilder& MetadataCategory = DetailBuilder.EditCategory("SchemaMetadata", CategoryName);

		// Add a property row for each metadata struct in the customized Assembly's base schema
		for (const FAssemblyMetadataDesc& MetadataDesc : BaseSchema->AssemblyMetadata)
		{
			if (MetadataDesc.Key.IsEmpty())
			{
				continue;
			}

			TSharedPtr<SWidget> ValueWidget;
			if (MetadataDesc.Type == ECineAssemblyMetadataType::String)
			{
				ValueWidget = SNew(SBox)
					.MaxDesiredHeight(120.0f)
					[
						SNew(SMultiLineEditableTextBox)
							.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
							.AutoWrapText(true)
							.Text_Lambda([CustomizedCineAssembly, MetadataDesc]()
								{
									FString Value;
									if (!CustomizedCineAssembly->GetMetadataAsString(MetadataDesc.Key, Value))
									{
										Value = MetadataDesc.DefaultValue.Get<FString>();
									}
									return FText::FromString(Value);
								})
							.OnTextCommitted_Lambda([CustomizedCineAssembly, MetadataDesc](const FText& InText, ETextCommit::Type InCommitType)
								{
									CustomizedCineAssembly->AddMetadataAsString(MetadataDesc.Key, InText.ToString());
								})
					];
			}
			else if (MetadataDesc.Type == ECineAssemblyMetadataType::Bool)
			{
				ValueWidget = SNew(SCheckBox)
					.IsChecked_Lambda([CustomizedCineAssembly, MetadataDesc]()
						{
							bool Value;
							if (!CustomizedCineAssembly->GetMetadataAsBool(MetadataDesc.Key, Value))
							{
								Value = MetadataDesc.DefaultValue.Get<bool>();
							}
							return Value ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						})
					.OnCheckStateChanged_Lambda([CustomizedCineAssembly, MetadataDesc](ECheckBoxState CheckBoxState)
						{
							const bool Value = (CheckBoxState == ECheckBoxState::Checked);
							CustomizedCineAssembly->AddMetadataAsBool(MetadataDesc.Key, Value);
						});
			}
			else if (MetadataDesc.Type == ECineAssemblyMetadataType::Number)
			{
				ValueWidget = SNew(SNumericEntryBox<double>)
					.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					.Value_Lambda([CustomizedCineAssembly, MetadataDesc]()
						{
							double Value;
							if (!CustomizedCineAssembly->GetMetadataAsNumber(MetadataDesc.Key, Value))
							{
								Value = MetadataDesc.DefaultValue.Get<double>();
							}
							return Value;
						})
					.OnValueChanged_Lambda([CustomizedCineAssembly, MetadataDesc](double InValue)
						{
							CustomizedCineAssembly->AddMetadataAsNumber(MetadataDesc.Key, InValue);
						});
			}
			else if (MetadataDesc.Type == ECineAssemblyMetadataType::AssetPath)
			{
				ValueWidget = SNew(SObjectPropertyEntryBox)
					.AllowedClass(MetadataDesc.AssetClass.ResolveClass())
					.ThumbnailPool(DetailBuilder.GetThumbnailPool())
					.AllowCreate(true)
					.ObjectPath_Lambda([CustomizedCineAssembly, MetadataDesc]()
						{
							FString Value;
							if (!CustomizedCineAssembly->GetMetadataAsString(MetadataDesc.Key, Value))
							{
								Value = MetadataDesc.DefaultValue.Get<FString>();
							}
							return Value;
						})
					.OnObjectChanged_Lambda([CustomizedCineAssembly, MetadataDesc](const FAssetData& InAssetData)
						{
							// Store the path of the selected object as a string
							CustomizedCineAssembly->AddMetadataAsString(MetadataDesc.Key, InAssetData.GetObjectPathString());
						});
			}
			else if (MetadataDesc.Type == ECineAssemblyMetadataType::CineAssembly)
			{
				ValueWidget = SNew(SObjectPropertyEntryBox)
					.AllowedClass(UCineAssembly::StaticClass())
					.ThumbnailPool(DetailBuilder.GetThumbnailPool())
					.AllowCreate(true)
					.OnShouldFilterAsset_Lambda([MetadataDesc](const FAssetData& InAssetData) -> bool
						{
							const FAssetDataTagMapSharedView::FFindTagResult AssemblyType = InAssetData.TagsAndValues.FindTag(UCineAssembly::AssetRegistryTag_AssemblyType);
							if (AssemblyType.IsSet())
							{
								return !AssemblyType.GetValue().Equals(MetadataDesc.SchemaType.GetAssetName());
							}
							return true;
						})
					.ObjectPath_Lambda([CustomizedCineAssembly, MetadataDesc]()
						{
							FString Value;
							if (!CustomizedCineAssembly->GetMetadataAsString(MetadataDesc.Key, Value))
							{
								Value = MetadataDesc.DefaultValue.Get<FString>();
							}
							return Value;
						})
					.OnObjectChanged_Lambda([CustomizedCineAssembly, MetadataDesc](const FAssetData& InAssetData)
						{
							// Store the path of the selected object as a string
							CustomizedCineAssembly->AddMetadataAsString(MetadataDesc.Key, InAssetData.GetObjectPathString());
						});
			}
			else
			{
				checkNoEntry();
			}

			MetadataCategory.AddCustomRow(FText::FromString(MetadataDesc.Key))
				.NameContent()
				[
					SNew(STextBlock)
						.Text(FText::FromString(MetadataDesc.Key))
						.Font(IDetailLayoutBuilder::GetDetailFont())
				]
				.ValueContent()
				.HAlign(HAlign_Fill)
				[
					ValueWidget.ToSharedRef()
				];
		}
	}
}

#undef LOCTEXT_NAMESPACE
