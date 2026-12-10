// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Metal3CommandEncoder.h: Metal 3 Command Encoder Implementation.
=============================================================================*/

#pragma once

#include "MetalEncoderCommon.h"
#include "MetalCommandBuffer.h"

/**
 * FMetal3CommandEncoder:
 *	Metal 3 implementation of the command encoder interface.
 *	Uses MTLRenderCommandEncoder, MTLComputeCommandEncoder, MTLBlitCommandEncoder, etc.
 */
class FMetal3CommandEncoder final : public FMetalEncoderCommon
{
public:
	static constexpr bool bIsMetal4 = false;
	using FQueueType = FMetal3CommandQueue;

	FMetal3CommandEncoder(FMetalDevice& Device, FMetal3CommandQueue& CommandQueue);

	void Release(void);

	void Reset(void);
	void ResetLive(void);

	void StartCommandBuffer(void);
	void EndCommandBuffer(IRHICommandContext* Context);

	bool IsParallelRenderCommandEncoderActive(void) const
	{
		return ParallelRenderCommandEncoder.get() != nullptr;
	}

	bool IsRenderCommandEncoderActive(void) const	
	{
		return RenderCommandEncoder.get() != nullptr;
	}

	bool IsComputeCommandEncoderActive(void) const	
	{
		return ComputeCommandEncoder.get() != nullptr;
	}

	bool IsBlitCommandEncoderActive(void) const	
	{
		return BlitCommandEncoder.get() != nullptr;
	}

#if METAL_RHI_RAYTRACING
	bool IsAccelerationStructureCommandEncoderActive(void) const;
#endif // METAL_RHI_RAYTRACING

	bool IsAnyCommandEncoderActive(void) const
	{
		return IsRenderCommandEncoderActive() ||
				IsComputeCommandEncoderActive() ||
#if METAL_RHI_RAYTRACING
				IsAccelerationStructureCommandEncoderActive() ||
#endif
				IsBlitCommandEncoderActive() ||
				IsParallelRenderCommandEncoderActive();
	}

	bool IsRenderPassDescriptorValid(void) const
	{
		return RenderPassDesc != nullptr;
	}

	/** @returns The current Metal 3 render pass descriptor. */
	MTL::RenderPassDescriptor* GetRenderPassDescriptor(void) const { return RenderPassDesc; }

	MTL::RenderCommandEncoder* GetRenderCommandEncoder(void);
	MTL::ComputeCommandEncoder* GetComputeCommandEncoder(void);
	MTL::BlitCommandEncoder* GetBlitCommandEncoder(void);

#if METAL_RHI_RAYTRACING
	MTL::AccelerationStructureCommandEncoder* GetAccelerationStructureCommandEncoder(void);
#endif // METAL_RHI_RAYTRACING

	// Begin* auto-attach stage counter sampling when the device supports it — a
	// device-feature decision callers shouldn't make; see the private sampler overloads.
	MTLParallelRenderCommandEncoderPtr BeginParallelRenderCommandEncoding();
	void BeginRenderCommandEncoding();
	void BeginRenderCommandEncoding(MTL::RenderPassDescriptor* RenderPassDesc, MTLParallelRenderCommandEncoderPtr ParallelEncoder);
	void BeginComputeCommandEncoding(MTL::DispatchType Type = MTL::DispatchTypeSerial);

#if METAL_RHI_RAYTRACING
	void BeginAccelerationStructureCommandEncoding(void);
#endif // METAL_RHI_RAYTRACING

	void BeginBlitCommandEncoding();
	void EndEncoding();

	void SignalEvent(MTLEventPtr Event, uint32_t SignalCount);
	void WaitForEvent(MTLEventPtr Event, uint32_t SignalCount);
	void SignalSharedEvent(MTLSharedEventPtr Event, uint32_t SignalCount);
	void WaitForSharedEvent(MTLSharedEventPtr Event, uint32_t SignalCount);

