// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyCustomization.h"

#include "Algo/Contains.h"
#include "Algo/IndexOf.h"
#include "Algo/Find.h"
#include "CineAssembly.h"
#include "CineAssemblyNamingTokens.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "NamingTokensEngineSubsystem.h"
#include "PropertyCustomizationHelpers.h"
#include "STemplateStringEditableTextBox.h"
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
		const FText MetadataCategoryName = FText::Format(LOCTEXT("SchemaMetadataCategoryName", "{0} Metadata"), FText::FromString(BaseSchema->SchemaName));
		IDetailCategoryBuilder& MetadataCategory = DetailBuilder.EditCategory("SchemaMetadata", MetadataCategoryName);

		// Add a new category for Schema Subsequences
		const FText SubsequencesCategoryName = LOCTEXT("SchemaSubseuqnecesCategoryName", "Subsequences");
		IDetailCategoryBuilder& SubsequenceCategory = DetailBuilder.EditCategory("SchemaSubsequences", SubsequencesCategoryName);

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
									CustomizedCineAssembly->SetMetadataAsString(MetadataDesc.Key, InText.ToString());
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
							CustomizedCineAssembly->SetMetadataAsBool(MetadataDesc.Key, Value);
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
							CustomizedCineAssembly->SetMetadataAsNumber(MetadataDesc.Key, InValue);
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
							CustomizedCineAssembly->SetMetadataAsString(MetadataDesc.Key, InAssetData.GetObjectPathString());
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
							CustomizedCineAssembly->SetMetadataAsString(MetadataDesc.Key, InAssetData.GetObjectPathString());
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

		SubAssemblyNames.Reset();
		for (const FString& SubsequenceName : BaseSchema->SubsequencesToCreate)
		{
			FTemplateString SubsequenceTemplateString;
			SubsequenceTemplateString.Template = SubsequenceName;
			SubAssemblyNames.Add(SubsequenceTemplateString);
		}

		for (int32 Index = 0; Index < SubAssemblyNames.Num(); ++Index)
		{
			SubsequenceCategory.AddCustomRow(FText::GetEmpty())
				.NameContent()
				.HAlign(HAlign_Right)
				[
					SNew(SCheckBox)
						.IsChecked_Raw(this, &FCineAssemblyCustomization::IsSubAssemblyChecked, CustomizedCineAssembly, Index)
						.OnCheckStateChanged_Raw(this, &FCineAssemblyCustomization::SubAssemblyCheckStateChanged, CustomizedCineAssembly, Index)
				]
				.ValueContent()
				.HAlign(HAlign_Fill)
				[
					SNew(STemplateStringEditableTextBox)
						.Text_Raw(this, &FCineAssemblyCustomization::GetTemplateText, Index)
						.ResolvedText_Lambda([this, Index]() { return GetResolvedText(Index); })
						.OnTextCommitted_Raw(this, &FCineAssemblyCustomization::OnTemplateTextCommitted, CustomizedCineAssembly, Index)
				];
		}
	}
}

ECheckBoxState FCineAssemblyCustomization::IsSubAssemblyChecked(UCineAssembly* Assembly, int32 Index) const
{
	if (SubAssemblyNames.IsValidIndex(Index))
	{
		const FTemplateString& SubAssemblyName = SubAssemblyNames[Index];
		const bool bResult = Algo::ContainsBy(Assembly->SubAssemblyNames, SubAssemblyName.Template, &FTemplateString::Template);
		return bResult ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}
	return ECheckBoxState::Undetermined;
}

void FCineAssemblyCustomization::SubAssemblyCheckStateChanged(ECheckBoxState CheckBoxState, UCineAssembly* Assembly, int32 Index)
{
	if (SubAssemblyNames.IsValidIndex(Index))
	{
		FTemplateString& SubAssemblyName = SubAssemblyNames[Index];

		if (CheckBoxState == ECheckBoxState::Checked)
		{
			Assembly->SubAssemblyNames.Add(SubAssemblyName);
		}
		else if (CheckBoxState == ECheckBoxState::Unchecked)
		{
			const int32 IndexToRemove = Algo::IndexOfBy(Assembly->SubAssemblyNames, SubAssemblyName.Template, &FTemplateString::Template);
			Assembly->SubAssemblyNames.RemoveAt(IndexToRemove);
		}
	}
}

FText FCineAssemblyCustomization::GetTemplateText(int32 Index) const
{
	if (SubAssemblyNames.IsValidIndex(Index))
	{
		const FTemplateString& SubAssemblyName = SubAssemblyNames[Index];
		return FText::FromString(FPaths::GetBaseFilename(SubAssemblyName.Template));
	}
	return FText::GetEmpty();
}

FText FCineAssemblyCustomization::GetResolvedText(int32 Index)
{
	EvaluateTokenStrings();

	if (SubAssemblyNames.IsValidIndex(Index))
	{
		const FTemplateString& SubAssemblyName = SubAssemblyNames[Index];
		return FText::FromString(FPaths::GetBaseFilename(SubAssemblyName.Resolved.ToString()));
	}
	return FText::GetEmpty();
}

void FCineAssemblyCustomization::OnTemplateTextCommitted(const FText& InText, ETextCommit::Type InCommitType, UCineAssembly* Assembly, int32 Index)
{
	if (SubAssemblyNames.IsValidIndex(Index))
	{
		FTemplateString& SubAssemblyName = SubAssemblyNames[Index];

		FTemplateString* TemplateString = Algo::FindBy(Assembly->SubAssemblyNames, SubAssemblyName.Template, &FTemplateString::Template);

		const FString Path = FPaths::GetPath(SubAssemblyName.Template);
		SubAssemblyName.Template = Path / InText.ToString();

		if (TemplateString)
		{
			TemplateString->Template = SubAssemblyName.Template;
		}

		EvaluateTokenString(SubAssemblyName);
	}
}

void FCineAssemblyCustomization::EvaluateTokenStrings()
{
	FDateTime CurrentTime = FDateTime::Now();
	if ((CurrentTime - LastTokenUpdateTime).GetSeconds() >= 1.0f)
	{
		for (FTemplateString& SubAssemblyName : SubAssemblyNames)
		{
			EvaluateTokenString(SubAssemblyName);
		}

		LastTokenUpdateTime = CurrentTime;
	}
}

void FCineAssemblyCustomization::EvaluateTokenString(FTemplateString& TokenString)
{
	UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
	FNamingTokenResultData Result = NamingTokensSubsystem->EvaluateTokenString(TokenString.Template, FNamingTokenFilterArgs({ UCineAssemblyNamingTokens::TokenNamespace }));
	TokenString.Resolved = Result.EvaluatedText;
}

#undef LOCTEXT_NAMESPACE
