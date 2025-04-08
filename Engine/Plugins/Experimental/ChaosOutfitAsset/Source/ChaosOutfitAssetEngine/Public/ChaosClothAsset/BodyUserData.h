// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/AssetUserData.h"
#include "BodyUserData.generated.h"

/**
 * Asset user data attached to the merged body and face skeletal mesh.
 */
UCLASS()
class CHAOSOUTFITASSETENGINE_API UChaosOutfitAssetBodyUserData : public UAssetUserData
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, Category = "Measurements")
	TMap<FString, float> Measurements;
};
