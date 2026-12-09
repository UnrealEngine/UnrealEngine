// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformableBaseTools/DeformableAssetThumbnailRendererBase.h"

#include "ClothAssetThumbnailRenderer.generated.h"

/**
 * Renders a preview scene to be used as a thumbnail for a cloth or an outfit asset
 */
UCLASS(MinimalAPI)
class UChaosClothAssetThumbnailRenderer_Internal : public UChaosDeformableAssetThumbnailRendererBase
{
	GENERATED_BODY()

	virtual bool CanVisualizeAsset(UObject* Object) override;

protected:
	virtual TSubclassOf<USkinnedMeshComponent> GetPreviewComponentClass() const override;
};
