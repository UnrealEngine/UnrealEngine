// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaSeedDataAsset.h"

#include "Helpers/PVJSONHelper.h"

void UMegaSeedDataAsset::LoadFromVariantFiles(const TMap<FString, FString>& InVariantFiles)
{
	for (const auto& [VariantName, VariantFile] : InVariantFiles)
	{
		FManagedArrayCollection Collection;
		if (FString OutError; PV::LoadMegaSeedJsonToCollection(Collection, VariantFile, OutError))
		{
			Variants.Add(VariantName, Collection);
		}
	}
}
