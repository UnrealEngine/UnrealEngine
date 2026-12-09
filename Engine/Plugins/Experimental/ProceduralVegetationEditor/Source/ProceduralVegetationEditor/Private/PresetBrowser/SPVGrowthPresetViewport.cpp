// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PresetBrowser/SPVGrowthPresetViewport.h"

#include "AdvancedPreviewScene.h"
#include "Components/DynamicMeshComponent.h"
#include "PresetBrowser/PVGrowthPresetPreviewBuilder.h"
#include "PresetBrowser/PVGrowthPresetViewportClient.h"
#include "Visualizations/PVSkeletonVisualizerComponent.h"

void SPVGrowthPresetViewport::Construct(const FArguments& InArgs)
{
	SEditorViewport::Construct(SEditorViewport::FArguments());
}

void SPVGrowthPresetViewport::SetPreset(const UProceduralVegetationGrowerPreset* Preset, bool bUseMeshPreview, bool bAutoFrame)
{
	if (!Preset)
	{
		// Propagate: the mesh preview and point instances are attached child components, and a parent-only
		// SetVisibility does not touch children.
		SkeletonVisualizerComponent->SetVisibility(false, /*bPropagateToChildren*/true);
		return;
	}

	SkeletonVisualizerComponent->SetVisibility(true, /*bPropagateToChildren*/true);
	FPVGrowthPresetPreview::Regenerate(Preset, SkeletonVisualizerComponent, bUseMeshPreview);
	SkeletonVisualizerComponent->UpdateBounds();

	if (bAutoFrame)
	{
		FrameBox(SkeletonVisualizerComponent->Bounds.GetBox());
	}
}

FBox SPVGrowthPresetViewport::GetPreviewBounds() const
{
	if (SkeletonVisualizerComponent && SkeletonVisualizerComponent->IsVisible())
	{
		return SkeletonVisualizerComponent->Bounds.GetBox();
	}

	return FBox(ForceInit);
}

void SPVGrowthPresetViewport::FrameBox(const FBox& Box)
{
	if (ViewportClient.IsValid() && Box.IsValid)
	{
		ViewportClient->FocusViewportOnBox(Box, /*bInstant*/true);
	}
}

void SPVGrowthPresetViewport::GetCameraTransform(FVector& OutLocation, FRotator& OutRotation) const
{
	if (ViewportClient.IsValid())
	{
		OutLocation = ViewportClient->GetViewLocation();
		OutRotation = ViewportClient->GetViewRotation();
	}
}

void SPVGrowthPresetViewport::SetCameraTransform(const FVector& Location, const FRotator& Rotation)
{
	if (ViewportClient.IsValid())
	{
		ViewportClient->SetViewLocation(Location);
		ViewportClient->SetViewRotation(Rotation);
		ViewportClient->Invalidate();
	}
}

void SPVGrowthPresetViewport::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(SkeletonVisualizerComponent);
}

TSharedRef<FEditorViewportClient> SPVGrowthPresetViewport::MakeEditorViewportClient()
{
	PreviewScene = MakeShareable(new FAdvancedPreviewScene(FPreviewScene::ConstructionValues()));

	SkeletonVisualizerComponent = NewObject<UPVSkeletonVisualizerComponent>(GetTransientPackage(), NAME_None, RF_Transient);

	// Registering the parent does not register its attached subobjects, and the mesh-preview geometry lives
	// on the child DynamicMesh component. The point-sphere ISM child is deliberately NOT registered: its
	// spheres are the skeleton-edit-tool affordance, and the browser shows a plain mesh preview instead.
	PreviewScene->AddComponent(SkeletonVisualizerComponent, FTransform::Identity);
	PreviewScene->AddComponent(SkeletonVisualizerComponent->GetDynamicMeshComponent(), FTransform::Identity);

	SkeletonVisualizerComponent->SetVisibility(false, /*bPropagateToChildren*/true);

	ViewportClient = MakeShareable(new FPVGrowthPresetViewportClient(PreviewScene.ToSharedRef()));

	return ViewportClient.ToSharedRef();
}
