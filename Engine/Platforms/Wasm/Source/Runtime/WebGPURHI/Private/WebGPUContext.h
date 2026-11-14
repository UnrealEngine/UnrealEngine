// Copyright Epic Games, Inc. All Rights Reserved.
// The command context's executor state and the helpers every split file of
// the context uses. Each split file declares its own functions in the
// header beside it (WebGPUBindGroups.h, WebGPUPipelines.h, WebGPUCopies.h, WebGPUReadback.h, WebGPUQueries.h,
// WebGPUViewport.h).

#pragma once

#include "WebGPUPrivate.h"

namespace UE::WebGPU
{
	constexpr int32 MaxStreams = 16;
	constexpr int32 NumStages = 3; // vertex, pixel, compute

	inline int32 StageIndex(EShaderFrequency Frequency)
	{
		switch (Frequency)
		{
		case SF_Vertex: return 0;
		case SF_Pixel: return 1;
		default: return 2;
		}
	}

	struct FStageBindings
	{
		TArray<uint8> Globals;
		TMap<uint16, TRefCountPtr<FRHIUniformBuffer>> UniformBuffers;
		TMap<uint16, TRefCountPtr<FRHIResource>> Textures;   // textures or SRVs, by index
		TMap<uint16, TRefCountPtr<FRHISamplerState>> Samplers;
		TMap<uint16, TRefCountPtr<FRHIUnorderedAccessView>> UAVs;
	};

	/** Executor-only state of the one context */
	struct FExecState
	{
		WGPUCommandEncoder Encoder = nullptr;
		WGPURenderPassEncoder Pass = nullptr;
		TArray<WGPUTextureFormat, TInlineAllocator<8>> ColorFormats;
		// The open pass's color targets that are the back buffer (bit N: ColorFormats[N]), whose format is the browser's canvas
		// format: -WebGPUPipelineRecord writes it ("bb"), so a replay maps those targets to the running back buffer's format
		uint32 BackBufferTargets = 0;
		WGPUTextureFormat DepthFormat = WGPUTextureFormat_Undefined;
		// The open pass's depth target when the pass writes its depth aspect (PassDepthWritten) or its stencil
		// aspect (PassStencilWritten): a draw that would also sample that aspect binds a stand-in (Firefox's wgpu rejects the
		// encoder, Dawn allowed it); null otherwise. Per aspect: a DepthRead_StencilWrite pass (mobile fog, deferred shadow
		// projection) samples SceneDepth legally, and the stand-in there painted far-plane fog over the scene. A target attached
		// writable only because read-only depth fails (bForcedWritableDepth) is set here too, and its draws sample its copy
		// (WebGPUDepthAspectCopy.h)
		FRHITexture* PassDepthWritten = nullptr;
		FRHITexture* PassStencilWritten = nullptr;
		uint32 SampleCount = 1;
		uint32 PassWidth = 0, PassHeight = 0;

		TRefCountPtr<FRHIGraphicsPipelineState> GraphicsPSO;
		FGraphicsPipelineStateInitializer GraphicsInit;
		bool bHasGraphicsInit = false;
		TRefCountPtr<FRHIComputeShader> ComputeShader;
		uint32 StencilRef = 0;
		FLinearColor BlendFactor = FLinearColor::White;
		WGPURenderPipeline BoundPipeline = nullptr;

		struct FStream { TRefCountPtr<FRHIBuffer> Buffer; uint32 Offset = 0; } Streams[MaxStreams];
		FStageBindings Stages[NumStages];
		TArray<TRefCountPtr<FRHIUniformBuffer>> StaticUniformBuffers;
		TArray<uint32> StaticUniformBufferOffsets; // RHISetUniformBufferDynamicOffset, for uniform views

		bool bViewportSet = false;
		float Viewport[6] = {};
		bool bScissor = false;
		uint32 Scissor[4] = {};

		FWebGPURing Ring;
		TMap<uint32, WGPUBindGroupLayout> BindGroupLayouts;
		WGPUBuffer ZeroBuffer = nullptr;
		TMap<uint32, WGPUTextureView> DummyViews;   // stand-ins for unbound textures, by (dimension, sample type, multisampled)
		TArray<WGPUBindGroup> FrameBindGroups;
		TArray<TRefCountPtr<FRHIResource>> FrameResources;
	};

	FExecState& Exec();

	void EnsureEncoder();

	void EndPassIfOpen();

	FWebGPUTexture* AsTexture(FRHIResource* Resource);

	/** -WebGPUTraceFrame=N: logs the passes, draws, dispatches and their bindings of render frames N and N+1 (debugging) */
	bool Tracing();

	FString TraceName(FRHIResource* Resource);

	WGPUTextureViewDimension ViewDimension(EWebGPUTextureDim Dim);
}
