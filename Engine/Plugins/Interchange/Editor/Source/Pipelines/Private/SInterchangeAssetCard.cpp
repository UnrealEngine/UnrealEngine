// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "SInterchangeAssetCard.h"

#include "GameFramework/Actor.h"
#include "InterchangeEditorPipelineStyle.h"
#include "InterchangePipelineBase.h"
#include "SSimpleButton.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateIconFinder.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/ITableRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STableViewBase.h"

#define LOCTEXT_NAMESPACE "InterchangeAssetCard"


/************************************************************************/
/* SInterchangeAssetCard Implementation                    */
/************************************************************************/

bool SInterchangeAssetCard::RefreshHasConflicts(const TArray<FInterchangeConflictInfo>& InConflictInfos)
{
	for (const FInterchangeConflictInfo& ConflictInfo : InConflictInfos)
	{
		for (const FInterchangeAssetCardClassEntry& ClassEntry : ClassEntries)
		{
			if (ConflictInfo.AffectedAssetClasses.Contains(ClassEntry.AssetClass))
			{
				bHasConflictWarnings = true;
				return true;
			}
		}
	}

	bHasConflictWarnings = false;
	return false;
}

bool SInterchangeAssetCard::HasImportSetting() const
{
	return !ImportSettingDisplayName.IsEmpty();
}

FText SInterchangeAssetCard::GetCardLabelText() const
{
	const FText ClassSeparator = LOCTEXT("CardLabelClassSeparator", ", ");

	if (CardAssetCount > 0)
	{
		TArray<FText> ClassTexts;
		for (const FInterchangeAssetCardClassEntry& ClassEntry : ClassEntries)
		{
			const int32 AssetCount = ClassEntry.AssetDisplayLabels.Num();
			if (AssetCount > 0)
			{
				ClassTexts.Add(FText::Format(LOCTEXT("CardLabelText_ValidAssets", "{0} ({1} {2})"), ClassEntry.AssetClass->GetDisplayNameText(), FText::AsNumber(AssetCount), AssetCount > 1 ? LOCTEXT("CardAssetsPlural", "assets") : LOCTEXT("CardAssetSingle", "asset")));
			}
		}
		return FText::Join(ClassSeparator, ClassTexts);
	}

	TArray<FText> ClassNames;
	for (const FInterchangeAssetCardClassEntry& ClassEntry : ClassEntries)
	{
		ClassNames.Add(ClassEntry.AssetClass->GetDisplayNameText());
	}
	const FText JoinedClassNames = FText::Join(ClassSeparator, ClassNames);

	if (HasImportSetting() && !ShouldImportAssetType.Execute())
	{
		return FText::Format(LOCTEXT("CardLabelText_NotImported", "{0} (not imported)"), JoinedClassNames);
	}
	return FText::Format(LOCTEXT("CardLabelText_NoAsset", "{0} (no asset created with the current settings)"), JoinedClassNames);
}

FText SInterchangeAssetCard::GetCardTooltipText() const
{
	if (CardAssetCount == 0)
	{
		if (HasImportSetting() && !ShouldImportAssetType.Execute())
		{
			return FText::Format(LOCTEXT("CardTooltip_NotImported", "The source contains this asset type, but the \"{0}\" import setting is disabled."), ImportSettingDisplayName);
		}
		return LOCTEXT("CardTooltip_NoAsset", "The source contains this asset type, but the current import settings do not create any asset of this type.");
	}

	FString CardTooltip = LOCTEXT("CardImportAssetTooltipPrefix", "Import Assets:").ToString();
	for (const FInterchangeAssetCardClassEntry& ClassEntry : ClassEntries)
	{
		for (const FString& AssetDisplayLabel : ClassEntry.AssetDisplayLabels)
		{
			CardTooltip += TEXT("\n\t");
			CardTooltip += AssetDisplayLabel;
		}
	}
	return FText::FromString(CardTooltip);
}

