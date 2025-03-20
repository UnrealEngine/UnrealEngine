// Copyright Epic Games, Inc. All Rights Reserved.
#include "SAssetGroupItemView.h"

#include "ProjectUtilities/MetaHumanAssetManager.h"

#include "Application/SlateApplicationBase.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetThumbnail.h"
#include "Components/VerticalBox.h"
#include "ImageUtils.h"
#include "MetaHumanAssetReport.h"
#include "Internationalization/BreakIterator.h"
#include "Misc/FileHelper.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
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
		SNew(SWidgetSwitcher)
		.WidgetIndex(this, &SAssetGroupItemView::GetSwitcherIndex)
		+ SWidgetSwitcher::Slot()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoAssetSelected", "Please select an asset to package."))
		]
		+ SWidgetSwitcher::Slot()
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
		]
	];
}

int32 SAssetGroupItemView::GetSwitcherIndex() const
{
	return CurrentAssetGroup.IsValid() ? 1 : 0;
}

void SAssetGroupItemView::SetItem(const TSharedPtr<FMetaHumanAssetDescription> AssetDescription)
{
	CurrentAssetGroup = AssetDescription;
	if (CurrentAssetGroup.IsValid())
	{
		Name->SetText(FText::FromName(CurrentAssetGroup->Name));

		TSharedPtr<FAssetThumbnail> AssetThumbnail = MakeShared<FAssetThumbnail>(CurrentAssetGroup->AssetData, 200, 200, ThumbnailPool);
		AssetThumbnailContainer->ClearChildren();
		AssetThumbnailContainer->AddSlot()
								.MinHeight(200)
		[
			AssetThumbnail->MakeThumbnailWidget()
		];
		VerifyButton->SetEnabled(true);
		PackageButton->SetEnabled(IsValid(CurrentAssetGroup->VerificationReport) && CurrentAssetGroup->VerificationReport->GetReportResult() == EMetaHumanOperationResult::Success);
	}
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