	void InsertDebugSignpost(NS::String* String);
	void PushDebugGroup(NS::String* String);
	void PopDebugGroup(void);

	void SetRenderPassDescriptor(MTL::RenderPassDescriptor* RenderPass);
	void SetRenderPipelineState(FMetalShaderPipeline* const PipelineState)
	{
		check (RenderCommandEncoder);
		METAL_TRACE_PIPELINE(CommandBuffer, SetRenderPipelineState, (uint64)(uintptr_t)PipelineState);
		RenderCommandEncoder->setRenderPipelineState(PipelineState->RenderPipelineState.get());
	}
	void SetViewport(MTL::Viewport const Viewport[], uint32 NumActive);
	void SetFrontFacingWinding(MTL::Winding const InFrontFacingWinding)
	{
		check (RenderCommandEncoder);
		METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetFrontFacingWinding);
		RenderCommandEncoder->setFrontFacingWinding(InFrontFacingWinding);
	}
	void SetCullMode(MTL::CullMode const InCullMode)
	{
		check (RenderCommandEncoder);
		METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetCullMode);
		RenderCommandEncoder->setCullMode(InCullMode);
	}
	void SetDepthBias(float const InDepthBias, float const InSlopeScale, float const InClamp)
	{
		check (RenderCommandEncoder);
		METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetDepthBias);
		RenderCommandEncoder->setDepthBias(InDepthBias, InSlopeScale, InClamp);
	}
	void SetScissorRect(MTL::ScissorRect const Rect[], uint32 NumActive);
	void SetTriangleFillMode(MTL::TriangleFillMode const InFillMode)
	{
		check(RenderCommandEncoder);
		METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetTriangleFillMode);
		RenderCommandEncoder->setTriangleFillMode(InFillMode);
	}
	void SetDepthClipMode(MTL::DepthClipMode InDepthClipMode)
	{
		check(RenderCommandEncoder);
		METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetDepthClipMode);
		RenderCommandEncoder->setDepthClipMode(InDepthClipMode);
	}
	void SetBlendColor(float const Red, float const Green, float const Blue, float const Alpha)
	{
		check(RenderCommandEncoder);
		METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetBlendColor);
		RenderCommandEncoder->setBlendColor(Red, Green, Blue, Alpha);
	}
	void SetDepthStencilState(MTL::DepthStencilState* InDepthStencilState)
	{
		check (RenderCommandEncoder);
		METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetDepthStencilState);
		RenderCommandEncoder->setDepthStencilState(InDepthStencilState);
	}
	void SetStencilReferenceValue(uint32 const ReferenceValue)
	{
		check (RenderCommandEncoder);
		METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetStencilReferenceValue);
		RenderCommandEncoder->setStencilReferenceValue(ReferenceValue);
	}
	void SetVisibilityResultMode(MTL::VisibilityResultMode const Mode, NS::UInteger const Offset)
	{
		check (RenderCommandEncoder);
		METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetVisibilityResultMode);
		check(Mode == MTL::VisibilityResultModeDisabled || RenderPassDesc->visibilityResultBuffer());
		RenderCommandEncoder->setVisibilityResultMode(Mode, Offset);
	}

#if METAL_RHI_RAYTRACING
	void SetShaderAccelerationStructure(MTL::FunctionType const FunctionType, MTLAccelerationStructurePtr AccelerationStructure, NS::UInteger const Index);
