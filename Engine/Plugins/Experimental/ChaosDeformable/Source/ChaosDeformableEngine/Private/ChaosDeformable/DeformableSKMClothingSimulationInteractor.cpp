// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/DeformableSKMClothingSimulationInteractor.h"
#include "ChaosDeformable/DeformableSKMClothingAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableSKMClothingSimulationInteractor)

UDeformableAssetInteractor* UDeformableSKMClothingSimulationInteractor::GetClothingModelInteractor(const FName ClothingAssetName, int32 AssetModelIndex) const
{
	return Cast<UDeformableAssetInteractor>(GetModelInteractor(ClothingAssetName, AssetModelIndex));
}

int32 UDeformableSKMClothingSimulationInteractor::GetNumClothingModels(const FName ClothingAssetName) const
{
	return GetNumModelInteractors(ClothingAssetName);
}

UChaosDeformableAssetInteractorBase* UDeformableSKMClothingSimulationInteractor::NewClothingInteractor(const UDeformableSKMClothingAssetBase* ClothingAsset)
{
	return Cast<const UDeformableSKMClothingAsset>(ClothingAsset) ? NewObject<UDeformableAssetInteractor>(this) : nullptr;
}

UChaosDeformableAssetInteractorBase* UDeformableSKMClothingSimulationInteractor::NewModelInteractor(UChaosDeformableAssetInteractorBase* ClothingInteractor)
{
	return NewObject<UDeformableAssetInteractor>(ClothingInteractor);
}
