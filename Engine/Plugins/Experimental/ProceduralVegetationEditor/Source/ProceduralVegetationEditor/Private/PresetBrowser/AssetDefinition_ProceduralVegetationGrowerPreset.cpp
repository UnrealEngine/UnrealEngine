// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PresetBrowser/AssetDefinition_ProceduralVegetationGrowerPreset.h"

#include "DataAssets/ProceduralVegetationGrowerPreset.h"
#include "PresetBrowser/PVGrowthPresetBrowserRegistration.h"

FText UAssetDefinition_ProceduralVegetationGrowerPreset::GetAssetDisplayName() const
{
	return NSLOCTEXT("AssetDefinition_ProceduralVegetationGrowerPreset", "AssetDisplayName", "Procedural Vegetation Grower Preset");
}

FLinearColor UAssetDefinition_ProceduralVegetationGrowerPreset::GetAssetColor() const
{
	return FColor::Green;
}

TSoftClassPtr<UObject> UAssetDefinition_ProceduralVegetationGrowerPreset::GetAssetClass() const
{
	return UProceduralVegetationGrowerPreset::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_ProceduralVegetationGrowerPreset::GetAssetCategories() const
{
	static const auto Categories = { EAssetCategoryPaths::Foliage };
	return Categories;
}

EAssetCommandResult UAssetDefinition_ProceduralVegetationGrowerPreset::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	// With the browser enabled, double-clicking a preset opens it there; otherwise fall back to the
	// default property editor this asset type has always opened with.
	if (!PV::PresetBrowser::IsEnabled())
	{
		return Super::OpenAssets(OpenArgs);
	}

	for (UProceduralVegetationGrowerPreset* Preset : OpenArgs.LoadObjects<UProceduralVegetationGrowerPreset>())
	{
		PV::PresetBrowser::OpenAndSelect(Preset);
	}

	return EAssetCommandResult::Handled;
}
