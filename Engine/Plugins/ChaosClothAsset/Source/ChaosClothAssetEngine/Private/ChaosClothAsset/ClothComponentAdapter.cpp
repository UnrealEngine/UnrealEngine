// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothComponentAdapter.h"

namespace UE::Chaos::ClothAsset
{
	void IClothComponentAdapter::GatherSimulationGroups(TArray<FSimulationGroupDescriptor>& OutSimulationGroups) const
	{
		GatherModelSimulationGroups<UChaosClothAssetBase>(GetAssets(), OutSimulationGroups);
	}

	TSharedPtr<const FChaosClothSimulationModel> IClothComponentAdapter::GetActiveClothSimulationModel(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		return Asset ? Asset->GetClothSimulationModel(ModelIndex) : nullptr;
	}
}
