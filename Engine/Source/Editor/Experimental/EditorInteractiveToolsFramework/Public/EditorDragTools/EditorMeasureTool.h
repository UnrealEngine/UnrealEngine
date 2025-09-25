// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorDragToolBehaviorTarget.h"

class FCanvas;

class FEditorMeasureTool : public FEditorDragToolBehaviorTarget
{
public:
	explicit FEditorMeasureTool(FEditorViewportClient* InViewportClient);

	virtual void Render(const FSceneView* InView,FCanvas* InCanvas, EViewInteractionState InInteractionState) override;

	//~ Begin IViewportClickDragBehaviorTarget
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	virtual void OnDragStart(const FInputDeviceRay& InPressPos) override;
	virtual void OnDrag(const FInputDeviceRay& InDragPos) override;
	//~ End IViewportClickDragBehaviorTarget

private:
	/**
	 * Gets the world-space snapped position of the specified pixel position
	 */
	FVector2D GetSnappedPixelPos(FVector2D InPixelPos) const;

	/** Pixel-space positions for start and end */
	FVector2D PixelStart, PixelEnd;
};
