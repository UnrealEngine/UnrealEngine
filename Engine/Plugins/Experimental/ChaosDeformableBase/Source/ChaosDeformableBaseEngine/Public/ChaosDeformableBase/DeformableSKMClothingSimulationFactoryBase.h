// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ClothingSimulationFactory.h"
#include "ClothingSimulationInterface.h"
#include "DeformableSKMClothingSimulationFactoryBase.generated.h"

/**
 * Base clothing simulation factory for the deformable asset family.
 * Owns the shared interface defaults; derived classes supply the simulation object and the supported asset check.
 */
UCLASS(Abstract, MinimalAPI)
class UDeformableSKMClothingSimulationFactoryBase : public UClothingSimulationFactory
{
	GENERATED_BODY()

private:
	//~ Begin UClothingSimulationFactory Interface
	virtual void DestroySimulation(IClothingSimulationInterface* Simulation) const override
	{
		delete Simulation;
	}

	virtual bool SupportsRuntimeInteraction() const override
	{
		return false;
	}

	virtual UClothingSimulationInteractor* CreateInteractor() override
	{
		return nullptr;
	}

	virtual TArrayView<const TSubclassOf<UClothConfigBase>> GetClothConfigClasses() const override
	{
		return TArrayView<const TSubclassOf<UClothConfigBase>>();
	}

	virtual const UEnum* GetWeightMapTargetEnum() const override
	{
		return nullptr;
	}
	//~ End UClothingSimulationFactory Interface
};
