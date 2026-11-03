// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// FVector2D below. Unity builds get it from a blob neighbour; the farm's non-unity build does not.
#include "CoreMinimal.h"

class FRenderTarget;
class UUnrealCanvasSpatialAnnotationComponent;

namespace UnrealCanvasSpatialAnnotation
{
	void RegisterLabelDrawing();

	/** Also removes the click handler below. */
	void UnregisterLabelDrawing();

	/** Installs the label-click handler. Needs Slate, so call it once the engine loop is up. */
	void RegisterLabelClickHandling();

	void SetLabelsVisible(bool bVisible);
	bool AreLabelsVisible();

	/** Annotation whose label covers PixelPos in RenderTarget's viewport, topmost first. Game thread. */
	UUnrealCanvasSpatialAnnotationComponent* HitTestLabelAt(const FRenderTarget* RenderTarget, FVector2D PixelPos);
}
