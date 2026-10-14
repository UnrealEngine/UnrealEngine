// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DoodleSlateCanvasDrawerFunctions.h"
#include "DoodleSlateSceneDrawParams.h"
#include "Geometry/DoodleGeoScene.h"
#include "Math/TransformCalculus2D.h"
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
	 * Sets the geometry to draw from here on, with the transforms placing each of its primitives. Ignored while a draw is reading the current scene.
	 * The geometry scene set from here must be immutable after this call.
	 */
	void SetGeometryScene_RenderThread(TSharedRef<const FGeometryScene> InGeometryScene, TArray<FTransform2f> InPrimitiveTransforms);

	/** Sets the transforms placing each primitive of the current geometry scene, for when only the placement of the primitives changed */
	void SetPrimitiveTransforms_RenderThread(TArray<FTransform2f> InPrimitiveTransforms);

	/** Sets which of the geometry primitives draw as selected. */
	virtual void SetSelectedPrimitives_RenderThread(TArray<int32> InSelectedPrimitives)
	{
	}

protected:
	/** Gets the GPU copy of the geometry scene, uploading it on the first draw after the scene was set. */
	const FGeometrySceneBuffers& GetGeometrySceneBuffers_RenderThread(FRHICommandListBase& InRHICmdList);

	/** Gets the GPU copy of the primitive transforms, uploading them on the first draw after they were set. */
	const FShaderResourceViewRHIRef& GetPrimitiveTransformsBuffer_RenderThread(FRHICommandListBase& InRHICmdList);

	/** Render thread copy of how the draw should be performed */
	FSlateSceneDrawParams DrawParams;

	/** Immutable ref to the geometry scene to draw. */
	TSharedRef<const FGeometryScene> GeometryScene;

	/** Render thread copy of the transform placing each primitive of the geometry scene */
	TArray<FTransform2f> PrimitiveTransforms;

	/** Set to true while geometry scene is being accessed */
	bool bGeometrySceneGuard = false;

private:
	/** GPU copy of the geometry scene, invalid until the first draw of the scene uploads it */
	FGeometrySceneBuffers GeometrySceneBuffers;

	/** GPU copy of the primitive transforms, invalid until the first draw after they were set uploads them */
	FShaderResourceViewRHIRef PrimitiveTransformsBuffer;
};

} // UE::Doodle
