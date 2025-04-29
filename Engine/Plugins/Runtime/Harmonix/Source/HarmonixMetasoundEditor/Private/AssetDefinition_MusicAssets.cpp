// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_MusicAssets.h"
#include "HarmonixMetasound/DataTypes/HarmonixMetasoundMusicAsset.h"
#include "HarmonixMetasoundSlateStyle.h"

TSoftClassPtr<UObject> UAssetDefinition_MetasoundMusic::GetAssetClass() const
{
	return UHarmonixMetasoundMusicAsset::StaticClass();
}

FText UAssetDefinition_MetasoundMusic::GetAssetDisplayName() const
{
	return NSLOCTEXT("AssetTypeActions", "HarmonixMetasoundMusicDefinition", "Harmonix MetaSound Music Asset");
}

FLinearColor  UAssetDefinition_MetasoundMusic::GetAssetColor() const
{
	return FLinearColor(1.0f, 0.5f, 0.0f);
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_MetasoundMusic::GetAssetCategories() const
{
	static const auto Categories = { EAssetCategoryPaths::Audio / NSLOCTEXT("Harmonix", "HmxAssetCategoryName", "Harmonix") };
	return Categories;
}

bool UAssetDefinition_MetasoundMusic::CanImport() const
{
	return false;
}

const FSlateBrush* UAssetDefinition_MetasoundMusic::GetIconBrush(const FAssetData& InAssetData, const FName InClassName) const
{
	return HarmonixMetasoundEditor::FSlateStyle::Get().GetBrush("HarmonixMetasoundEditor.MetasoundMusic.Icon");
}

const FSlateBrush* UAssetDefinition_MetasoundMusic::GetThumbnailBrush(const FAssetData& InAssetData, const FName InClassName) const
{
	return HarmonixMetasoundEditor::FSlateStyle::Get().GetBrush("HarmonixMetasoundEditor.MetasoundMusic.Thumbnail");
}
