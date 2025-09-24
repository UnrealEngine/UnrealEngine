// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosCloth/ChaosClothingSimulationFactory.h"
#include "ChaosCloth/ChaosClothConfig.h"
#include "ChaosCloth/ChaosClothingSimulation.h"
#include "ChaosCloth/ChaosWeightMapTarget.h"
#include "ChaosCloth/ChaosClothingSimulationInteractor.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosClothingSimulationFactory)

IClothingSimulationInterface* UChaosClothingSimulationFactory::CreateSimulation() const
{
	return new Chaos::FClothingSimulation();
}

void UChaosClothingSimulationFactory::DestroySimulation(IClothingSimulationInterface* InSimulation) const
{
	delete InSimulation;
}

bool UChaosClothingSimulationFactory::SupportsAsset(const UClothingAssetBase* InAsset) const
{
	return Cast<UClothingAssetCommon>(InAsset) != nullptr;
}

bool UChaosClothingSimulationFactory::SupportsRuntimeInteraction() const
{
	return true;
}

UClothingSimulationInteractor* UChaosClothingSimulationFactory::CreateInteractor()
{
	return NewObject<UChaosClothingSimulationInteractor>(GetTransientPackage());
}

TArrayView<const TSubclassOf<UClothConfigBase>> UChaosClothingSimulationFactory::GetClothConfigClasses() const
{
	static const TArray<TSubclassOf<UClothConfigBase>> ClothConfigClasses(
		{
			TSubclassOf<UClothConfigBase>(UChaosClothConfig::StaticClass()),
			TSubclassOf<UClothConfigBase>(UChaosClothSharedSimConfig::StaticClass())
		});
	return ClothConfigClasses;
}

const UEnum* UChaosClothingSimulationFactory::GetWeightMapTargetEnum() const
{
	return StaticEnum<EChaosWeightMapTarget>();
}

