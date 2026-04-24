// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyMetadataWidgets.h"

#include "AssetRegistry/AssetData.h"
#include "CineAssembly.h"
#include "CineAssemblyNamingTokens.h"
#include "CineAssemblySchema.h"
#include "PropertyCustomizationHelpers.h"
#include "SNamingTokensEditableTextBox.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CineAssemblyMetadataWidgets"

namespace UE::CineAssemblyTools::Private
{
	/** Builds a String-typed value widget bound to the SubAssembly's metadata, choosing SEditableTextBox or SNamingTokensEditableTextBox based on the descriptor's bEvaluateTokens flag. */
	TSharedRef<SWidget> MakeStringValueWidget(UCineAssembly* SubAssembly, const FAssemblyMetadataDesc& MetadataDesc)
	{
		const FString Key = MetadataDesc.Key;

		if (!MetadataDesc.bEvaluateTokens)
		{
			return SNew(SEditableTextBox)
				.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
				.ClearKeyboardFocusOnCommit(false)
				.Text_Lambda([SubAssembly, Key]() -> FText
					{
						FString Value;
						SubAssembly->GetMetadataAsString(Key, Value);
						return FText::FromString(Value);
					})
				.OnTextCommitted_Lambda([SubAssembly, Key](const FText& InText, ETextCommit::Type)
					{
						SubAssembly->SetMetadataAsString(Key, InText.ToString());
					});
		}

		// Naming Tokens context pointer is captured by value to ensure it does not get GC'd during the widget's lifetime
		TStrongObjectPtr<UCineAssemblyNamingTokensContext> NamingTokenContext(NewObject<UCineAssemblyNamingTokensContext>());
		NamingTokenContext->Assembly = SubAssembly;

		FNamingTokenFilterArgs FilterArgs;
		FilterArgs.AdditionalNamespacesToInclude.Add(UCineAssemblyNamingTokens::TokenNamespace);

		return SNew(SNamingTokensEditableTextBox)
			.Contexts({ NamingTokenContext.Get() })
			.FilterArgs(FilterArgs)
			.EvaluationFrequency(1.0f)
			.ShouldEvaluateTokens(true)
			.ShowUnresolvedTokenWarning(true)
			.Text_Lambda([SubAssembly, Key, NamingTokenContext]() -> FText
				{
					FTemplateString Value;
					SubAssembly->GetMetadataAsTokenString(Key, Value);
					return FText::FromString(Value.Template);
				})
			.OnTextCommitted_Lambda([SubAssembly, Key, NamingTokenContext](const FText& InText, ETextCommit::Type)
				{
					FTemplateString TemplateString;
					SubAssembly->GetMetadataAsTokenString(Key, TemplateString);
					TemplateString.Template = InText.ToString();
					SubAssembly->SetMetadataAsTokenString(Key, TemplateString);
				})
			.OnTokenizedTextEvaluated_Lambda([SubAssembly, Key, NamingTokenContext](const FText& InText)
				{
					FTemplateString TemplateString;
					SubAssembly->GetMetadataAsTokenString(Key, TemplateString);
					TemplateString.Resolved = InText;
					SubAssembly->SetMetadataAsTokenString(Key, TemplateString);
				});
	}

