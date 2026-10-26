// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothComponentAdapter.h"

namespace UE::Chaos::ClothAsset
{
	void IClothComponentAdapter::GatherSimulationGroups(TArray<FSimulationGroupDescriptor>& OutSimulationGroups) const
	{
		// Default: one group per simulated model, plus one group per linked id sharing that model
		for (const UChaosClothAssetBase* const Asset : GetAssets())
		{
			const int32 NumModels = Asset ? Asset->GetNumClothSimulationModels() : 0;
			for (int32 ModelIndex = 0; ModelIndex < NumModels; ++ModelIndex)
			{
				for (int32 SimulationGroupId = GetSimulationGroupId(Asset, ModelIndex);
					SimulationGroupId != INDEX_NONE;
					SimulationGroupId = GetNextLinkedSimulationGroupId(SimulationGroupId))
				{
					FSimulationGroupDescriptor& Descriptor = OutSimulationGroups.AddDefaulted_GetRef();
					Descriptor.SimulationGroupId = SimulationGroupId;
					Descriptor.AssetModels.Emplace(Asset, ModelIndex);
				}
			}
		}
	}

	TSharedPtr<const FChaosClothSimulationModel> IClothComponentAdapter::GetActiveClothSimulationModel(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		return Asset ? Asset->GetClothSimulationModel(ModelIndex) : nullptr;
	}
}
