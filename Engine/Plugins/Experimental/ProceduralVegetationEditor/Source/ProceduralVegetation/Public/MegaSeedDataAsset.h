// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "MegaSeedDataAsset.generated.h"

UCLASS(BlueprintType)
class PROCEDURALVEGETATION_API UMegaSeedDataAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="MegaSeed")
	TMap<FString, FManagedArrayCollection> Variants;

public:
	void LoadFromVariantFiles(const TMap<FString, FString>& InVariantFiles);
};
