// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
