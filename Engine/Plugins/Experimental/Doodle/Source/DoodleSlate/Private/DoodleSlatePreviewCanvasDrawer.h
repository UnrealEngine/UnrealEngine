// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DoodleSlateCanvasDrawerBase.h"
#include "Rendering/RenderingCommon.h"

class FRDGTexture;
class FRenderTarget;
enum ESimpleElementBlendMode : int;

namespace UE::Doodle
{

/** Draws a scene in 'preview' mode, resolving each primitive's own overlapping geometry through the stencil buffer */
class FSlatePreviewCanvasDrawer : public FSlateCanvasDrawerBase
{
public:
	//~ Begin ICustomSlateElement
	virtual void Draw_RenderThread(FRDGBuilder& InGraphBuilder, const FDrawPassInputs& InInputs) override;
	//~ End ICustomSlateElement

private:
	/** 
	 * Adds a pass per primitive, each drawing that primitive as the union of its own geometry (via stencil pass).
	 * The typical use case for this preview canvas drawer is to have 1 primitive being drawn (i.e. 1 pass).
	 */
	void AddPrimitivePasses_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColorTexture, const FRenderTarget& InRenderTarget, uint16 InMSAASampleCount, ESimpleElementBlendMode InBlendMode);

	/** Draws the preview scene in wireframe */
	void AddWireframePass_RenderThread(FRDGBuilder& InGraphBuilder, FRenderTarget& InRenderTarget);
};

} // UE::Doodle
