// Copyright Epic Games, Inc. All Rights Reserved.

#include "PresetBrowser/SPVGrowthPresetTile.h"

#include "AssetThumbnail.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace PV::PresetBrowser
{
	constexpr uint32 ThumbnailSize = 128;
}

void SPVGrowthPresetTile::Construct(const FArguments& InArgs)
{
	PresetAsset = InArgs._PresetAsset;

	AssetThumbnail = MakeShared<FAssetThumbnail>(PresetAsset, PV::PresetBrowser::ThumbnailSize, PV::PresetBrowser::ThumbnailSize, InArgs._ThumbnailPool);

	FAssetThumbnailConfig ThumbnailConfig;
	ThumbnailConfig.bAllowFadeIn = true;
	ThumbnailConfig.bForceGenericThumbnail = false;

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBox)
			.WidthOverride(PV::PresetBrowser::ThumbnailSize)
			.HeightOverride(PV::PresetBrowser::ThumbnailSize)
			[
				AssetThumbnail->MakeThumbnailWidget(ThumbnailConfig)
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 2.f, 0.f, 0.f)
		.HAlign(HAlign_Center)
		[
			SNew(STextBlock)
			.Text(this, &SPVGrowthPresetTile::GetPresetName)
			.WrapTextAt(PV::PresetBrowser::ThumbnailSize)
			.Justification(ETextJustify::Center)
		]
	];
}

FText SPVGrowthPresetTile::GetPresetName() const
{
	return FText::FromName(PresetAsset.AssetName);
}