	/** Builds a value widget bound to the SubAssembly's metadata for the given descriptor. Reads via Get*, writes via Set*. */
	TSharedRef<SWidget> MakeSubAssemblyMetadataValueWidget(UCineAssembly* SubAssembly, const FAssemblyMetadataDesc& MetadataDesc)
	{
		const FString Key = MetadataDesc.Key;

		switch (MetadataDesc.Type)
		{
		case ECineAssemblyMetadataType::String:
			return MakeStringValueWidget(SubAssembly, MetadataDesc);

		case ECineAssemblyMetadataType::AssetPath:
			return SNew(SObjectPropertyEntryBox)
				.AllowedClass(!MetadataDesc.AssetClass.IsNull() ? MetadataDesc.AssetClass.ResolveClass() : UObject::StaticClass())
				.AllowCreate(true)
				.ObjectPath_Lambda([SubAssembly, Key]() -> FString
					{
						FString Value;
						SubAssembly->GetMetadataAsString(Key, Value);
						return Value;
					})
				.OnObjectChanged_Lambda([SubAssembly, Key](const FAssetData& InAssetData)
					{
						SubAssembly->SetMetadataAsString(Key, InAssetData.GetObjectPathString());
					});

		case ECineAssemblyMetadataType::CineAssembly:
			return SNew(SObjectPropertyEntryBox)
				.AllowedClass(UCineAssembly::StaticClass())
				.AllowCreate(true)
				.OnShouldFilterAsset_Lambda([SchemaType = MetadataDesc.SchemaType](const FAssetData& InAssetData)
					{
						if (!SchemaType.IsValid())
						{
							return false;
						}
						const FAssetDataTagMapSharedView::FFindTagResult AssemblyType = InAssetData.TagsAndValues.FindTag(UCineAssembly::AssetRegistryTag_AssemblyType);
						if (AssemblyType.IsSet())
						{
							return !AssemblyType.GetValue().Equals(SchemaType.GetAssetName());
						}
						return true;
					})
				.ObjectPath_Lambda([SubAssembly, Key]() -> FString
					{
						FString Value;
						SubAssembly->GetMetadataAsString(Key, Value);
						return Value;
					})
				.OnObjectChanged_Lambda([SubAssembly, Key](const FAssetData& InAssetData)
					{
						SubAssembly->SetMetadataAsString(Key, InAssetData.GetObjectPathString());
					});

		case ECineAssemblyMetadataType::Bool:
			return SNew(SCheckBox)
				.IsChecked_Lambda([SubAssembly, Key]() -> ECheckBoxState
					{
						bool bValue = false;
						SubAssembly->GetMetadataAsBool(Key, bValue);
						return bValue ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([SubAssembly, Key](ECheckBoxState CheckBoxState)
					{
						SubAssembly->SetMetadataAsBool(Key, CheckBoxState == ECheckBoxState::Checked);
					});

		case ECineAssemblyMetadataType::Integer:
			return SNew(SNumericEntryBox<int32>)
				.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
				.Value_Lambda([SubAssembly, Key]() -> int32
					{
						int32 Value = 0;
						SubAssembly->GetMetadataAsInteger(Key, Value);
						return Value;
					})
				.OnValueCommitted_Lambda([SubAssembly, Key](int32 InValue, ETextCommit::Type)
					{
						SubAssembly->SetMetadataAsInteger(Key, InValue);
					});

		case ECineAssemblyMetadataType::Float:
			return SNew(SNumericEntryBox<float>)
				.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
				.Value_Lambda([SubAssembly, Key]() -> float
					{
						float Value = 0.0f;
						SubAssembly->GetMetadataAsFloat(Key, Value);
						return Value;
					})
				.OnValueCommitted_Lambda([SubAssembly, Key](float InValue, ETextCommit::Type)
					{
						SubAssembly->SetMetadataAsFloat(Key, InValue);
					});

		default:
			checkNoEntry();
		}

		return SNullWidget::NullWidget;
	}
}

TSharedRef<SWidget> FCineAssemblyMetadataWidgets::MakeEditMenu(UCineAssembly* SubAssembly)
{
	using namespace UE::CineAssemblyTools::Private;

	const UCineAssemblySchema* Schema = SubAssembly ? SubAssembly->GetSchema() : nullptr;
	if (!Schema || Schema->AssemblyMetadata.IsEmpty())
	{
		return SNullWidget::NullWidget;
	}

	// Shared column ratio so the splitter handle on every row moves together
	TSharedRef<float> ColumnRatio = MakeShared<float>(0.4f);

	// Add a row for each metadata field
	TSharedRef<SVerticalBox> RowsBox = SNew(SVerticalBox);
	for (const FAssemblyMetadataDesc& MetadataDesc : Schema->AssemblyMetadata)
	{
		RowsBox->AddSlot()
			.AutoHeight()
			[
				SNew(SBorder)
					.BorderBackgroundColor(FStyleColors::Recessed)
					.Padding(0.0f)
					[
						SNew(SSplitter)
						.PhysicalSplitterHandleSize(1.0f)

						+ SSplitter::Slot()
							.Value_Lambda([ColumnRatio]() { return *ColumnRatio; })
							.OnSlotResized_Lambda([ColumnRatio](float NewRatio) { *ColumnRatio = NewRatio; })
							[
								SNew(SBox)
									.VAlign(VAlign_Center)
									.Padding(FMargin(10.0f, 3.0f))
									[
										SNew(STextBlock)
											.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
											.Text(FText::FromString(MetadataDesc.Key))
									]
							]

						+ SSplitter::Slot()
							.Value_Lambda([ColumnRatio]() { return 1.0f - *ColumnRatio; })
							[
								SNew(SBox)
									.VAlign(VAlign_Center)
									.Padding(FMargin(12.0f, 3.0f, 10.0f, 3.0f))
									[
										MakeSubAssemblyMetadataValueWidget(SubAssembly, MetadataDesc)
									]
							]
					]
			];
	}

	return SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
		.Padding(0.0f)
		[
			SNew(SBox)
				.MinDesiredWidth(400.0f)
				.MaxDesiredHeight(400.0f)
				[
					SNew(SExpandableArea)
						.InitiallyCollapsed(false)
						.AreaTitle(LOCTEXT("MetadataArea", "Metadata"))
						.BorderImage(FAppStyle::Get().GetBrush("DetailsView.CategoryTop"))
						.BodyContent()
						[
							RowsBox
						]
				]
		];
}

#undef LOCTEXT_NAMESPACE