#endif // METAL_RHI_RAYTRACING

	void SetShaderBuffer(MTL::FunctionType const FunctionType, const FMetalBufferPtr& Buffer, NS::UInteger const Offset,
						 NS::UInteger const Length, NS::UInteger const Index, MTL::ResourceUsage const Usage,
						 EPixelFormat const Format = PF_Unknown, NS::UInteger const ElementRowPitch = 0,
						 const TArray<TTuple<MTL::Resource*, MTL::ResourceUsage>>& ReferencedResources = {});
	
	void SetShaderData(MTL::FunctionType const FunctionType, FMetalBufferData* Data, NS::UInteger const Offset,
					   NS::UInteger const Index, EPixelFormat const Format = PF_Unknown, NS::UInteger const ElementRowPitch = 0);
	
	void SetShaderBytes(MTL::FunctionType const FunctionType, uint8 const* Bytes, NS::UInteger const Length, NS::UInteger const Index);
	void SetShaderTexture(MTL::FunctionType const FunctionType, MTL::Texture* Texture, NS::UInteger const Index, MTL::ResourceUsage const Usage);
	void SetShaderSamplerState(MTL::FunctionType const FunctionType, MTL::SamplerState* Sampler, NS::UInteger const Index);
	void SetShaderSideTable(MTL::FunctionType const FunctionType, NS::UInteger const Index)
	{
		METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetShaderSideTable);
		if (Index < ML_MaxBuffers)
		{
			SetShaderData(FunctionType, ShaderBuffers[uint32(FunctionType)].SideTable, 0, Index);
		}
	}
	void UseIndirectArgumentResource(MTL::Texture* Texture, MTL::ResourceUsage const Usage);
	void UseIndirectArgumentResource(FMetalBufferPtr Buffer, MTL::ResourceUsage const Usage);
	void CommitArgumentTables() {}
	
	// Metal 3 barriers are no-ops
	void SetIntraPassBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias = false) {}
	void EmitProducerBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias = false) {}
	void EmitConsumerBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias = false) {}

	void DrawPrimitives(MTL::PrimitiveType PrimitiveType, uint64 VertexStart, uint64 VertexCount, uint64 InstanceCount, uint64 BaseInstance, bool bBindless);
	void DrawPrimitivesIndirect(MTL::PrimitiveType PrimitiveType, FMetalBufferPtr IndirectBuffer, uint64 IndirectBufferOffset, bool bBindless);
	void DrawIndexedPrimitives(MTL::PrimitiveType PrimitiveType, uint64 IndexCount, MTL::IndexType IndexType,
							   FMetalBufferPtr IndexBuffer, uint64 IndexBufferOffset, uint64 InstanceCount,
							   int64 BaseVertex, uint64 BaseInstance, bool bBindless);
	
	void DrawIndexedPrimitivesIndirect(MTL::PrimitiveType PrimitiveType, MTL::IndexType IndexType, FMetalBufferPtr IndexBuffer,
									   FMetalBufferPtr IndirectBuffer, uint64 IndirectBufferOffset, bool bBindless);

	void SetComputePipelineState(FMetalShaderPipelinePtr State)
	{
		check (ComputeCommandEncoder);
		METAL_TRACE_PIPELINE(CommandBuffer, SetComputePipelineState, (uint64)(uintptr_t)State.Get());
		ComputeCommandEncoder->setComputePipelineState(State->ComputePipelineState.get());
	}
	void SetComputePipelineState(MTL::ComputePipelineState* State)
	{
		check (ComputeCommandEncoder);
		check (State);
		METAL_TRACE_PIPELINE(CommandBuffer, SetComputePipelineState, (uint64)(uintptr_t)State);
		ComputeCommandEncoder->setComputePipelineState(State);
	}

	void UseResource(MTL::Resource* Resource, MTL::ResourceUsage const Usage);
	void UseResources(TArray<MTL::Resource*> const& Resources, MTL::ResourceUsage const Usage, MTL::RenderStages RenderStages = 0);
	void UseHeaps(TArray<MTL::Heap*> const& Heaps, const MTL::FunctionType Function);

	void FillBuffer(MTL::Buffer* Buffer, NS::Range Range, uint8 Value);
	void CopyFromTextureToBuffer(MTL::Texture* Texture, uint32 SourceSlice, uint32 SourceLevel, MTL::Origin SourceOrigin, MTL::Size SourceSize, FMetalBufferPtr DestBuffer, uint32 DestOffset, uint32 DestBytesPerRow, uint32 DestBytesPerImage, MTL::BlitOption Options);
	void CopyFromBufferToTexture(FMetalBufferPtr SourceBuffer, uint32 SourceOffset, uint32 SourceBytesPerRow, uint32 SourceBytesPerImage, MTL::Size SourceSize, MTL::Texture* DestTexture, uint32 DestSlice, uint32 DestLevel, MTL::Origin DestOrigin, MTL::BlitOption Options);
	void CopyFromTextureToTexture(MTL::Texture* SourceTexture, uint32 SourceSlice, uint32 SourceLevel, MTL::Origin SourceOrigin, MTL::Size SourceSize, MTL::Texture* DestTexture, uint32 DestSlice, uint32 DestLevel, MTL::Origin DestOrigin);
	void CopyFromTextureToTexture(MTL::Texture* SourceTexture, MTL::Texture* DestTexture);
	void CopyFromBufferToBuffer(FMetalBufferPtr SourceBuffer, NS::UInteger SourceOffset, FMetalBufferPtr DestBuffer, NS::UInteger DestOffset, NS::UInteger Size);

