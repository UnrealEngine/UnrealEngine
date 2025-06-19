// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPackagingInstructions.h"

#include "MetaHumanStyleSet.h"

#include "Components/VerticalBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "PackagingInstructions"

namespace UE::MetaHuman
{
// Handles the display of one row in the instructions. Numbered and with an optional image and button linking to docs
class SInstructionsSection : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SInstructionsSection)
		{
		}
		SLATE_ARGUMENT(int, Number)
		SLATE_ARGUMENT(FText, Text)
		SLATE_ARGUMENT(FName, Image)
		SLATE_ARGUMENT(FText, ButtonText)
		SLATE_ARGUMENT(FString, ButtonTarget)
	SLATE_END_ARGS()


	void Construct(const FArguments& InArgs)
	{
		ChildSlot
			.Padding(FMetaHumanStyleSet::Get().GetFloat("Instructions.ItemPadding"))
			[
				SNew(SBorder)
				.BorderImage(FMetaHumanStyleSet::Get().GetBrush("Instructions.ItemBackground"))
				.Padding(0)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.Padding(10)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.VAlign(VAlign_Center)
						.HAlign(HAlign_Center)
						.Padding(FMetaHumanStyleSet::Get().GetMargin("MetaHumanManager.IconMargin"))
						.AutoWidth()
						[
							SNew(SOverlay)
							+ SOverlay::Slot()
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							[
								SNew(SImage)
								.Image(FMetaHumanStyleSet::Get().GetBrush("Instructions.NumberIcon"))
							]
							+ SOverlay::Slot()
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Font(FMetaHumanStyleSet::Get().GetFontStyle("Instructions.InstructionFont"))
								.Text(FText::AsNumber(InArgs._Number))
								.ColorAndOpacity(FLinearColor::White)
							]
						]
						+ SHorizontalBox::Slot()
						.VAlign(VAlign_Center)
						.FillContentWidth(1)
						[
							SNew(STextBlock)
							.Font(FMetaHumanStyleSet::Get().GetFontStyle("Instructions.InstructionFont"))
							.Text(InArgs._Text)
							.ColorAndOpacity(FLinearColor::White)
						]
						+ SHorizontalBox::Slot()
						.VAlign(VAlign_Center)
						.AutoWidth()
						[
							SNew(SButton)
							.Visibility(InArgs._ButtonText.IsEmpty() ? EVisibility::Hidden : EVisibility::Visible)
							.OnClicked_Lambda([Url = InArgs._ButtonTarget]()
							{
								FPlatformProcess::LaunchURL(*Url, nullptr, nullptr);
								return FReply::Handled();
							})
							.Text(InArgs._ButtonText)
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBorder)
						.Padding(10)
						.BorderImage(FMetaHumanStyleSet::Get().GetBrush("Instructions.ImageBackground"))
						.Visibility(InArgs._Image.IsNone() ? EVisibility::Collapsed : EVisibility::Visible)
						[
							SNew(SBox)
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							.Padding(6)
							[
								SNew(SImage)
								.Image(FMetaHumanStyleSet::Get().GetBrush(InArgs._Image))
							]
						]
					]
				]
			];
	}
};


void SPackagingInstructions::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(SBorder)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.Padding(FMetaHumanStyleSet::Get().GetFloat("Instructions.PagePadding"))
		.BorderImage(FMetaHumanStyleSet::Get().GetBrush("Instructions.Background"))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.Padding(FMetaHumanStyleSet::Get().GetFloat("Instructions.ItemPadding"))
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.Padding(FMetaHumanStyleSet::Get().GetMargin("MetaHumanManager.IconMargin"))
				.AutoWidth()
				[
					SNew(SImage)
					.Image(FMetaHumanStyleSet::Get().GetBrush("ItemDetails.DefaultIcon"))
				]
				+ SHorizontalBox::Slot()
				.FillContentWidth(1)
				[
					SNew(STextBlock)
					.Font(FMetaHumanStyleSet::Get().GetFontStyle("Instructions.TitleFont"))
					.Text(LOCTEXT("NoAssetHeader", "MetaHuman Manager"))
					.ColorAndOpacity(FLinearColor::White)
				]
			]
			+ SVerticalBox::Slot()
			.Padding(FMetaHumanStyleSet::Get().GetFloat("Instructions.ItemPadding"))
			.AutoHeight()
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Font(FMetaHumanStyleSet::Get().GetFontStyle("Instructions.DefaultFont"))
				.Text(LOCTEXT("NoAssetIntro", "Use MetaHuman Manager to verify and package MetaHuman assets to upload and distribute on the Fab Marketplace."))
			]
			+ SVerticalBox::Slot()
			.Padding(FMetaHumanStyleSet::Get().GetFloat("Instructions.ItemPadding"))
			.AutoHeight()
			[
				SNew(STextBlock)
				.Font(FMetaHumanStyleSet::Get().GetFontStyle("Instructions.DefaultFont"))
				.Text(LOCTEXT("NoAssetIntro2", "Follow the steps below to avoid issues when verifying and importing."))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SInstructionsSection)
				.Number(1)
				.Text(LOCTEXT("SetUpFolderInstructions", "Set up the correct folder hierarchy in your Project."))
				.Image("Instructions.Intro_1")
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SInstructionsSection)
				.Number(2)
				.Text(LOCTEXT("ImportAssetInstructions", "Import your MetaHuman assets using the Import button in the Content Browser."))
				.Image("Instructions.Intro_2")
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SInstructionsSection)
				.Number(3)
				.Text(LOCTEXT("SelectAssetsInstructions", "Select the assets you would like to import from your local disk."))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SInstructionsSection)
				.Number(4)
				.Text(LOCTEXT("LaunchManagerInstructions", "Once the import process is complete, launch the MetaHuman Manager."))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SInstructionsSection)
				.Number(5)
				.Text(LOCTEXT("VerifyPackageInstructions", "Verify and Package all of the assets you would like to distribute."))
				.ButtonText(LOCTEXT("LearnMoreButton", "Learn more."))
				.ButtonTarget(TEXT("https://dev.epicgames.com/documentation/en-us/metahuman/metahumans-on-fab"))
			]
		]
	];
}
} // namespace UE::MetaHuman

#undef LOCTEXT_NAMESPACE
