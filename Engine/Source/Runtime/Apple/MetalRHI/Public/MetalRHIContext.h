// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalRHIContext.h: Public Metal RHI command context definitions.
=============================================================================*/

#pragma once

// Metal RHI public headers.
#include "MetalRHIPrivate.h"
#include "MetalThirdParty.h"
#include "MetalState.h"
#include "MetalResources.h"
#include "MetalViewport.h"
#include "MetalDevice.h"
#include "MetalEncoderCommon.h"
#include "MetalRHIRenderQuery.h"
#include "MetalBindlessDescriptors.h"
#include "RHICore.h"

#if PLATFORM_VISIONOS
namespace MetalRHIVisionOS
{
    struct BeginRenderingImmersiveParams;
    struct PresentImmersiveParams;
}
#endif

struct FMetalPayload;
// Forward-declared so the BLAS build/refit wrappers below can take it without dragging
// MetalRayTracing.h into every translation unit that includes MetalRHIContext.h.
class FMetalRayTracingGeometry;

struct FMetalParallelRenderPassInfo
{
	// Metal 3: parent's parallel encoder; children call renderCommandEncoder() on it.
	// Null on the Metal 4 path — Metal 4 children own their own command buffers.
	MTLParallelRenderCommandEncoderPtr ParallelEncoder;
	FMetalRenderPassDesc RenderPassDesc;

	// Metal 4: child-payload collection plumbing. The submission path commits each payload's
	// CommandBuffersToExecute as a single MTL4::CommandQueue::commit(CBs[], N, opts) call (see
	// Metal4Submission.md §4.1), so to commit a suspend/resume chain atomically we merge all
	// children's payloads into the parent's payload in RHIEndParallelRenderPass. Empty / unused
	// on the Metal 3 path.
	TArray<FMetalPayload*> ChildPayloads;
	FCriticalSection ChildPayloadsCS;

	// Metal 4: monotonic chain-position counter. Incremented in RHIGetParallelCommandContext;
	// the child whose ContextIndex == 0 takes the Suspending-only encoder role at spawn time.
	// Subsequent children get Resuming|Suspending. Mirrors VulkanSubmission.cpp:314
	// (NumParallelContexts++). Encoder options are immutable post-creation on
	// MTL4::RenderCommandEncoder, so chain position must be assigned at spawn, not at end.
	std::atomic<int32> NumChildren { 0 };
};

#if WITH_RHI_BREADCRUMBS
struct FMetalBreadcrumbInstance;
#endif

enum class EMetalFlushFlags
{
	None = 0,

	// Block the calling thread until the submission thread has dispatched all work.
	WaitForSubmission = 1,

	// Block the calling thread until the GPU has signaled completion of all dispatched work.
	WaitForCompletion = 2
};
ENUM_CLASS_FLAGS(EMetalFlushFlags)

class FMetalRHICommandContext : public IRHICommandContext
{
public:
	virtual ~FMetalRHICommandContext();

	static inline FMetalRHICommandContext& Get(FRHICommandListBase& CmdList)
	{
		check(CmdList.IsBottomOfPipe());
		return static_cast<FMetalRHICommandContext&>(CmdList.GetContext().GetLowestLevelContext());
	}

	// Encoder-touching lifecycle: implemented by TMetalRHICommandContext<TEnc>.
	virtual void ResetContext() = 0;
	virtual void BeginComputeEncoder() = 0;
	virtual void EndComputeEncoder() = 0;
	virtual void BeginBlitEncoder() = 0;
	virtual void EndBlitEncoder() = 0;

	virtual void RHISetComputePipelineState(FRHIComputePipelineState* ComputePipelineState) override;

	virtual void RHIDispatchComputeShaderBundle(
		FRHIShaderBundle* ShaderBundle,
		FRHIBuffer* RecordArgBuffer,
		TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters,
		TConstArrayView<FRHIShaderBundleComputeDispatch> Dispatches,
		ERHIShaderBundleMethod Method) override;

	virtual void RHIDispatchGraphicsShaderBundle(
		FRHIShaderBundle* ShaderBundle,
		FRHIBuffer* RecordArgBuffer,
		const FRHIShaderBundleGraphicsState& BundleState,
		TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters,
		TConstArrayView<FRHIShaderBundleGraphicsDispatch> Dispatches,
		ERHIShaderBundleMethod Method) override;

	/** Native compute bundle dispatch through an indirect command buffer. Returns false when the bundle must take the per-record loop. */
	virtual bool DispatchComputeShaderBundleNative(
		FRHIShaderBundle* ShaderBundle,
		FRHIBuffer* RecordArgBuffer,
		TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters,
		TConstArrayView<FRHIShaderBundleComputeDispatch> Dispatches)
	{
		return false;
	}