void SInterchangeAssetCard::Construct(const FArguments& InArgs)
{
	ClassEntries = InArgs._ClassEntries;
	check(!ClassEntries.IsEmpty());
	ImportSettingDisplayName = InArgs._ImportSettingDisplayName;
	ShouldImportAssetType = InArgs._ShouldImportAssetType;
	OnImportAssetTypeChanged = InArgs._OnImportAssetTypeChanged;
	check(!HasImportSetting() || (ShouldImportAssetType.IsBound() && OnImportAssetTypeChanged.IsBound()));

	for (const FInterchangeAssetCardClassEntry& ClassEntry : ClassEntries)
	{
		check(ClassEntry.AssetClass != nullptr);
		CardAssetCount += ClassEntry.AssetDisplayLabels.Num();
	}

	const FSlateBrush* CardAssetIcon = nullptr;
	CardAssetIcon = FSlateIconFinder::FindIconBrushForClass(ClassEntries[0].AssetClass);

	TSharedPtr<SImage> CardIconWidget = SNew(SImage)
		.Image(CardAssetIcon)
		.Visibility(CardAssetIcon != FAppStyle::GetDefaultBrush() ? EVisibility::Visible : EVisibility::Collapsed);

	FName IconWarningName = "Icons.Alert.Solid";
	const FSlateIcon IconWarning = FSlateIconFinder::FindIcon(IconWarningName);

	const ISlateStyle* InterchangeEditorPipelineStyle = FSlateStyleRegistry::FindSlateStyle("InterchangeEditorPipelineStyle");

	const FSlateBrush* HeaderBorderBrush = nullptr;
	const FSlateBrush* BodyBorderBrush = nullptr;
	if (InterchangeEditorPipelineStyle)
	{
		HeaderBorderBrush = InterchangeEditorPipelineStyle->GetBrush("AssetCard.Header.Border");
		BodyBorderBrush = InterchangeEditorPipelineStyle->GetBrush("AssetCard.Body.Border");
	}

	TSharedRef<SVerticalBox> CardBox = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 4.0f, 0.0f, HasImportSetting() ? 0.0f : 4.0f)
		[
			SNew(SBorder)
			.BorderImage(HeaderBorderBrush)
			.IsEnabled(CardAssetCount > 0)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Center)
				.AutoWidth()
				.Padding(8.0f, 4.0f, 4.0f, 4.0f)
				[
					CardIconWidget.ToSharedRef()
				]
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Left)
				.AutoWidth()
				.Padding(4.0f, 4.0f, 8.0f, 4.0f)
				[
					SNew(STextBlock)
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.Text_Lambda([this]()
						{
							return GetCardLabelText();
						})
					.ToolTipText_Lambda([this]()
						{
							return GetCardTooltipText();
						})
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SSpacer)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(8.0f, 4.0f, 8.0f, 4.0f)
				[
					SNew(SHorizontalBox)
					.Visibility_Lambda([this]() {return bHasConflictWarnings ? EVisibility::Visible : EVisibility::Collapsed; })
					.ToolTipText(LOCTEXT("ConflictWarningTooltipText", "There are some conflicts generated while importing the source file. Go to Conflicts Section in Advanced Settings for more details."))
					+ SHorizontalBox::Slot()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Center)
					.AutoWidth()
					[
						SNew(SImage)
						.Image(IconWarning.GetOptionalIcon())
						.ColorAndOpacity(FStyleColors::Warning)
					]
					+ SHorizontalBox::Slot()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Left)
					.AutoWidth()
					.Padding(4.0f, 4.0f, 8.0f, 4.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ConflictWarningText", "Conflict Warnings"))
						.ColorAndOpacity(FStyleColors::Warning)
					]

				]
			]
		];

	if (HasImportSetting())
	{
		CardBox->AddSlot()
		.Padding(0.0f, 0.0f, 0.0f, 4.0f)
		.AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(BodyBorderBrush)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(0.6f)
				.HAlign(HAlign_Left)
				.Padding(8.0f, 4.0f)
				[
					SNew(SBox)
					.Padding(0.0f)
					[
						SNew(STextBlock)
						.Text(ImportSettingDisplayName)
					]
				]
				+ SHorizontalBox::Slot()
				.Padding(0.0f)
				.AutoWidth()
				[
					SNew(SSeparator)
					.Orientation(EOrientation::Orient_Vertical)
					.Thickness(1.0f)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(0.4f)
				.HAlign(HAlign_Left)
				.Padding(8.0f, 4.0f)
				[
					SNew(SBox)
					.Padding(0.)
					[
						SNew(SCheckBox)
						.IsEnabled(InArgs._IsImportSettingEditable)
						.ToolTipText(InArgs._ImportSettingTooltip)
						.IsChecked_Lambda([this]()
						{
							return ShouldImportAssetType.Execute() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						})
						.OnCheckStateChanged_Lambda([this](ECheckBoxState CheckBoxState)
						{
							OnImportAssetTypeChanged.Execute(CheckBoxState == ECheckBoxState::Checked);
						})
					]
				]
			]
		];
	}

	ChildSlot
	[
		CardBox
	];
}


void SInterchangeAssetCardList::Construct(const FArguments& InArgs)
{
	AssetCards = InArgs._AssetCards;
	check(AssetCards);

	AssetCardList = SNew(SListView<TSharedPtr<SInterchangeAssetCard>>)
		.SelectionMode(ESelectionMode::None)
		.ListItemsSource(AssetCards)
		.OnGenerateRow(this, &SInterchangeAssetCardList::MakeAssetCardListRowWidget);

	const ISlateStyle* InterchangeEditorPipelineStyle = FSlateStyleRegistry::FindSlateStyle("InterchangeEditorPipelineStyle");

	const FSlateBrush* BackgroundBorderBrush = nullptr;
	if (InterchangeEditorPipelineStyle)
	{
		BackgroundBorderBrush = InterchangeEditorPipelineStyle->GetBrush("AssetCardList.Background.Border");
	}

	ChildSlot
	[
		SNew(SBorder)
		.Padding(8.0f, 4.0f)
		.BorderImage(BackgroundBorderBrush)
		[
			AssetCardList.ToSharedRef()
		]
	];
}

void SInterchangeAssetCardList::RefreshList()
{
	AssetCardList->RequestListRefresh();
}

TSharedRef<ITableRow> SInterchangeAssetCardList::MakeAssetCardListRowWidget(TSharedPtr<SInterchangeAssetCard> InElement, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<TSharedPtr<SInterchangeAssetCard>>, OwnerTable)
		[
			InElement.ToSharedRef()
		];
}
#undef LOCTEXT_NAMESPACE
