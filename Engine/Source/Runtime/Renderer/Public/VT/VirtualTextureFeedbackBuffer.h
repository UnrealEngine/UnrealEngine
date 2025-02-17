// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/UnrealMathSSE.h"
#include "RHI.h"
#include "RenderGraphResources.h"
#include "RenderResource.h"
#include "RenderUtils.h"
#include "Templates/RefCounting.h"

class FRDGBuilder;

/** Get size for a virtual texture feedback buffer. */
extern uint32 GetVirtualTextureFeedbackBufferSize(FIntPoint InSceneTextureExtent, uint32 InVirtualTextureTileSize);

/** Returns a value from the sampling sequence used to traverse each feedback tile. */
extern uint32 SampleVirtualTextureFeedbackSequence(uint32 InFrameIndex, uint32 InVirtualTextureFeedbackTileSize);

/** 
 * Description of how to interpret an RHIBuffer that is being fed to the virtual texture feedback system.
 */
struct FVirtualTextureFeedbackBufferDesc
{
	RENDERER_API void Init(uint32 InBufferSize);
	RENDERER_API void Init(uint32 InBufferSize, bool bInSizeInHeader);

	UE_DEPRECATED(5.6, "All feedback buffers are 1D. Use Init() instead.")
	RENDERER_API void Init2D(FIntPoint InBufferSize);
	UE_DEPRECATED(5.6, "All feedback buffers are 1D. Use Init() instead.")
	RENDERER_API void Init2D(FIntPoint InUnscaledBufferSize, TArrayView<FIntRect> const& InUnscaledViewRects, int32 InBufferScale);

	/** Size of buffer. */
	uint32 BufferSize = 0;
	/** True if size of valid data in buffer is stored in first item in the buffer. */
	bool bSizeInHeader = false;
};

/** GPU feedback buffer for tracking virtual texture requests from the GPU. */
class FVirtualTextureFeedbackBuffer : public FRenderResource
{
public:
	// Allocates and prepares the feedback buffer for write access.
	void Begin(FRDGBuilder& GraphBuilder, uint32 InFeedbackBufferSize, ERHIFeatureLevel::Type InFeatureLevel);

	// Submits the feedback buffer for readback.
	void End(FRDGBuilder& GraphBuilder);

	// Get the size of the feedback buffer from the last call to Begin().
	uint32 GetBufferSize() const;
	// Get the UAV of the feedback buffer.
	FRHIUnorderedAccessView* GetUAV() const;

	//~ Begin FRenderResource Interface
	virtual void ReleaseRHI() override;
	//~ End FRenderResource Interface

private:
	bool bIsInBeginEndScope = false;
	uint32 FeedbackBufferSize = 0;
	ERHIFeatureLevel::Type FeatureLevel = ERHIFeatureLevel::Num;
	TRefCountPtr<FRDGPooledBuffer> PooledBuffer;
	FRHIUnorderedAccessView* UAV = nullptr;
};

/** 
 * Submit an RHIBuffer containing virtual texture feedback data to the virtual texture system.
 * The buffer is internally copied to the CPU and parsed to determine which virtual texture pages need to be mapped.
 * RHIBuffers that are passed in are expected to have been transitioned to a state for reading.
 * Multiple buffers can be transferred per frame using this function.
 * The function can be called from the render thread only.
*/
RENDERER_API void SubmitVirtualTextureFeedbackBuffer(class FRHICommandList& RHICmdList, FBufferRHIRef const& InBuffer, FVirtualTextureFeedbackBufferDesc const& InDesc);
RENDERER_API void SubmitVirtualTextureFeedbackBuffer(class FRDGBuilder& GraphBuilder, class FRDGBuffer* InBuffer, FVirtualTextureFeedbackBufferDesc const& InDesc);