	// Useful when used with geometry shader (emit polygons to different viewports), otherwise SetViewPort() is simpler
	// @param Count >0
	// @param Data must not be 0
	virtual void RHISetMultipleViewports(uint32 Count, const FViewportBounds* Data) final override;
	
	/** Clears a UAV to the multi-component value provided. */
	virtual void RHIClearUAVFloat(FRHIUnorderedAccessView* UnorderedAccessViewRHI, const FVector4f& Values) final override;
	virtual void RHIClearUAVUint(FRHIUnorderedAccessView* UnorderedAccessViewRHI, const FUintVector4& Values) final override;
	
	virtual void RHICopyTexture(FRHITexture* SourceTextureRHI, FRHITexture* DestTextureRHI, const FRHICopyTextureInfo& CopyInfo) final override;
	virtual void RHICopyBufferRegion(FRHIBuffer* DstBufferRHI, uint64 DstOffset, FRHIBuffer* SrcBufferRHI, uint64 SrcOffset, uint64 NumBytes) final override;
    
	virtual void RHIBeginRenderQuery(FRHIRenderQuery* RenderQuery) final override;
	virtual void RHIEndRenderQuery(FRHIRenderQuery* RenderQuery) final override;
	
	void EndDrawingViewport(FMetalViewport* Viewport, const FRHIPresentArgsWithStats& InPresentArgs);

	virtual void RHISetStreamSource(uint32 StreamIndex, FRHIBuffer* VertexBuffer, uint32 Offset) final override;

	// @param MinX including like Win32 RECT
	// @param MinY including like Win32 RECT
	// @param MaxX excluding like Win32 RECT
	// @param MaxY excluding like Win32 RECT
	virtual void RHISetViewport(float MinX, float MinY, float MinZ, float MaxX, float MaxY, float MaxZ) final override;

	virtual void RHISetStereoViewport(float LeftMinX, float RightMinX, float LeftMinY, float RightMinY, float MinZ, float LeftMaxX, float RightMaxX, float LeftMaxY, float RightMaxY, float MaxZ) final override;
	
	// @param MinX including like Win32 RECT
	// @param MinY including like Win32 RECT
	// @param MaxX excluding like Win32 RECT
	// @param MaxY excluding like Win32 RECT
	virtual void RHISetScissorRect(bool bEnable, uint32 MinX, uint32 MinY, uint32 MaxX, uint32 MaxY) final override;

	virtual void RHISetStaticUniformBuffers(const FUniformBufferStaticBindings& InUniformBuffers) final override;
	virtual void RHISetStaticUniformBuffer(FUniformBufferStaticSlot Slot, FRHIUniformBuffer* Buffer) final override;

	virtual void RHISetShaderParameters(FRHIGraphicsShader* Shader, TConstArrayView<uint8> InParametersData, TConstArrayView<FRHIShaderParameter> InParameters, TConstArrayView<FRHIShaderParameterResource> InResourceParameters, TConstArrayView<FRHIShaderParameterResource> InBindlessParameters) final override;
	virtual void RHISetShaderParameters(FRHIComputeShader* Shader, TConstArrayView<uint8> InParametersData, TConstArrayView<FRHIShaderParameter> InParameters, TConstArrayView<FRHIShaderParameterResource> InResourceParameters, TConstArrayView<FRHIShaderParameterResource> InBindlessParameters) final override;

	virtual void RHISetStencilRef(uint32 StencilRef) final override;

	virtual void RHISetBlendFactor(const FLinearColor& BlendFactor) final override;

	void SetRenderTargets(uint32 NumSimultaneousRenderTargets, const FRHIRenderTargetView* NewRenderTargets, const FRHIDepthRenderTargetView* NewDepthStencilTarget);
	
	void SetRenderTargetsAndClear(const FRHISetRenderTargetsInfo& RenderTargetsInfo);

	/**
	* Sets Depth Bounds Testing with the given min/max depth.
	* @param MinDepth	The minimum depth for depth bounds test
	* @param MaxDepth	The maximum depth for depth bounds test.
	*					The valid values for fMinDepth and fMaxDepth are such that 0 <= fMinDepth <= fMaxDepth <= 1
	*/
	virtual void RHISetDepthBounds(float MinDepth, float MaxDepth) final override;

