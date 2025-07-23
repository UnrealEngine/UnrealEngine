// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ClothingSimulationFactory.h"
#include "ClothAssetSKMSimulationFactory.generated.h"

class UClothConfigBase;

UCLASS(MinimalAPI)
class UChaosClothAssetSKMSimulationFactory final : public UClothingSimulationFactory
{
	GENERATED_BODY()
public:
	//~ Begin UClothingSimulationFactory Interface
	virtual IClothingSimulation* CreateSimulation() override;
	virtual void DestroySimulation(IClothingSimulation* InSimulation) override;
	virtual bool SupportsAsset(UClothingAssetBase* InAsset) override;

	virtual bool SupportsRuntimeInteraction() override;
	virtual UClothingSimulationInteractor* CreateInteractor() override;

	virtual TArrayView<const TSubclassOf<UClothConfigBase>> GetClothConfigClasses() const override
	{
		return TArrayView<const TSubclassOf<UClothConfigBase>>();
	}

	const UEnum* GetWeightMapTargetEnum() const override
	{
		return nullptr;
	}
	//~ End UClothingSimulationFactory Interface
};
