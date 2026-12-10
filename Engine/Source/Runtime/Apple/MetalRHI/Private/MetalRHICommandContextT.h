// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalRHICommandContextT.h: Context class template monomorphized on the
	concrete encoder. Included ONLY by the recording TUs, which define its
	members and explicitly instantiate them per encoder at their file tails.
=============================================================================*/

#pragma once

#include "MetalRHIContext.h"
#include "Metal3CommandEncoder.h"
#include "Metal4CommandEncoder.h"

template<typename TEnc>
class TMetalRHICommandContext final : public FMetalRHICommandContext
{
public:
	explicit TMetalRHICommandContext(FMetalDevice& InDevice)
		// The base stores the EncoderCommon reference before Encoder is constructed; it must
		// never dereference it in its ctor (reference-to-storage binding only).
		: FMetalRHICommandContext(InDevice, Encoder)
		, Encoder(InDevice, static_cast<typename TEnc::FQueueType&>(CommandQueue))
	{}

	virtual ~TMetalRHICommandContext()
	{
		Encoder.Release();
	}

	// Cold facade
	virtual void ResetContext() override;
	virtual void StartCommandBuffer() override;
	virtual void EndCommandBuffer() override;
	virtual void Finalize(TArray<FMetalPayload*>& OutPayloads) override;
	virtual void SetupParallelContext(const FRHIParallelRenderPassInfo* ParallelRenderPassInfo) override;
	virtual void BeginComputeEncoder() override;
	virtual void EndComputeEncoder() override;
	virtual void BeginBlitEncoder() override;
	virtual void EndBlitEncoder() override;
	virtual void FillBuffer(MTL::Buffer* Buffer, NS::Range Range, uint8 Value) override;
	virtual void CopyFromTextureToBuffer(MTL::Texture* Texture, uint32 sourceSlice, uint32 sourceLevel, MTL::Origin sourceOrigin, MTL::Size sourceSize, FMetalBufferPtr toBuffer, uint32 destinationOffset, uint32 destinationBytesPerRow, uint32 destinationBytesPerImage, MTL::BlitOption options) override;
	virtual void CopyFromBufferToTexture(FMetalBufferPtr Buffer, uint32 sourceOffset, uint32 sourceBytesPerRow, uint32 sourceBytesPerImage, MTL::Size sourceSize, MTL::Texture* toTexture, uint32 destinationSlice, uint32 destinationLevel, MTL::Origin destinationOrigin, MTL::BlitOption options) override;
	virtual void CopyFromTextureToTexture(MTL::Texture* Texture, uint32 sourceSlice, uint32 sourceLevel, MTL::Origin sourceOrigin, MTL::Size sourceSize, MTL::Texture* toTexture, uint32 destinationSlice, uint32 destinationLevel, MTL::Origin destinationOrigin) override;
	virtual void CopyFromTextureToTexture(MTL::Texture* Texture, MTL::Texture* toTexture) override;
	virtual void CopyFromBufferToBuffer(FMetalBufferPtr SourceBuffer, NS::UInteger SourceOffset, FMetalBufferPtr DestinationBuffer, NS::UInteger DestinationOffset, NS::UInteger Size) override;
	virtual void InsertComputeMemoryBarrier(MTL::Stages ConsumerStages) override;
	virtual void PushDescriptorUpdates() override;
	virtual void EmitProducerBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias) override;
	virtual void EmitConsumerBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias) override;
	virtual void SetIntraPassBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias) override;

	// RHI entry points (already virtual through IRHICommandContext)
	virtual void RHIDispatchComputeShader(uint32 ThreadGroupCountX, uint32 ThreadGroupCountY, uint32 ThreadGroupCountZ) override;
	virtual void RHIDispatchIndirectComputeShader(FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset) override;
	virtual bool DispatchComputeShaderBundleNative(
		FRHIShaderBundle* ShaderBundle,
		FRHIBuffer* RecordArgBuffer,
		TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters,
		TConstArrayView<FRHIShaderBundleComputeDispatch> Dispatches) override;
	virtual void RHISetGraphicsPipelineState(FRHIGraphicsPipelineState* GraphicsState, uint32 StencilRef, bool bApplyAdditionalState) override;
	virtual void RHIDrawPrimitive(uint32 BaseVertexIndex, uint32 NumPrimitives, uint32 NumInstances) override;
	virtual void RHIDrawPrimitiveIndirect(FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset) override;
	virtual void RHIDrawIndexedPrimitive(FRHIBuffer* IndexBuffer, int32 BaseVertexIndex, uint32 FirstInstance, uint32 NumVertices, uint32 StartIndex, uint32 NumPrimitives, uint32 NumInstances) override;
	virtual void RHIDrawIndexedPrimitiveIndirect(FRHIBuffer* IndexBuffer, FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset) override;
