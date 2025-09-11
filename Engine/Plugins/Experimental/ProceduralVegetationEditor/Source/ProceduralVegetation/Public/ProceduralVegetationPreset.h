// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "ProceduralVegetationPreset.generated.h"

UCLASS(BlueprintType)
class PROCEDURALVEGETATION_API UProceduralVegetationPreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Preset Data")
	TMap<FString, FManagedArrayCollection> Variants;

public:
	void LoadFromVariantFiles(const TMap<FString, FString>& InVariantFiles);
};
