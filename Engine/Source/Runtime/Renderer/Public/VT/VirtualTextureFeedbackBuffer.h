// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHI.h"

class FRDGBuffer;
class FRDGBuilder;
class FRHICommandList;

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

/** 
 * Submit an RHIBuffer containing virtual texture feedback data to the virtual texture system.
 * The buffer is internally copied to the CPU and parsed to determine which virtual texture pages need to be mapped.
 * RHIBuffers that are passed in are expected to have been transitioned to a state for reading.
 * Multiple buffers can be transferred per frame using this function.
 * The function can be called from the render thread only.
*/
RENDERER_API void SubmitVirtualTextureFeedbackBuffer(FRHICommandList& RHICmdList, FBufferRHIRef const& InBuffer, FVirtualTextureFeedbackBufferDesc const& InDesc);
RENDERER_API void SubmitVirtualTextureFeedbackBuffer(FRDGBuilder& GraphBuilder, FRDGBuffer* InBuffer, FVirtualTextureFeedbackBufferDesc const& InDesc);