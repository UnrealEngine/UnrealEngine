// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "ThumbnailRendering/DefaultSizedThumbnailRenderer.h"
#include "PVGrowthPresetThumbnailRenderer.generated.h"

class FPVGrowthPresetThumbnailScene;

/** Renders a UProceduralVegetationGrowerPreset's grown skeleton/mesh as its thumbnail (browser tiles and Content Browser). */
UCLASS(MinimalAPI)
class UPVGrowthPresetThumbnailRenderer : public UDefaultSizedThumbnailRenderer
{
	GENERATED_BODY()

public:
	//~ Begin UThumbnailRenderer
	virtual bool CanVisualizeAsset(UObject* Object) override;
	virtual void Draw(UObject* Object, int32 X, int32 Y, uint32 Width, uint32 Height, FRenderTarget* RenderTarget, FCanvas* Canvas, bool bAdditionalViewFamily) override;
	//~ End UThumbnailRenderer

	//~ Begin UObject
	virtual void BeginDestroy() override;
	//~ End UObject

private:
	FPVGrowthPresetThumbnailScene* ThumbnailScene = nullptr;
};
