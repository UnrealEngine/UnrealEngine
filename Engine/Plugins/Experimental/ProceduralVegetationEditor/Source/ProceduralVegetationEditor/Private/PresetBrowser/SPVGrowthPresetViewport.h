// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Box.h"
#include "Math/Rotator.h"
#include "SEditorViewport.h"
#include "UObject/GCObject.h"

class FAdvancedPreviewScene;
class FPVGrowthPresetViewportClient;
class UProceduralVegetationGrowerPreset;
class UPVSkeletonVisualizerComponent;

/** Live, orbitable 3D preview of whichever preset is currently selected in the Growth Preset Browser's grid. */
class SPVGrowthPresetViewport : public SEditorViewport, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SPVGrowthPresetViewport) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/**
	 * Grows Preset (or clears the preview if null). With bAutoFrame the camera re-frames on the preset's own
	 * bounds; the compare view passes false and frames every pane on the shared union box instead.
	 */
	void SetPreset(const UProceduralVegetationGrowerPreset* Preset, bool bUseMeshPreview, bool bAutoFrame = true);

	/** Bounds of the currently previewed growth, in this pane's scene space. Invalid box when nothing is shown. */
	FBox GetPreviewBounds() const;

	/** Frames the camera on Box (used by the compare view to give every pane the same framing). */
	void FrameBox(const FBox& Box);

	/** Camera accessors used by the compare view to mirror one pane's camera onto the others. */
	void GetCameraTransform(FVector& OutLocation, FRotator& OutRotation) const;
	void SetCameraTransform(const FVector& Location, const FRotator& Rotation);

	//~ Begin FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("SPVGrowthPresetViewport"); }
	//~ End FGCObject

protected:
	//~ Begin SEditorViewport
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
	//~ End SEditorViewport

private:
	TSharedPtr<FAdvancedPreviewScene> PreviewScene;
	TSharedPtr<FPVGrowthPresetViewportClient> ViewportClient;

	TObjectPtr<UPVSkeletonVisualizerComponent> SkeletonVisualizerComponent;
};
