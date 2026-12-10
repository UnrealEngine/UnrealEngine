// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformableBase/DeformableComponentAdapterBase.h"

struct FChaosDeformableSimulationModelBase;

namespace UE::Chaos::Deformable
{
	class IDeformableComponentAdapter : public UE::Chaos::Deformable::IDeformableComponentAdapterBase
	{
	public:
		/** Return the deformable assets simulated by this adapter's proxy; they all share the proxy's solver. */
		virtual TArray<const UDeformableAsset*> GetAssets() const = 0;

		/** Return the asset whose solver-level settings feed the shared solver: the first asset with a simulated model, matching cloth's convention. */
		const UDeformableAsset* GetSolverConfigAsset() const
		{
			for (const UDeformableAsset* const Asset : GetAssets())
			{
				const int32 NumModels = Asset ? Asset->GetNumSimulationModels() : 0;
				for (int32 ModelIndex = 0; ModelIndex < NumModels; ++ModelIndex)
				{
					if (GetSimulationGroupId(Asset, ModelIndex) != INDEX_NONE)
					{
						return Asset;
					}
				}
			}
			return nullptr;
		}

		/** Return the deformable simulation model at ModelIndex for the given asset. */
		virtual TSharedPtr<const FChaosDeformableSimulationModelBase> GetActiveDeformableSimulationModel(const UDeformableAsset* Asset, int32 ModelIndex) const
		{
			return Asset ? Asset->GetSimulationModel(ModelIndex) : nullptr;
		}

		/** One simulation group's composition: its render group id and the asset models recomposing it, in bind order. */
		using FSimulationGroupDescriptor = TSimulationGroupDescriptor<UDeformableAsset>;

		/**
		 * Append a descriptor for every simulation group to write simulation data for.
		 * Each group keys a render section and a slot of the simulation data map, and lists its asset and model pairs in recomposition order.
		 */
		virtual void GatherSimulationGroups(TArray<FSimulationGroupDescriptor>& OutSimulationGroups) const
		{
			GatherModelSimulationGroups<UDeformableAsset>(GetAssets(), OutSimulationGroups);
		}

	protected:
		virtual ~IDeformableComponentAdapter() = default;
	};
}
