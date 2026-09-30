// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DoodleSlateCanvasDrawerFunctions.h"
#include "DoodleSlateSceneDrawParams.h"
#include "Geometry/DoodleGeoScene.h"
#include "Rendering/RenderingCommon.h"
#include "Templates/SharedPointer.h"

class FRHICommandListBase;

namespace UE::Doodle
{

/** Scene and draw parameters shared by the canvas drawers, so a caller can hold any drawer through this class rather than be templated on it. */
class FSlateCanvasDrawerBase : public ICustomSlateElement, public TSharedFromThis<FSlateCanvasDrawerBase>
{
public:
	FSlateCanvasDrawerBase();

	/** Sets how the next draw should be performed */
	void SetDrawParams_RenderThread(FSlateSceneDrawParams InDrawParams);

	/** 
	 * Sets the geometry to draw from here on. Ignored while a draw is reading the current scene.
	 * The geometry scene set from here must be immutable after this call.
	 */
	void SetGeometryScene_RenderThread(TSharedRef<const FGeometryScene> InGeometryScene);

	/** Sets which of the geometry primitives draw as selected. */
	virtual void SetSelectedPrimitives_RenderThread(TArray<int32> InSelectedPrimitives)
	{
	}

protected:
	/** Gets the GPU copy of the geometry scene, uploading it on the first draw after the scene was set. */
	const FGeometrySceneBuffers& GetGeometrySceneBuffers_RenderThread(FRHICommandListBase& InRHICmdList);

	/** Render thread copy of how the draw should be performed */
	FSlateSceneDrawParams DrawParams;

	/** Immutable ref to the geometry scene to draw. */
	TSharedRef<const FGeometryScene> GeometryScene;

	/** Set to true while geometry scene is being accessed */
	bool bGeometrySceneGuard = false;

private:
	/** GPU copy of the geometry scene, invalid until the first draw of the scene uploads it */
	FGeometrySceneBuffers GeometrySceneBuffers;
};

} // UE::Doodle