#if PLATFORM_SUPPORTS_MESH_SHADERS
	virtual void RHIDispatchMeshShader(uint32 ThreadGroupCountX, uint32 ThreadGroupCountY, uint32 ThreadGroupCountZ) override;
	virtual void RHIDispatchIndirectMeshShader(FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset) override;
#endif
	virtual void RHIBeginTransitions(TArrayView<const FRHITransition*> Transitions) override;
	virtual void RHIEndTransitions(TArrayView<const FRHITransition*> Transitions) override;
	virtual void RHIBeginParallelRenderPass(TSharedPtr<FRHIParallelRenderPassInfo> InInfo, const TCHAR* InName) override;
	virtual void RHIEndParallelRenderPass() override;
	virtual void RHIBeginRenderPass(const FRHIRenderPassInfo& InInfo, const TCHAR* InName) override;
	virtual void RHIEndRenderPass() override;
	virtual void RHINextSubpass() override;
#if WITH_RHI_BREADCRUMBS
	virtual void RHIBeginBreadcrumbGPU(FRHIBreadcrumbNode* Breadcrumb) override;
	virtual void RHIEndBreadcrumbGPU(FRHIBreadcrumbNode* Breadcrumb) override;
#endif
#if METAL_RHI_RAYTRACING
	virtual void RHIBuildAccelerationStructures(TConstArrayView<FRayTracingGeometryBuildParams> Params, const FRHIBufferRange& ScratchBufferRange) override;
	virtual void RHIBuildAccelerationStructures(TConstArrayView<FRayTracingSceneBuildParams> Params) override;
	virtual void RHICopyAccelerationStructures(TConstArrayView<FRHIRayTracingAccelerationStructureCopyParams> Params) override;
	virtual void RHIRayTraceDispatch(FRHIRayTracingPipelineState* RayTracingPipelineState, FRHIRayTracingShader* RayGenShader,
									 FRHIShaderBindingTable* SBT, const FRayTracingShaderBindings& GlobalResourceBindings,
									 uint32 Width, uint32 Height) override;
	virtual void RHIRayTraceDispatchIndirect(FRHIRayTracingPipelineState* InRayTracingPipelineState, FRHIRayTracingShader* InRayGenShader,
											 FRHIShaderBindingTable* InSBT, const FRayTracingShaderBindings& GlobalResourceBindings,
											 FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset) override;

	virtual void WriteCompactedAccelerationStructureSize(MTLAccelerationStructurePtr AccelerationStructure, FMetalBufferPtr CompactedStructureSizeBuffer, uint32_t Offset) override;
	virtual void CopyAndCompactAccelerationStructure(MTLAccelerationStructurePtr AccelerationStructureSrc, MTLAccelerationStructurePtr AccelerationStructureDest) override;
	virtual void BuildAccelerationStructure(FMetalBufferPtr CurInstanceBuffer, uint32_t InstanceBufferOffset, FMetalBufferPtr ScratchBuffer,
											uint32_t ScratchBufferOffset, FMetalBufferPtr HitGroupContributionsBuffer, uint32_t HitGroupContributionsBufferOffset, uint32_t MaxNumInstances, FMetalAccelerationStructure* AS) override;
	virtual void BuildAccelerationStructure(FMetalRayTracingGeometry* Geometry, FMetalBufferPtr ScratchBuffer, uint32_t ScratchBufferOffset) override;
	virtual void RefitAccelerationStructure(FMetalRayTracingGeometry* Geometry, FMetalRayTracingGeometry* SourceGeometry, MTL::Buffer* ScratchBufferRes, uint32_t ScratchOffset) override;

	void DispatchRays(const FRayTracingShaderBindings& GlobalResourceBindings,
					  FMetalRayShader* RayGenShader,
					  const FMetalRayTracingPipelineState* Pipeline,
					  const IRDispatchRaysDescriptor& RaysDescriptor,
					  FMetalBufferPtr ArgBuffer = FMetalBufferPtr(),
					  uint32 ArgumentOffset = 0);
#endif // METAL_RHI_RAYTRACING

private:
	// Monomorphic recording trunk (formerly the Phase-3 ...T member templates)
	void CommitRenderResourceTables();
	void PrepareToRender(uint32 PrimitiveType);
	bool PrepareToDraw(uint32 PrimitiveType);
	void PrepareToDispatch();

	TEnc Encoder;

	/** Scratch for DispatchComputeShaderBundleNative, kept to reuse its allocation. */
	TMap<FMetalComputeShader*, uint32> ShaderBundlePipelineIndices;
};

using FMetal3RHICommandContext = TMetalRHICommandContext<FMetal3CommandEncoder>;
using FMetal4RHICommandContext = TMetalRHICommandContext<FMetal4CommandEncoder>;

// The only runtime Metal 3/4 branch in the context path; defined in MetalRHIContext.cpp.
FMetalRHICommandContext* CreateMetalRHICommandContext(FMetalDevice& Device);
