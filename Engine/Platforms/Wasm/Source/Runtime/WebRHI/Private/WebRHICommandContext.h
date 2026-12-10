// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WebRHICommands.h"
#include "RHI.h"
#include "RHIContext.h"

class FWebRHIGraphicsPipelineState;
class FWebRHIComputePipelineState;

// Records RHI commands as a POD stream; the executor replays it (WebRHIReplay.cpp)
class FWebRHICommandContext final : public IRHICommandContext
{
public:
	FWebRHICommandContext();

	// Moves the recorded commands and draw stats into List and resets the context for the next recording
	void Finalize(FWebRHIPlatformCommandList& List);

	void RecordUploadBuffer(FWebGpuBuffer* Buffer, uint32 Offset, uint32 NumBytes, uint8* Data, bool bDiscard, UE::WebRHI::EWebUploadSource Source);
	void RecordUploadTexture(FWebGpuTexture* Texture, uint32 MipIndex, const FIntVector& Origin, const FIntVector& Extent, uint32 BytesPerRow, uint32 RowsPerImage, uint8* Data);
	void RecordRetireUniform(const FWebUniformRegion& Region);
	void RecordDeleteBuffer(FWebGpuBuffer* Buffer);
	// Rebinds the slots holding the buffer, whose contents moved to a new region
	void OnUniformBufferUpdated(FRHIUniformBuffer* UniformBuffer);
	void RecordPresent(FWebGpuViewport* Viewport, bool bIsLockedToVsync);
	void RecordWriteFence(FWebGpuFence* Fence, uint64 Generation);
	void RecordBeginQuery(FWebGpuQuery* Query, uint64 Generation);

	static FWebRHICommandContext& Get(FRHICommandListBase& RHICmdList);

	virtual void RHIBeginRenderPass(const FRHIRenderPassInfo& InInfo, const TCHAR* InName) override;
	virtual void RHIEndRenderPass() override;
	virtual void RHIBeginTransitions(TArrayView<const FRHITransition*> Transitions) override;
	virtual void RHIEndTransitions(TArrayView<const FRHITransition*> Transitions) override;

#if WITH_RHI_BREADCRUMBS
	virtual void RHIBeginBreadcrumbGPU(FRHIBreadcrumbNode* Breadcrumb) override;
	virtual void RHIEndBreadcrumbGPU(FRHIBreadcrumbNode* Breadcrumb) override;
#endif

	virtual void RHISetComputePipelineState(FRHIComputePipelineState* ComputePipelineState) override;
	virtual void RHIDispatchComputeShader(uint32 ThreadGroupCountX, uint32 ThreadGroupCountY, uint32 ThreadGroupCountZ) override;
	virtual void RHIDispatchIndirectComputeShader(FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset) override;
	virtual void RHIClearUAVFloat(FRHIUnorderedAccessView* UnorderedAccessViewRHI, const FVector4f& Values) override;
	virtual void RHIClearUAVUint(FRHIUnorderedAccessView* UnorderedAccessViewRHI, const FUintVector4& Values) override;
	virtual void RHISetShaderParameters(FRHIComputeShader* ComputeShader, TConstArrayView<uint8> InParametersData, TConstArrayView<FRHIShaderParameter> InParameters, TConstArrayView<FRHIShaderParameterResource> InResourceParameters, TConstArrayView<FRHIShaderParameterResource> InBindlessParameters) override;
	virtual void RHISetShaderParameters(FRHIGraphicsShader* Shader, TConstArrayView<uint8> InParametersData, TConstArrayView<FRHIShaderParameter> InParameters, TConstArrayView<FRHIShaderParameterResource> InResourceParameters, TConstArrayView<FRHIShaderParameterResource> InBindlessParameters) override;
	virtual void RHISetStaticUniformBuffers(const FUniformBufferStaticBindings& InUniformBuffers) override;
	virtual void RHISetStaticUniformBuffer(FUniformBufferStaticSlot Slot, FRHIUniformBuffer* UniformBuffer) override;
	virtual void RHICopyBufferRegion(FRHIBuffer* DestBuffer, uint64 DstOffset, FRHIBuffer* SourceBuffer, uint64 SrcOffset, uint64 NumBytes) override;
	virtual void RHICopyToStagingBuffer(FRHIBuffer* SourceBufferRHI, FRHIStagingBuffer* DestinationStagingBufferRHI, uint32 InOffset, uint32 InNumBytes) override;
	virtual void RHISetMultipleViewports(uint32 Count, const FViewportBounds* Data) override;
	virtual void RHIBeginRenderQuery(FRHIRenderQuery* RenderQuery) override;
	virtual void RHIEndRenderQuery(FRHIRenderQuery* RenderQuery) override;
	virtual void RHISetStreamSource(uint32 StreamIndex, FRHIBuffer* VertexBuffer, uint32 Offset) override;
	virtual void RHISetViewport(float MinX, float MinY, float MinZ, float MaxX, float MaxY, float MaxZ) override;
	virtual void RHISetScissorRect(bool bEnable, uint32 MinX, uint32 MinY, uint32 MaxX, uint32 MaxY) override;
	virtual void RHISetGraphicsPipelineState(FRHIGraphicsPipelineState* GraphicsState, uint32 StencilRef, bool bApplyAdditionalState) override;
	virtual void RHISetStencilRef(uint32 StencilRef) override;
	virtual void RHISetBlendFactor(const FLinearColor& BlendFactor) override;
	virtual void RHIDrawPrimitive(uint32 BaseVertexIndex, uint32 NumPrimitives, uint32 NumInstances) override;
	virtual void RHIDrawPrimitiveIndirect(FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset) override;
	virtual void RHIDrawIndexedPrimitive(FRHIBuffer* IndexBuffer, int32 BaseVertexIndex, uint32 FirstInstance, uint32 NumVertices, uint32 StartIndex, uint32 NumPrimitives, uint32 NumInstances) override;
	virtual void RHIDrawIndexedPrimitiveIndirect(FRHIBuffer* IndexBuffer, FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset) override;
	virtual void RHISetDepthBounds(float MinDepth, float MaxDepth) override;
	virtual void RHICopyTexture(FRHITexture* SourceTexture, FRHITexture* DestTexture, const FRHICopyTextureInfo& CopyInfo) override;

