// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosClothAsset/ClothAsset.h"
#include "OutfitAsset.generated.h"

class USkeletalMesh;
class UDataflow;

/**
 * Outfit asset for character clothing and simulation.
 */
UCLASS(Experimental, HideCategories = Object, BlueprintType)
class CHAOSOUTFITASSETENGINE_API UChaosOutfitAsset final : public UChaosClothAsset
{
	GENERATED_BODY()
public:
	UChaosOutfitAsset(const FObjectInitializer& ObjectInitializer);
	UChaosOutfitAsset(FVTableHelper& Helper);  // This is declared so we can use TUniquePtr<FClothSimulationModel> with just a forward declare of that class
	virtual ~UChaosOutfitAsset() override;
};
