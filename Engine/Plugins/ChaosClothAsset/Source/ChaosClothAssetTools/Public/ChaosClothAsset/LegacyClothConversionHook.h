// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

class UChaosClothAsset;
class UClothingAssetCommon;

namespace UE::Chaos::ClothAsset
{
	/**
	 * Function-pointer hook that lets ChaosClothAssetTools delegate legacy UClothingAssetCommon →
	 * UChaosClothAsset conversion to FChaosClothAssetLegacyConverter::ConvertInto, which lives in
	 * the higher-level ChaosClothAssetDataflowNodes module. The dependency direction prevents a
	 * direct call (ChaosClothAssetDataflowNodes → ChaosClothAssetTools), so the higher module
	 * installs this hook on startup and the lower module invokes it when the right-click
	 * "Export to Chaos Cloth Asset" exporter runs.
	 *
	 * Returns true on success (TargetAsset has been populated by the new converter). Returns false
	 * when the hook is unregistered (caller should fall back to the legacy in-tree exporter logic)
	 * or the converter rejected the inputs.
	 */
	using FConvertLegacyClothingAssetIntoChaosClothAssetFn =
		TFunction<bool(const UClothingAssetCommon* /*Source*/, UChaosClothAsset* /*Target*/)>;

	CHAOSCLOTHASSETTOOLS_API extern FConvertLegacyClothingAssetIntoChaosClothAssetFn GConvertLegacyClothingAssetIntoChaosClothAsset;
}
