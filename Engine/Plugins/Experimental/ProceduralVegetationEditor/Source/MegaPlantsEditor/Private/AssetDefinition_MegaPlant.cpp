// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_MegaPlant.h"
#include "MegaPlantEditor.h"
#include "MegaPlant.h"

FText UAssetDefinition_MegaPlant::GetAssetDisplayName() const
{
	return INVTEXT("MegaPlant");
}

FLinearColor UAssetDefinition_MegaPlant::GetAssetColor() const
{
	return FColor::Green;
}

TSoftClassPtr<UObject> UAssetDefinition_MegaPlant::GetAssetClass() const
{
	return UMegaPlant::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_MegaPlant::GetAssetCategories() const
{
	static const auto Categories = { EAssetCategoryPaths::Foliage };
	return Categories;
}

EAssetCommandResult UAssetDefinition_MegaPlant::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	for (UMegaPlant* MegaPlant : OpenArgs.LoadObjects<UMegaPlant>())
	{
		const TSharedRef<FMegaPlantEditor> MegaPlantEditor = MakeShared<FMegaPlantEditor>();
		MegaPlantEditor->Initialize(EToolkitMode::Standalone, OpenArgs.ToolkitHost, MegaPlant);
	}

	return EAssetCommandResult::Handled;
}
