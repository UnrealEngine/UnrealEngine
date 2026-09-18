// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DoodleSlateSceneDrawParams.h"
#include "Geometry/DoodleGeoScene.h"
#include "Rendering/RenderingCommon.h"
#include "Templates/SharedPointer.h"

namespace UE::Doodle
{

/** Scene and draw parameters shared by the canvas drawers, so a caller can hold any drawer through this class rather than be templated on it. */
class FSlateCanvasDrawerBase : public ICustomSlateElement, public TSharedFromThis<FSlateCanvasDrawerBase>
{
public:
	FSlateCanvasDrawerBase();

	/** Sets how the next draw should be performed */
	void SetDrawParams_RenderThread(FSlateSceneDrawParams InDrawParams);

	/** Sets the geometry to draw from here on. Ignored while a draw is reading the current scene. */
	void SetGeometryScene_RenderThread(TSharedRef<const FGeometryScene> InGeometryScene);

	/** Sets which of the geometry primitives draw as selected. */
	virtual void SetSelectedPrimitives_RenderThread(TArray<int32> InSelectedPrimitives)
	{
	}

protected:
	/** Render thread copy of how the draw should be performed */
	FSlateSceneDrawParams DrawParams;

	/** Immutable ref to the geometry scene to draw. */
	TSharedRef<const FGeometryScene> GeometryScene;

	/** Set to true while geometry scene is being accessed */
	bool bGeometrySceneGuard = false;

	/** Determines if a warning was already emitted to avoid spamming the log for a large primitive that cannot fit in a batch (still drawn).  */
	bool bWarnedLargePrimitive = false;
};

} // UE::Doodle
