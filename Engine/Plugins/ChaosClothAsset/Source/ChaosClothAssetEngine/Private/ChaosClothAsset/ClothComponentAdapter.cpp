// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
