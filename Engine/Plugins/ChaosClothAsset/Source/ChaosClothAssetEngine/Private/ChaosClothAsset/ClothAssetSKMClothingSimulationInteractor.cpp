// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/ClothAssetSKMClothingSimulationInteractor.h"
#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"
#include "ChaosClothAsset/ClothAssetSKMClothingInteractor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetSKMClothingSimulationInteractor)

UChaosClothAssetInteractor* UChaosClothAssetSKMClothingSimulationInteractor::GetClothingModelInteractor(const FName ClothingAssetName, int32 AssetModelIndex) const
{
	return Cast<UChaosClothAssetInteractor>(GetModelInteractor(ClothingAssetName, AssetModelIndex));
}

int32 UChaosClothAssetSKMClothingSimulationInteractor::GetNumClothingModels(const FName ClothingAssetName) const
{
	return GetNumModelInteractors(ClothingAssetName);
}

UChaosDeformableAssetInteractorBase* UChaosClothAssetSKMClothingSimulationInteractor::NewClothingInteractor(const UDeformableSKMClothingAssetBase* ClothingAsset)
{
	return Cast<const UChaosClothAssetSKMClothingAsset>(ClothingAsset) ? NewObject<UChaosClothAssetSKMClothingInteractor>(this) : nullptr;
}

UChaosDeformableAssetInteractorBase* UChaosClothAssetSKMClothingSimulationInteractor::NewModelInteractor(UChaosDeformableAssetInteractorBase* ClothingInteractor)
{
	return NewObject<UChaosClothAssetInteractor>(ClothingInteractor);
}
