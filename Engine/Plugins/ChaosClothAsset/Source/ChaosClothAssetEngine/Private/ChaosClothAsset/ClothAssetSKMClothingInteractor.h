// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosClothAsset/ClothAssetInteractor.h"
#include "ClothAssetSKMClothingInteractor.generated.h"

class UChaosClothAssetSKMClothingAsset;
class UChaosClothAssetSKMClothingSimulationInteractor;

/**
 * One aggregate interactor per Clothing Data, with a stable identity for its lifetime.
 * Drives every asset model through a child interactor per model, refreshed on facade revision change during Sync.
 */
UCLASS(Transient, NotBlueprintType, Hidden, HideDropdown, MinimalAPI)
class UChaosClothAssetSKMClothingInteractor final : public UChaosClothAssetInteractor
{
	GENERATED_BODY()

private:
	friend UChaosClothAssetSKMClothingSimulationInteractor;

	void Initialize(const UChaosClothAssetSKMClothingAsset* InClothingAsset, int32 InClothingId);

	UPROPERTY()
	TObjectPtr<const UChaosClothAssetSKMClothingAsset> ClothingAsset;
};