	virtual void RHICopyToStagingBuffer(FRHIBuffer* SourceBufferRHI, FRHIStagingBuffer* DestinationStagingBufferRHI, uint32 Offset, uint32 NumBytes) final override;
	virtual void RHIWriteGPUFence(FRHIGPUFence* FenceRHI) final override;

#if METAL_RHI_RAYTRACING
	virtual void RHIBindAccelerationStructureMemory(FRHIRayTracingScene* Scene, FRHIBuffer* Buffer, uint32 BufferOffset) final override;
	virtual void RHISetBindingsOnShaderBindingTable(
		FRHIShaderBindingTable* SBT, FRHIRayTracingPipelineState* Pipeline,
		uint32 NumBindings, const FRayTracingLocalShaderBindings* Bindings,
		ERayTracingBindingType BindingType) final override;

	void RHICommitShaderBindingTable(FRHIShaderBindingTable* InSBT, FRHIBuffer* InlineBindingDataBuffer) override;

	virtual void WriteCompactedAccelerationStructureSize(MTLAccelerationStructurePtr AccelerationStructure, FMetalBufferPtr CompactedStructureSizeBuffer, uint32_t Offset) = 0;
	virtual void CopyAndCompactAccelerationStructure(MTLAccelerationStructurePtr AccelerationStructureSrc, MTLAccelerationStructurePtr AccelerationStructureDest) = 0;

	virtual void BuildAccelerationStructure(FMetalBufferPtr CurInstanceBuffer, uint32_t InstanceBufferOffset, FMetalBufferPtr ScratchBuffer,
									uint32_t ScratchBufferOffset, FMetalBufferPtr HitGroupContributionsBuffer, uint32_t HitGroupContributionsBufferOffset, uint32_t MaxNumInstances, FMetalAccelerationStructure* AS) = 0;
	// BLAS build/refit take the geometry so the implementation can pick the right descriptor
	// (MTL3 vs MTL4) cached on FMetalRayTracingGeometry.
	virtual void BuildAccelerationStructure(FMetalRayTracingGeometry* Geometry, FMetalBufferPtr ScratchBuffer, uint32_t ScratchBufferOffset) = 0;
	virtual void RefitAccelerationStructure(FMetalRayTracingGeometry* Geometry, FMetalRayTracingGeometry* SourceGeometry, MTL::Buffer* ScratchBufferRes, uint32_t ScratchOffset) = 0;
#endif // METAL_RHI_RAYTRACING

	virtual void FillBuffer(MTL::Buffer* Buffer, NS::Range Range, uint8 Value) = 0;
	virtual void CopyFromTextureToBuffer(MTL::Texture* Texture, uint32 sourceSlice, uint32 sourceLevel, MTL::Origin sourceOrigin, MTL::Size sourceSize, FMetalBufferPtr toBuffer, uint32 destinationOffset, uint32 destinationBytesPerRow, uint32 destinationBytesPerImage, MTL::BlitOption options) = 0;
	virtual void CopyFromBufferToTexture(FMetalBufferPtr Buffer, uint32 sourceOffset, uint32 sourceBytesPerRow, uint32 sourceBytesPerImage, MTL::Size sourceSize, MTL::Texture* toTexture, uint32 destinationSlice, uint32 destinationLevel, MTL::Origin destinationOrigin, MTL::BlitOption options) = 0;
	virtual void CopyFromTextureToTexture(MTL::Texture* Texture, uint32 sourceSlice, uint32 sourceLevel, MTL::Origin sourceOrigin, MTL::Size sourceSize, MTL::Texture* toTexture, uint32 destinationSlice, uint32 destinationLevel, MTL::Origin destinationOrigin) = 0;
	virtual void CopyFromTextureToTexture(MTL::Texture* Texture, MTL::Texture* toTexture) = 0;
	virtual void CopyFromBufferToBuffer(FMetalBufferPtr SourceBuffer, NS::UInteger SourceOffset, FMetalBufferPtr DestinationBuffer, NS::UInteger DestinationOffset, NS::UInteger Size) = 0;

	virtual void SetupParallelContext(const FRHIParallelRenderPassInfo* ParallelRenderPassInfo) = 0;

	virtual void Finalize(TArray<FMetalPayload*>& OutPayloads) = 0;
	
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	void EnqueueDescriptorUpdate(FRHIDescriptorHandle InHandle, const IRDescriptorTableEntry& InDescriptor)
	{
		PendingDescriptorUpdates.Add(InHandle, InDescriptor);
	}
#endif
	
	virtual void PushDescriptorUpdates() = 0;
	virtual void InsertComputeMemoryBarrier(MTL::Stages ConsumerStages = MTL::StageAll) = 0;

