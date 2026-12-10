// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "ChaosCloth/ChaosSimulationConfigBase.h"

struct FManagedArrayCollection;

namespace Chaos
{
	// Unified deformable simulation properties, one collection per LOD for both cloth and flesh pieces
	class FDeformableSimulationConfig final : public FSimulationConfigBase
	{
	public:
		CHAOSDEFORMABLE_API FDeformableSimulationConfig(const TArray<TSharedPtr<const FManagedArrayCollection>>& InPropertyCollections);
		CHAOSDEFORMABLE_API virtual ~FDeformableSimulationConfig() override;

		FDeformableSimulationConfig() = delete;
		FDeformableSimulationConfig(const FDeformableSimulationConfig&) = delete;
		FDeformableSimulationConfig(FDeformableSimulationConfig&&) = delete;
		FDeformableSimulationConfig& operator=(const FDeformableSimulationConfig&) = delete;
		FDeformableSimulationConfig& operator=(FDeformableSimulationConfig&&) = delete;

		/** Return the facade carrying the LOD-invariant keys, which live in the LOD 0 collection by convention. */
		const Softs::FCollectionPropertyConstFacade& GetLODInvariantProperties() const { return GetProperties(0); }
	};
} // namespace Chaos