	// Resource-table binder interface for UE::RHI::Private::SetUniformBufferResourcesFromTables
	void BindTexture(EWebStage Stage, FRHITexture* Texture, uint16 Index);
	void BindSRV(EWebStage Stage, FRHIShaderResourceView* SRV, uint16 Index);
	void BindUniformBlock(EWebStage Stage, FRHIShaderResourceView* SRV, uint8 Index);
	virtual void RHISetUniformBlockOffset(FRHIShaderResourceView* SRV, uint32 Offset) override;
	void BindUAV(EWebStage Stage, FRHIUnorderedAccessView* UAV, uint16 Index);
	void BindSampler(EWebStage Stage, FRHISamplerState* Sampler, uint16 Index);

private:
	struct FStageState
	{
		FRHIShader* Shader = nullptr;
		FRHIUniformBuffer* UniformBuffers[32] = {};
		FRHIShaderResourceView* UniformBlocks[32] = {};
		uint32 DirtyUniformBuffers = 0;
		TArray<uint8> PackedGlobals;
		bool bGlobalsDirty = false;
		bool bStaticUniformBuffersDirty = false;
	};

	void SetShaderParameters(EWebStage Stage, FRHIShader* Shader, TConstArrayView<uint8> InParametersData, TConstArrayView<FRHIShaderParameter> InParameters, TConstArrayView<FRHIShaderParameterResource> InResourceParameters);
	void SetUniformBuffer(EWebStage Stage, uint32 Slot, FRHIUniformBuffer* UniformBuffer);
	void BindShader(EWebStage Stage, FRHIShader* Shader, bool bApplyStaticUniformBuffers = true);
	void ApplyStaticUniformBuffers(EWebStage Stage);
	void CommitStage(EWebStage Stage);
	void CommitGraphics();
	void CommitCompute();
	uint32 GetVertexCount(uint32 NumPrimitives) const;

	FWebCommandStream Stream;
	FStageState Stages[uint32(EWebStage::Num)];
	TArray<FRHIUniformBuffer*> StaticUniformBuffers;
	// Per-draw offsets into uniform block views (RHISetUniformBlockOffset), applied wherever the view is bound
	TArray<TPair<FRHIShaderResourceView*, uint32>, TInlineAllocator<4>> UniformBlockOffsets;
	void EmitUniformBlock(EWebStage Stage, uint8 Index);
	EPrimitiveType PrimitiveType = PT_TriangleList;
};
