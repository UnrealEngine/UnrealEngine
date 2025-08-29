// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "MegaPlantRecipeDataAsset.generated.h"

class UMegaPlantGraph;

UCLASS(BlueprintType)
class MEGAPLANTS_API UMegaPlantRecipeDataAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Recipe")
	TMap<FString, FManagedArrayCollection> Variants;

public:
	void LoadFromVariantFiles(const TMap<FString, FString>& InVariantFiles);
};
