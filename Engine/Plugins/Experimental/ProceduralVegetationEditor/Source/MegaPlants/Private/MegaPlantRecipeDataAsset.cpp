// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantRecipeDataAsset.h"

#include "Helpers/MegaPlantJSONHelper.h"

class UPCGMegaPlantFoliageSettings;

void UMegaPlantRecipeDataAsset::LoadFromVariantFiles(const TMap<FString, FString>& InVariantFiles)
{
	for (const auto& [VariantName, VariantFile] : InVariantFiles)
	{
		FManagedArrayCollection Collection;
		if (FString OutError; MegaPlants::LoadMegaPlantJsonToCollection(Collection, VariantFile, OutError))
		{
			Variants.Add(VariantName, Collection);
		}
	}
}