	// Context-level barrier surface for resource TUs (Texture/UAV uploads); no-ops on Metal 3.
	virtual void EmitProducerBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias = false) = 0;
	virtual void EmitConsumerBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias = false) = 0;
	virtual void SetIntraPassBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias = false) = 0;
	
	enum class EPhase
	{
		Wait,
		UpdateReservedResources,
		Execute,
		Signal
	} CurrentPhase = EPhase::Wait;

	FMetalPayload* GetPayload(EPhase Phase)
	{
		if (Payloads.Num() == 0 || Phase < CurrentPhase)
		{
			NewPayload();
		}

		CurrentPhase = Phase;
		return Payloads.Last();
	}

	void NewPayload()
	{
		Payloads.Add(new FMetalPayload(Device.GetCommandQueue(EMetalQueueType::Direct)));
	}
	
	FMetalSyncPoint* GetContextSyncPoint()
	{
		if (!ContextSyncPoint)
		{
			ContextSyncPoint = FMetalSyncPoint::Create(EMetalSyncPointType::GPUAndCPU);
			BatchedSyncPoints.ToSignal.Add(ContextSyncPoint);
		}

		return ContextSyncPoint;
	}
	
	// Sync points which are waited at the start / signaled at the end 
	// of the whole batch of command lists this context recorded.
	struct
	{
		TArray<FMetalSyncPointRef> ToWait;
		TArray<FMetalSyncPointRef> ToSignal;
	} BatchedSyncPoints;
	
	// Inserts a command to signal the specified sync point
	void SignalSyncPoint(FMetalSyncPoint* SyncPoint);

	// Inserts a command that blocks the GPU queue until the specified sync point is signaled.
	void WaitSyncPoint(FMetalSyncPoint* SyncPoint);

	/** Queues a change of a reserved buffer's committed size (new absolute size in bytes). */
	void SetReservedBufferCommitSize(FMetalRHIBuffer* Buffer, uint64 CommitSizeInBytes);

	
	/** Update the event to capture all GPU work so far enqueued by this encoder. */
	void SignalEvent(MTLEventPtr Event, uint32_t SignalCount);
	
	/** Prevent further GPU work until the event is reached. */
	void WaitForEvent(MTLEventPtr Event, uint32_t SignalCount);
	
	/** Update the event to capture all GPU work so far enqueued by this encoder. */
	void SignalSharedEvent(MTLSharedEventPtr Event, uint32_t SignalCount);
	
	/** Prevent further GPU work until the event is reached. */
	void WaitForSharedEvent(MTLSharedEventPtr Event, uint32_t SignalCount);
	
#if PLATFORM_VISIONOS
    void BeginRenderingImmersive(const MetalRHIVisionOS::BeginRenderingImmersiveParams& Params);
    cp_frame_t SwiftFrame = nullptr;
#endif // PLATFORM_VISIONOS
    void SetCustomPresentViewport(FRHIViewport* Viewport) { CustomPresentViewport = Viewport; }
    FRHIViewport* CustomPresentViewport = nullptr;

	FMetalCommandBuffer* GetCurrentCommandBuffer();

	void BeginRecursiveCommand()
	{
		// Nothing to do
	}
    
    inline const TArray<FRHIUniformBuffer*>& GetStaticUniformBuffers() const
    {
        return StaticUniformBuffers;
    }
	
	inline TSharedRef<FMetalQueryBufferPool, ESPMode::ThreadSafe> GetQueryBufferPool()
	{
		return QueryBuffer.ToSharedRef();
	}

	inline FMetalStateCache& GetStateCache()
	{
		return StateCache;
	}
	
	inline FMetalCommandQueueBase& GetCommandQueue()
	{
		return CommandQueue;
	}
	
	inline FMetalDevice& GetDevice()
	{
		return Device;
	}
	
	inline bool IsInsideRenderPass() const
	{
		return bWithinRenderPass;
	}
	
	const FRHIShaderBindingLayout& GetShaderBindingLayout() const
	{
		static const FRHIShaderBindingLayout Default;
		return ShaderBindingLayout ? *ShaderBindingLayout : Default;
	}
	
	virtual void StartCommandBuffer() = 0;
	virtual void EndCommandBuffer() = 0;
	
	void FlushProfilerStats();
	
	void FlushCommands(EMetalFlushFlags Flags);

	// True between RHIBeginParallelRenderPass and the child's Finalize (Metal 4 path) — i.e.
	// when this context is currently a child of a parallel pass. Mirrors Vulkan's
	// FVulkanCommandListContext::GetParallelRenderPassInfo() shape. Used by RHIFinalizeContexts
	// to redirect the child's payload into the parent's info struct instead of forwarding
	// downstream. Returns null on the Metal 3 path and outside parallel passes.
	FMetalParallelRenderPassInfo* GetParallelInfo() const { return ParallelInfo; }

	// Called by FMetalDynamicRHI::RHIGetParallelCommandContext immediately after popping this
	// context from the pool, before SetupParallelContext runs. Pins the chain-position bits
	// the child's first MTL4::RenderCommandEncoder will be created with — encoder options are
	// immutable post-creation on MTL4, so this can't be deferred.
	void SetChainPosition(EMetal4RenderEncoderChainPosition InChainPosition) { ChainPosition = InChainPosition; }

