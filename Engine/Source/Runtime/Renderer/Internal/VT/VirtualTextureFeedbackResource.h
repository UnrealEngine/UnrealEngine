// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RenderResource.h"
#include "RHI.h"

class FRDGBuilder;
class FViewUniformShaderParameters;

/** GPU feedback buffer for tracking virtual texture requests from the GPU. */
class FVirtualTextureFeedbackBufferResource : public FRenderResource
{
public:
	/** Allocates and prepares a new feedback buffer for write access. */
	void Begin(FRDGBuilder& GraphBuilder, uint32 InFeedbackBufferSize, ERHIFeatureLevel::Type InFeatureLevel);
	/** Compacts the feedback buffer on the GPU and copies the compacted buffer for readback. */
	void End(FRDGBuilder& GraphBuilder);

	/** Get the size of the feedback buffer from the last call to Begin(). */
	uint32 GetBufferSize() const;
	/** Get the UAV of the feedback buffer. */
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

namespace VirtualTexture
{
	/** Shader parameters needed when writing virtual texture feedback from GPU. */
	struct RENDERER_API FFeedbackShaderParams
	{
		FRHIUnorderedAccessView* BufferUAV = nullptr;
		uint32 BufferSize = 0;
		uint32 Shift = 0;
		uint32 Mask = 0;
		uint32 JitterOffset = 0;
		uint32 SampleOffset = 0;
	};

	/** 
	 * Begin a virtual texture feedback scope. 
	 * Note that this uses a global FVirtualTextureFeedbackBufferResource object which is then read when calling GetFeedbackShaderParams().
	 */
	RENDERER_API void BeginFeedback(FRDGBuilder& GraphBuilder, uint32 InBufferSize);
	RENDERER_API void BeginFeedback(FRDGBuilder& GraphBuilder, uint32 InBufferSize, ERHIFeatureLevel::Type InFeatureLevel);
	void BeginFeedback(FRDGBuilder& GraphBuilder, FIntPoint InViewportSize, uint32 InVirtualTextureFeedbackTileSize, ERHIFeatureLevel::Type InFeatureLevel);

	/** End a virtual texture feedback scope. */
	RENDERER_API void EndFeedback(FRDGBuilder& GraphBuilder);

	/** Get virtual texture feedback parameters to use for binding to any shader that is sampling virtual textures. */
	void GetFeedbackShaderParams(int32 InFrameIndex, int32 InVirtualTextureFeedbackTileSize, FFeedbackShaderParams& OutParams);
	/** 
	 * Get virtual texture feedback parameters to use for binding to any shader that is sampling virtual textures. 
	 * This version uses an internal scene frame counter, and the project default feedback tile size.
	 */
	RENDERER_API void GetFeedbackShaderParams(FFeedbackShaderParams& OutParams);
	
	/** Helper to copy the virtual texture feedback shader parameters into the view parameters to be bound in the view uniform buffer. */
	RENDERER_API void UpdateViewUniformShaderParameters(FFeedbackShaderParams const& InParams, FViewUniformShaderParameters& ViewUniformShaderParameters);
}
