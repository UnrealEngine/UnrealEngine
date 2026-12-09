// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Widgets/SCompoundWidget.h"

class FAssetThumbnailPool;

/** One tile in the Growth Preset Browser's grid: a live-rendered preview thumbnail plus the preset's asset name. */
class SPVGrowthPresetTile : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPVGrowthPresetTile)
		{}
		SLATE_ARGUMENT(FAssetData, PresetAsset)
		SLATE_ARGUMENT(TSharedPtr<FAssetThumbnailPool>, ThumbnailPool)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	FText GetPresetName() const;

	FAssetData PresetAsset;
	TSharedPtr<class FAssetThumbnail> AssetThumbnail;
};
