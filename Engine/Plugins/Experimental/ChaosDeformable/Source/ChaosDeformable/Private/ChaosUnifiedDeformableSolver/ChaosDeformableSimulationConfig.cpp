// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"

namespace Chaos
{
	FDeformableSimulationConfig::FDeformableSimulationConfig(const TArray<TSharedPtr<const FManagedArrayCollection>>& InPropertyCollections)
	{
		constexpr bool bForceDirty = true;
		Initialize(InPropertyCollections, bForceDirty);
	}

	FDeformableSimulationConfig::~FDeformableSimulationConfig() = default;
}  // End namespace Chaos
