// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DoodleSlateCanvasDrawerBase.h"
#include "HAL/Platform.h"
#include "Rendering/RenderingCommon.h"

class FRDGTexture;

namespace UE::Doodle
{

/** Draws a committed scene, blending every primitive in one pass and outlining the selected ones. */
class FSlateCanvasDrawer : public FSlateCanvasDrawerBase
{
public:
	//~ Begin FSlateCanvasDrawerBase
	virtual void SetSelectedPrimitives_RenderThread(TArray<int32> InSelectedPrimitives) override;
	//~ End FSlateCanvasDrawerBase

	//~ Begin ICustomSlateElement
	virtual void Draw_RenderThread(FRDGBuilder& InGraphBuilder, const FDrawPassInputs& InInputs) override;
	//~ End ICustomSlateElement

private:
	/** Adds the render passes to draw an outline on the selected primitives */
	void AddSelectionOutlinePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InOutputTexture, uint16 InMSAASampleCount, float InDisplayGamma);

	/** Render thread copy of the selected geometry primitive indices */
	TArray<int32> SelectedPrimitives;
};

} // UE::Doodle
