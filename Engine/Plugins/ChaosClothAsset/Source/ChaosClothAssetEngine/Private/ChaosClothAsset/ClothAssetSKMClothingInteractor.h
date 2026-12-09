// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosClothAsset/ClothAssetInteractor.h"
#include "ClothAssetSKMClothingInteractor.generated.h"

/**
 * One aggregate interactor per Clothing Data, with a stable identity for its lifetime.
 * Drives every asset model through a child interactor per model, refreshed on facade revision change during Sync.
 */
UCLASS(Transient, NotBlueprintType, Hidden, HideDropdown, MinimalAPI)
class UChaosClothAssetSKMClothingInteractor final : public UChaosClothAssetInteractor
{
	GENERATED_BODY()
};
