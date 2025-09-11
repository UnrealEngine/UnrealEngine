// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProceduralVegetationPreset.h"

#include "Helpers/PVJSONHelper.h"

void UProceduralVegetationPreset::LoadFromVariantFiles(const TMap<FString, FString>& InVariantFiles)
{
	for (const auto& [VariantName, VariantFile] : InVariantFiles)
	{
		FManagedArrayCollection Collection;
		if (FString OutError; PV::LoadMegaPlantsJsonToCollection(Collection, VariantFile, OutError))
		{
			Variants.Add(VariantName, Collection);
		}
	}
}
