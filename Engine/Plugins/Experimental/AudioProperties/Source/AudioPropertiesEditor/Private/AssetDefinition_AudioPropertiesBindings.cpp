// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_AudioPropertiesBindings.h"

TConstArrayView<FAssetCategoryPath> UAssetDefinition_AudioPropertiesBindings::GetAssetCategories() const
{
	static const auto Categories = { FAssetCategoryPath(EAssetCategoryPaths::Audio, NSLOCTEXT("AssetTypeActions", "AssetAudioPropertiesSubMenu", "Audio Properties")) };
	return Categories;
}