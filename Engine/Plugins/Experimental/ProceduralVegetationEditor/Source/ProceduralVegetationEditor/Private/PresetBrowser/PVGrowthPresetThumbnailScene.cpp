// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PresetBrowser/PVGrowthPresetThumbnailScene.h"

#include "Components/DynamicMeshComponent.h"
#include "DataAssets/ProceduralVegetationGrowerPreset.h"
#include "PresetBrowser/PVGrowthPresetPreviewBuilder.h"
#include "Visualizations/PVSkeletonVisualizerComponent.h"

FPVGrowthPresetThumbnailScene::FPVGrowthPresetThumbnailScene()
{
	SkeletonVisualizerComponent = NewObject<UPVSkeletonVisualizerComponent>(GetTransientPackage(), NAME_None, RF_Transient);

	// Registering the parent does not register its attached subobjects, and the mesh-preview geometry lives
	// on the child DynamicMesh component. The point-sphere ISM child is deliberately NOT registered: its
	// spheres are the skeleton-edit-tool affordance, and the browser shows a plain mesh preview instead.
	AddComponent(SkeletonVisualizerComponent, FTransform::Identity);
	AddComponent(SkeletonVisualizerComponent->GetDynamicMeshComponent(), FTransform::Identity);
}

void FPVGrowthPresetThumbnailScene::SetPreset(const UProceduralVegetationGrowerPreset* Preset, bool bUseMeshPreview)
{
	if (!Preset)
	{
		return;
	}

	FPVGrowthPresetPreview::Regenerate(Preset, SkeletonVisualizerComponent, bUseMeshPreview);
	SkeletonVisualizerComponent->UpdateBounds();
}

void FPVGrowthPresetThumbnailScene::GetViewMatrixParameters(const float InFOVDegrees, FVector& OutOrigin, float& OutOrbitPitch, float& OutOrbitYaw, float& OutOrbitZoom) const
{
	const float HalfFOVRadians = FMath::DegreesToRadians<float>(InFOVDegrees) * 0.5f;
	const float HalfMeshSize = FMath::Max(SkeletonVisualizerComponent->Bounds.SphereRadius, 1.0f) * 1.15f;
	const float BoundsZOffset = GetBoundsZOffset(SkeletonVisualizerComponent->Bounds);
	const float TargetDistance = HalfMeshSize / FMath::Tan(HalfFOVRadians);

	OutOrigin = FVector(0, 0, -BoundsZOffset);
	// Presets don't have a USceneThumbnailInfo asset to source an orbit angle from; a slightly-above,
	// slightly-off-axis default reads better for tall, thin plant shapes than a straight side-on view.
	OutOrbitPitch = -20.0f;
	OutOrbitYaw = -40.0f;
	OutOrbitZoom = TargetDistance;
}