protected:
	// The derived template passes a reference to its own (not-yet-constructed) encoder member;
	// this ctor must only store it, never dereference it.
	FMetalRHICommandContext(FMetalDevice& Device, FMetalEncoderCommon& InEncoderCommon);

	FMetalDevice& Device;

	/** The wrapper around the device command-queue for creating & committing command buffers to */
	FMetalCommandQueueBase& CommandQueue;

	/** Shared (branch-free) view of the concrete encoder owned by the derived template. */
	FMetalEncoderCommon& EncoderCommon;

	/** The cache of all tracked & accessible state. */
	FMetalStateCache StateCache;

	/** A pool of buffers for writing visibility query results. */
	TSharedPtr<FMetalQueryBufferPool, ESPMode::ThreadSafe> QueryBuffer;

	FMetalRenderPassDesc RenderPassDesc;

	uint64_t UploadSyncCounter = 0;

	bool bWithinRenderPass = false;
	bool bIsParallelContext = false;

	// Metal 4 parallel-pass state. Set by RHIGetParallelCommandContext when a child context
	// is spawned for a parallel render pass; consumed by SetupParallelContext (to open the
	// child's encoder with the right chain-position bits) and by Finalize (to redirect the
	// child's payload into ParallelInfo->ChildPayloads). Both null/Standalone outside a
	// parallel pass and on the Metal 3 path.
	FMetalParallelRenderPassInfo* ParallelInfo = nullptr;
	EMetal4RenderEncoderChainPosition ChainPosition = EMetal4RenderEncoderChainPosition::Standalone;

#if WITH_RHI_BREADCRUMBS
	// Per-context lookup table pairing RHIBeginBreadcrumbGPU → RHIEndBreadcrumbGPU by Node identity.
	// Holds an owning TRefCountPtr to each Instance for the Begin→End span; entry is removed in
	// RHIEndBreadcrumbGPU. Per-context scoping plus refcount avoids the cross-CB pointer-collision
	// that the previous global Node→Event map suffered.
	TMap<FRHIBreadcrumbNode*, TRefCountPtr<FMetalBreadcrumbInstance>> ActiveBreadcrumbInstances;
#endif

	TArray<FRHIUniformBuffer*> StaticUniformBuffers;

	// The array of recorded payloads the submission thread will process.
	// These are returned when the context is finalized.
	TArray<FMetalPayload*> Payloads;

	// A sync point signaled when all payloads in this context have completed.
	FMetalSyncPointRef ContextSyncPoint;

	FMetalParallelRenderPassInfo* ParallelRenderPassInfo;
	
	const FRHIShaderBindingLayout* ShaderBindingLayout = nullptr;
	
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	FMetalPendingDescriptorUpdates PendingDescriptorUpdates;
#endif
	
protected:
#if WITH_RHI_BREADCRUMBS
	// Drains ActiveBreadcrumbInstances by marking each entry orphaned in the profiler; called
	// from the dtor and the template's ResetContext.
	void DrainActiveBreadcrumbInstances();
#endif

private:
	void RHIClearMRT(bool bClearColor, int32 NumClearColors, const FLinearColor* ColorArray, bool bClearDepth, float Depth, bool bClearStencil, uint32 Stencil);
};

class FMetalRHIUploadContext : public IRHIUploadContext
{
public:
	FMetalRHIUploadContext(FMetalDevice& Device);
	~FMetalRHIUploadContext();
	
	typedef TFunction<void(FMetalRHICommandContext*)> UploadContextFunction;
	
	void Finalize(TArray<FMetalPayload*>& OutPayloads);
	
	void EnqueueFunction(UploadContextFunction Function)
	{
		UploadFunctions.Add(Function);
	}
	
private:
	FMetalRHICommandContext* UploadContext;
	TArray<UploadContextFunction> UploadFunctions;
};

struct FMetalContextArray : public TRHIPipelineArray<FMetalRHICommandContext*>
{
	FMetalContextArray(FRHIContextArray const& Contexts);
};
