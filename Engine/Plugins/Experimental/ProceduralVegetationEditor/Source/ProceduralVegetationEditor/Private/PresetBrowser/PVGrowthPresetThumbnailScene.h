// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Vector.h"
#include "ThumbnailHelpers.h"

class UProceduralVegetationGrowerPreset;
class UPVSkeletonVisualizerComponent;

/** Persistent thumbnail scene that renders one UProceduralVegetationGrowerPreset's grown skeleton/mesh at a time. */
class FPVGrowthPresetThumbnailScene : public FThumbnailPreviewScene
{
public:
	FPVGrowthPresetThumbnailScene();

	/** Grows Preset and sets up the scene to display it in the next CreateView(). */
	void SetPreset(const UProceduralVegetationGrowerPreset* Preset, bool bUseMeshPreview);

protected:
	//~ Begin FThumbnailPreviewScene
	virtual void GetViewMatrixParameters(const float InFOVDegrees, FVector& OutOrigin, float& OutOrbitPitch, float& OutOrbitYaw, float& OutOrbitZoom) const override;
	//~ End FThumbnailPreviewScene

private:
	// Kept alive by FPreviewScene::Components (AddComponent registers it as a GC-referenced scene component,
	// same lifetime model FGeometryCollectionThumbnailScene uses for its preview actor) - a raw pointer is enough.
	UPVSkeletonVisualizerComponent* SkeletonVisualizerComponent = nullptr;
};
