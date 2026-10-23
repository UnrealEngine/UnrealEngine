// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DoodleSlateCanvasDrawerBase.h"
#include "HAL/Platform.h"
#include "Rendering/RenderingCommon.h"
#include "RendererInterface.h"

class FRDGTexture;

namespace UE::Doodle
{

/** Draws a committed scene, blending every primitive in one pass and outlining the selected ones. */
class FSlateCanvasDrawer : public FSlateCanvasDrawerBase
{
public:
	//~ Begin FSlateCanvasDrawerBase
	virtual void SetSelectedPrimitives_RenderThread(TArray<int32> InSelectedPrimitives) override;
	virtual void ReleaseSceneCache_RenderThread() override;
	//~ End FSlateCanvasDrawerBase

	//~ Begin ICustomSlateElement
	virtual void Draw_RenderThread(FRDGBuilder& InGraphBuilder, const FDrawPassInputs& InInputs) override;
	//~ End ICustomSlateElement

private:
	/** What the scene cache was drawn with */
	struct FSceneCacheKey
	{
		uint32 DrawChangeId = 0;
		uint16 SampleCount = 0;
		float DisplayGamma = 0.f;

		bool operator==(const FSceneCacheKey&) const = default;
	};

	/** Gets the cache texture the scene draws into, the size of the output. Sets bOutDrawScene to whether the cache was cleared and the scene has to draw into it again. */
	FRDGTexture* GetSceneCache_RenderThread(FRDGBuilder& InGraphBuilder, const FDrawPassInputs& InInputs, uint16 InSampleCount, bool& bOutDrawScene);

	/** Adds the render pass to composite the scene cache over the output */
	void AddSceneCacheCompositePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneCache, FRDGTexture* InOutputTexture);

	/** Adds the render passes to draw an outline on the selected primitives */
	void AddSelectionOutlinePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InOutputTexture, uint16 InMSAASampleCount, float InDisplayGamma);

	/** Render thread copy of the selected geometry primitive indices */
	TArray<int32> SelectedPrimitives;

	/** The scene as last drawn, premultiplied. Invalid when the cache is off. */
	TRefCountPtr<IPooledRenderTarget> SceneCache;

	/** What the scene in SceneCache was drawn with */
	FSceneCacheKey SceneCacheKey;
};

} // UE::Doodle
