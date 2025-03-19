// Copyright Epic Games, Inc. All Rights Reserved.
#include "SAssetGroupItemView.h"

#include "ProjectUtilities/MetaHumanAssetManager.h"

#include "Application/SlateApplicationBase.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetThumbnail.h"
#include "Components/VerticalBox.h"
#include "ImageUtils.h"
#include "Internationalization/BreakIterator.h"
#include "Misc/FileHelper.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ItemView"

namespace UE::MetaHuman
{
SAssetGroupItemView::SAssetGroupItemView()
{
	ThumbnailPool = MakeShared<FAssetThumbnailPool>(1024, true);
}

void SAssetGroupItemView::Construct(const FArguments& InArgs)
{
	OnVerifyCallback = InArgs._OnVerify;
	OnPackageCallback = InArgs._OnPackage;

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Fill)
		[
			SAssignNew(AssetThumbnailContainer, SVerticalBox)
		]
		+ SVerticalBox::Slot()
		.FillHeight(1)
		[
			SAssignNew(Name, STextBlock)
			.LineBreakPolicy(FBreakIterator::CreateCamelCaseBreakIterator())
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1)
			[
				SAssignNew(VerifyButton, SButton)
				.IsEnabled(false)
				.Text(LOCTEXT("VerifyButtonText", "Verify..."))
				.OnClicked(FOnClicked::CreateSP(this, &SAssetGroupItemView::OnVerify))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1)
			[
				SAssignNew(PackageButton, SButton)
				.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
				.Text(LOCTEXT("PackageButtonText", "Package..."))
				.OnClicked(FOnClicked::CreateSP(this, &SAssetGroupItemView::OnPackage))
			]
		]
	];
}

void SAssetGroupItemView::SetItem(const TSharedPtr<FMetaHumanAssetDescription> AssetDescription)
{
	Name->SetText(FText::FromName(AssetDescription->Name));

	AssetThumbnailContainer->SetVisibility(EVisibility::Visible);

	VerifyButton->SetVisibility(EVisibility::Visible);
	PackageButton->SetVisibility(EVisibility::Visible);

	TSharedPtr<FAssetThumbnail> AssetThumbnail = MakeShared<FAssetThumbnail>(AssetDescription->AssetData, 200, 200, ThumbnailPool);
	AssetThumbnailContainer->ClearChildren();
	AssetThumbnailContainer->AddSlot()
							.MinHeight(200)
	[
		AssetThumbnail->MakeThumbnailWidget()
	];

	CurrentAssetGroup = AssetDescription;
}

void SAssetGroupItemView::EnablePackageAction() const
{
	PackageButton->SetEnabled(true);
}

void SAssetGroupItemView::DisablePackageAction() const
{
	PackageButton->SetEnabled(false);
}

FReply SAssetGroupItemView::OnVerify() const
{
	OnVerifyCallback.ExecuteIfBound(CurrentAssetGroup);
	return FReply::Handled();
}

FReply SAssetGroupItemView::OnPackage() const
{
	OnPackageCallback.ExecuteIfBound(CurrentAssetGroup);
	return FReply::Handled();
}
}

#undef LOCTEXT_NAMESPACE
