// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetSKMClothingInteractor.h"
#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetSKMClothingInteractor)

void UChaosClothAssetSKMClothingInteractor::Initialize(const UChaosClothAssetSKMClothingAsset* InClothingAsset, int32 InClothingId)
{
	ClothingId = InClothingId;
	ClothingAsset = InClothingAsset;

	// One child per asset model, their property facades are set during Sync
	ChildModelInteractors.Reset(InClothingAsset->GetNumAssetModels());
	for (int32 AssetModelIndex = 0; AssetModelIndex < InClothingAsset->GetNumAssetModels(); ++AssetModelIndex)
	{
		ChildModelInteractors.Emplace(NewObject<UChaosClothAssetInteractor>(this));
	}
}
