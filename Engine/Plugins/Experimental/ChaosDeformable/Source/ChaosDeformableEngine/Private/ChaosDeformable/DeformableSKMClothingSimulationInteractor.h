// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformable/DeformableAssetInteractor.h"
#include "ChaosDeformableBase/DeformableSKMClothingSimulationInteractorBase.h"
#include "DeformableSKMClothingSimulationInteractor.generated.h"

/** Simulation interactor for Deformable Assets running through a Skeletal Mesh simulation. */
UCLASS(Transient, BlueprintType)
class UDeformableSKMClothingSimulationInteractor final : public UDeformableSKMClothingSimulationInteractorBase
{
	GENERATED_BODY()

public:
	/** Return the interactor driving a single asset model of the named Clothing Data, or null when there is none. */
	UFUNCTION(BlueprintCallable, Category = ClothingSimulation)
	UDeformableAssetInteractor* GetClothingModelInteractor(const FName ClothingAssetName, int32 AssetModelIndex) const;

	/** Return the number of asset models of the named Clothing Data, the valid range of the asset model index. */
	UFUNCTION(BlueprintCallable, Category = ClothingSimulation)
	int32 GetNumClothingModels(const FName ClothingAssetName) const;

private:
	//~ Begin UDeformableSKMClothingSimulationInteractorBase Interface
	virtual UChaosDeformableAssetInteractorBase* NewClothingInteractor(const UDeformableSKMClothingAssetBase* ClothingAsset) override;
	virtual UChaosDeformableAssetInteractorBase* NewModelInteractor(UChaosDeformableAssetInteractorBase* ClothingInteractor) override;
	//~ End UDeformableSKMClothingSimulationInteractorBase Interface
};
