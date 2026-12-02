// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosDeformableBaseTools/DeformableAssetThumbnailRendererBase.h"

#include "DeformableAssetThumbnailRenderer.generated.h"

/**
 * Renders a preview scene to be used as a thumbnail for a deformable asset
 */
UCLASS()
class UDeformableAssetThumbnailRenderer : public UChaosDeformableAssetThumbnailRendererBase
{
	GENERATED_BODY()

	virtual bool CanVisualizeAsset(UObject* Object) override;

protected:
	virtual TSubclassOf<USkinnedMeshComponent> GetPreviewComponentClass() const override;
};