#if METAL_RHI_RAYTRACING

	void BuildAccelerationStructure(MTL::AccelerationStructure* AccelerationStructure, MTL::AccelerationStructureDescriptor* Descriptor, MTL::Buffer* ScratchBuffer, NS::UInteger ScratchBufferOffset);
	void RefitAccelerationStructure(MTL::AccelerationStructure* SourceAccelerationStructure, MTL::AccelerationStructureDescriptor* Descriptor, MTL::AccelerationStructure* DestinationAccelerationStructure, MTL::Buffer* ScratchBuffer, NS::UInteger ScratchBufferOffset);
	void WriteCompactedAccelerationStructureSize(MTL::AccelerationStructure* AccelerationStructure, MTL::Buffer* Buffer, NS::UInteger Offset);
	void CopyAndCompactAccelerationStructure(MTL::AccelerationStructure* SourceAccelerationStructure, MTL::AccelerationStructure* DestinationAccelerationStructure);
	void CopyAccelerationStructure(MTL::AccelerationStructure* SourceAccelerationStructure, MTL::AccelerationStructure* DestinationAccelerationStructure);

#endif // METAL_RHI_RAYTRACING

private:
	// Stage counter sampling is a Metal 3-only concept; the sampler-taking overloads
	// stay private so internal sync blits can opt out by passing nullptr.
	FMetalCounterSampler* GetStageSampler() const;
	MTLParallelRenderCommandEncoderPtr BeginParallelRenderCommandEncoding(FMetalCounterSampler* Sampler);
	void BeginRenderCommandEncoding(FMetalCounterSampler* Sampler);
	void BeginComputeCommandEncoding(MTL::DispatchType Type, FMetalCounterSampler* Sampler);
	void BeginBlitCommandEncoding(FMetalCounterSampler* Sampler);

	void SetShaderBufferOffset(MTL::FunctionType const FunctionType, NS::UInteger const Offset, NS::UInteger const Length, NS::UInteger const Index);

	void SetShaderBufferInternal(MTL::FunctionType Function, uint32 Index);

private:
	FMetal3CommandQueue& CommandQueue;

	/** Metal 3 render pass descriptor */
	MTL::RenderPassDescriptor* RenderPassDesc = nullptr;

	MTLParallelRenderCommandEncoderPtr ParallelRenderCommandEncoder;
	MTLRenderCommandEncoderPtr RenderCommandEncoder;
	MTLComputeCommandEncoderPtr ComputeCommandEncoder;
	MTLBlitCommandEncoderPtr BlitCommandEncoder;
#if METAL_RHI_RAYTRACING
	MTLAccelerationStructureCommandEncoderPtr AccelerationStructureCommandEncoder;
#endif // METAL_RHI_RAYTRACING
};
