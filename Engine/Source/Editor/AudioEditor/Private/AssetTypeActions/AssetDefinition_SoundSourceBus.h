// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundSourceBus.h"
#include "AssetTypeActions/AssetDefinition_SoundBase.h"

#include "AssetDefinition_SoundSourceBus.generated.h"

UCLASS()
class UAssetDefinition_SoundSourceBus : public UAssetDefinition_SoundBase
{
	GENERATED_BODY()

public:
	// UAssetDefinition Begin
	virtual FText GetAssetDisplayName() const override { return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_SoundSourceBus", "Source Bus"); }
	virtual FLinearColor GetAssetColor() const override { return FLinearColor(FColor(212, 97, 85)); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override { return USoundSourceBus::StaticClass(); }
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override
	{
		static const auto Categories = 
			{
				FAssetCategoryPath(EAssetCategoryPaths::Audio,
					NSLOCTEXT("AssetDefinition", "AssetDefinitionSoundSourceSubMenu", "Advanced"),
					FCategoryPath(NSLOCTEXT("AssetDefinition", "AssetDefinition_SoundSourceSubMenuSection", "Routing"), ECategoryMenuType::Section))
			};
		return Categories;
	}
	UE_DEPRECATED_OVERRIDE(5.5, "Please use the new GetThumbnailActionOverlay function")
	virtual TSharedPtr<SWidget> GetThumbnailOverlay(const FAssetData& InAssetData) const override { return nullptr; }
	virtual bool GetThumbnailActionOverlay(const FAssetData& InAssetData, FAssetActionThumbnailOverlayInfo& OutActionOverlayInfo) const override { return false; }
	// UAssetDefinition End
};
