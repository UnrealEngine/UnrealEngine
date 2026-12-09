// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PresetBrowser/PVGrowthPresetThumbnailRenderer.h"
#include "ShowFlags/PostProcessShowFlags.h"
#include "ShowFlags/PrimitiveShowFlags.h"

#include "DataAssets/ProceduralVegetationGrowerPreset.h"
#include "PresetBrowser/PVGrowthPresetThumbnailScene.h"
#include "SceneView.h"
#include "ShowFlags.h"

bool UPVGrowthPresetThumbnailRenderer::CanVisualizeAsset(UObject* Object)
{
	return IsValid(Cast<UProceduralVegetationGrowerPreset>(Object));
}

void UPVGrowthPresetThumbnailRenderer::Draw(UObject* Object, int32 X, int32 Y, uint32 Width, uint32 Height, FRenderTarget* RenderTarget, FCanvas* Canvas, bool bAdditionalViewFamily)
{
	UProceduralVegetationGrowerPreset* Preset = Cast<UProceduralVegetationGrowerPreset>(Object);
	if (!IsValid(Preset))
	{
		return;
	}

	if (ThumbnailScene == nullptr)
	{
		ThumbnailScene = new FPVGrowthPresetThumbnailScene();
	}

	// Thumbnails always use the solid mesh preview: they are small identification pictures, and flipping
	// them alongside the browser's viewport-fidelity toggle would force a re-render of every tile.
	ThumbnailScene->SetPreset(Preset, /*bUseMeshPreview*/true);

	FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(RenderTarget, ThumbnailScene->GetScene(), FEngineShowFlags(ESFIM_Game))
		.SetTime(UThumbnailRenderer::GetTime())
		.SetAdditionalViewFamily(bAdditionalViewFamily));

	ViewFamily.EngineShowFlags.DisableAdvancedFeatures();
	ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().MotionBlur = 0;
	ViewFamily.EngineShowFlags.AsMutable<FPrimitiveShowFlags>().LOD = 0;

	RenderViewFamily(Canvas, &ViewFamily, ThumbnailScene->CreateView(&ViewFamily, X, Y, Width, Height));
}

void UPVGrowthPresetThumbnailRenderer::BeginDestroy()
{
	if (ThumbnailScene != nullptr)
	{
		delete ThumbnailScene;
		ThumbnailScene = nullptr;
	}

	Super::BeginDestroy();
}
