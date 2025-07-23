// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetSKMSimulationFactory.h"
#include "ChaosCloth/ChaosClothingSimulation.h"
#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetSKMSimulationFactory)

#define LOCTEXT_NAMESPACE "ChaosClothAssetSKMSimulationFactory"

IClothingSimulation* UChaosClothAssetSKMSimulationFactory::CreateSimulation()
{
	IClothingSimulation* Simulation = nullptr;  // new Chaos::FClothingSimulation();
	return Simulation;
}

void UChaosClothAssetSKMSimulationFactory::DestroySimulation(IClothingSimulation* InSimulation)
{
    delete InSimulation;
}

bool UChaosClothAssetSKMSimulationFactory::SupportsAsset(UClothingAssetBase* InAsset)
{
    return Cast<UChaosClothAssetSKMClothingAsset>(InAsset) != nullptr;
}

bool UChaosClothAssetSKMSimulationFactory::SupportsRuntimeInteraction()
{
    return false;  // TODO
}

UClothingSimulationInteractor* UChaosClothAssetSKMSimulationFactory::CreateInteractor()
{
	return nullptr;// NewObject<UChaosClothAssetSimulationInteractor>(GetTransientPackage());  // TODO
}

#undef LOCTEXT_NAMESPACE
