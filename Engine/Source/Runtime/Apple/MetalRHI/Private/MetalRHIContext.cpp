// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalRHIContext.cpp: Metal RHI command context implementation.
=============================================================================*/

#include "MetalRHIContext.h"
#include "MetalRHICommandContextT.h"
#include "Apple/ScopeAutoreleasePool.h"
#include "MetalRHIPrivate.h"
#include "MetalRHIRenderQuery.h"
#include "MetalRHIVisionOSBridge.h"
#include "MetalBindlessDescriptors.h"
#include "MetalDevice.h"
#include "MetalCommandBuffer.h"
#include "MetalDynamicRHI.h"
#include "MetalProfiler.h"

#if PLATFORM_VISIONOS
#import <CompositorServices/CompositorServices.h>
#endif

static int32 GMetalSampleBlitEncoderTimings = 0;
static FAutoConsoleVariableRef CVarMetalSampleBlitEncoderTimings(
	TEXT("rhi.Metal.SampleBlitEncoderTimings"),
	GMetalSampleBlitEncoderTimings,
	TEXT("Whether to include Blit Encoder Timings in GPU Stats, can cause poor perf due to splitting encoders (Metal 3 only): off"));

static int32 GMetalSampleComputeEncoderTimings = 0;
static FAutoConsoleVariableRef CVarMetalSampleComputeEncoderTimings(
	TEXT("rhi.Metal.SampleComputeEncoderTimings"),
	GMetalSampleComputeEncoderTimings,
	TEXT("Whether to include Compute Encoder Timings in GPU Stats, can cause poor perf due to splitting encoders (Metal 3 only): off"));

static int32 GMetalConcurrentDispatch = 1;
static FAutoConsoleVariableRef CVarMetalConcurrentDispatch(
	TEXT("rhi.Metal.ConcurrentDispatch"),
	GMetalConcurrentDispatch,
	TEXT("Whether concurrent dispatch is on or off: default on"));

void METALRHI_API SafeReleaseMetalObject(NS::Object* Object)
{
	if(GIsMetalInitialized && GDynamicRHI && Object)
	{
		if(!IsRunningRHIInSeparateThread())
		{
			FMetalDynamicRHI::Get().DeferredDelete(Object);
		}
		else
		{
			FFunctionGraphTask::CreateAndDispatchWhenReady(
			   [Object]()
			   {
				   FMetalDynamicRHI::Get().DeferredDelete(Object);
			   },
			   QUICK_USE_CYCLE_STAT(FExecuteRHIThreadTask, STATGROUP_TaskGraphTasks), nullptr, ENamedThreads::RHIThread);
		}
		
		return;
	}
	Object->release();
}

FMetalRHICommandContext::FMetalRHICommandContext(FMetalDevice& MetalDevice, FMetalEncoderCommon& InEncoderCommon)
	: Device(MetalDevice)
	, CommandQueue(Device.GetCommandQueue(EMetalQueueType::Direct))
	, EncoderCommon(InEncoderCommon)
	, StateCache(MetalDevice)
	, QueryBuffer(new FMetalQueryBufferPool(MetalDevice))
	, bWithinRenderPass(false)
{
	StaticUniformBuffers.AddZeroed(FUniformBufferStaticSlotRegistry::Get().GetSlotCount());
}

FMetalRHICommandContext::~FMetalRHICommandContext()
{
#if WITH_RHI_BREADCRUMBS
	DrainActiveBreadcrumbInstances();
#endif
}

FMetalRHICommandContext* CreateMetalRHICommandContext(FMetalDevice& Device)
{
	if (Device.IsMetal4Device())
	{
		return new TMetalRHICommandContext<FMetal4CommandEncoder>(Device);
	}
	return new TMetalRHICommandContext<FMetal3CommandEncoder>(Device);
}

#if WITH_RHI_BREADCRUMBS
void FMetalRHICommandContext::DrainActiveBreadcrumbInstances()
{
	if (ActiveBreadcrumbInstances.IsEmpty())
	{
		return;
	}

	FMetalBreadcrumbProfiler* Profiler = FMetalBreadcrumbProfiler::GetInstance();
	for (const TPair<FRHIBreadcrumbNode*, TRefCountPtr<FMetalBreadcrumbInstance>>& Pair : ActiveBreadcrumbInstances)
	{
		Profiler->MarkOrphaned(Pair.Value);
	}
	ActiveBreadcrumbInstances.Empty();
}
#endif

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::ResetContext()
{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	check(!PendingDescriptorUpdates.Num());
#endif

	// Reset cached state in the encoder
	StateCache.Reset();

	// Reset the current encoder
	Encoder.Reset();

	// Reallocate if necessary to ensure >= 80% usage, otherwise we're just too wasteful
	Encoder.GetRingBuffer().Shrink();

	// make sure first SetRenderTarget goes through
	StateCache.InvalidateRenderTargets();

	ShaderBindingLayout = nullptr;
	FMemory::Memzero(StaticUniformBuffers.GetData(), StaticUniformBuffers.Num() * sizeof(FRHIUniformBuffer*));

	bIsParallelContext = false;
	ParallelInfo = nullptr;
	ChainPosition = EMetal4RenderEncoderChainPosition::Standalone;

#if WITH_RHI_BREADCRUMBS
	DrainActiveBreadcrumbInstances();
#endif
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::SetupParallelContext(const FRHIParallelRenderPassInfo* InRenderPassInfo)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	FMetalParallelRenderPassInfo* InParallelInfo = static_cast<FMetalParallelRenderPassInfo*>(InRenderPassInfo->RHIPlatformData);

	if constexpr (TEnc::bIsMetal4)
	{
		ParallelInfo = InParallelInfo;

		if (!Encoder.GetCommandBuffer())
		{
			StartCommandBuffer();
		}

		Encoder.BeginRenderCommandEncoding(InParallelInfo->RenderPassDesc.GetMetal4(), ChainPosition);

#if WITH_RHI_BREADCRUMBS
		if (ChainPosition == EMetal4RenderEncoderChainPosition::ResumingAndSuspending)
		{
			Encoder.WriteTimestamp(EMetal4TimestampStage::Top, Encoder.GetCommandBuffer()->BeginWorkTimestamp);
		}
#endif
	}
	else
	{
		// Metal 3 path — unchanged: children share the parent's MTLParallelRenderCommandEncoder.
		Encoder.BeginRenderCommandEncoding(InParallelInfo->RenderPassDesc.GetMetal3(), InParallelInfo->ParallelEncoder);
	}

	RenderPassInfo = *static_cast<const FRHIRenderPassInfo*>(InRenderPassInfo);
	RenderPassDesc = InParallelInfo->RenderPassDesc;

	StateCache.StartRenderPass(RenderPassInfo, nullptr, RenderPassDesc, true);

	StateCache.SetRenderTargetsActive(true);
	StateCache.SetRenderStoreActions(&Encoder, false);

	bWithinRenderPass = true;
	bIsParallelContext = true;
	
	// Set the viewport to the full size of render target 0.
	if (RenderPassInfo.ColorRenderTargets[0].RenderTarget)
	{
		const FRHIRenderPassInfo::FColorEntry& RenderTargetView = RenderPassInfo.ColorRenderTargets[0];
		FMetalSurface* RenderTarget = GetMetalSurfaceFromRHITexture(RenderTargetView.RenderTarget);

		uint32 Width = FMath::Max((uint32)(RenderTarget->Texture->width() >> RenderTargetView.MipIndex), (uint32)1);
		uint32 Height = FMath::Max((uint32)(RenderTarget->Texture->height() >> RenderTargetView.MipIndex), (uint32)1);

		RHISetViewport(0.0f, 0.0f, 0.0f, (float)Width, (float)Height, 1.0f);
	}
}

static uint32_t MAX_COLOR_RENDER_TARGETS_PER_DESC = 8;

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::BeginComputeEncoder()
{
	MTL_SCOPED_AUTORELEASE_POOL;

	SCOPE_CYCLE_COUNTER(STAT_MetalSwitchToComputeTime);

	check(!bWithinRenderPass);
	check(IsInParallelRenderingThread());

	if (!Encoder.GetCommandBuffer())
	{
		StartCommandBuffer();
		check(Encoder.GetCommandBuffer());
	}

	StateCache.SetStateDirty();

	if (!Encoder.IsComputeCommandEncoderActive())
	{
		StateCache.ClearPreviousComputeState();
		if (Encoder.IsAnyCommandEncoderActive())
		{
			Encoder.EndEncoding();
			StateCache.ResetBindings();
		}
		MTL::DispatchType DispatchType = GMetalConcurrentDispatch ? MTL::DispatchTypeConcurrent : MTL::DispatchTypeSerial;
		Encoder.BeginComputeCommandEncoding(DispatchType);
	}

	check(Encoder.IsComputeCommandEncoderActive());
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::EndComputeEncoder()
{
	check(Encoder.IsComputeCommandEncoderActive());

#if WITH_PROFILEGPU
	if constexpr (!TEnc::bIsMetal4)
	{
		if(Device.SupportsFeature(EMetalFeaturesStageCounterSampling) && GMetalSampleComputeEncoderTimings)
		{
			Encoder.EndEncoding();
			StateCache.ResetBindings();
		}
	}
#endif
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::BeginBlitEncoder()
{
	MTL_SCOPED_AUTORELEASE_POOL;

	SCOPE_CYCLE_COUNTER(STAT_MetalSwitchToBlitTime);
	check(!bWithinRenderPass);

	if (!Encoder.GetCommandBuffer())
	{
		StartCommandBuffer();
		check(Encoder.GetCommandBuffer());
	}

	if (!Encoder.IsBlitCommandEncoderActive())
	{
		if (Encoder.IsAnyCommandEncoderActive())
		{
			Encoder.EndEncoding();
			StateCache.ResetBindings();
		}

		Encoder.BeginBlitCommandEncoding();
	}

	check(Encoder.IsBlitCommandEncoderActive());
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::EndBlitEncoder()
{
	check(Encoder.IsBlitCommandEncoderActive());

#if WITH_PROFILEGPU
	if constexpr (!TEnc::bIsMetal4)
	{
		if(Device.SupportsFeature(EMetalFeaturesStageCounterSampling) && GMetalSampleBlitEncoderTimings)
		{
			Encoder.EndEncoding();
			StateCache.ResetBindings();
		}
	}
#endif
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::PushDescriptorUpdates()
{
	MTL_SCOPED_AUTORELEASE_POOL;

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	if (PendingDescriptorUpdates.Num())
	{
		check(!bWithinRenderPass);

		Device.GetBindlessDescriptorManager()->FlushPendingDescriptorUpdates(*this, Encoder, PendingDescriptorUpdates);
		PendingDescriptorUpdates.Empty();
	}
#endif
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIBeginParallelRenderPass(TSharedPtr<FRHIParallelRenderPassInfo> InInfo, const TCHAR* InName)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	PushDescriptorUpdates();

	RenderPassInfo = *StaticCastSharedPtr<FRHIRenderPassInfo>(InInfo);

	ParallelRenderPassInfo = new FMetalParallelRenderPassInfo;
	InInfo->RHIPlatformData = ParallelRenderPassInfo;

	if constexpr (TEnc::bIsMetal4)
	{
		if (Encoder.GetCommandBuffer())
		{
			EndCommandBuffer();
		}
		NewPayload();
	}
	else
	{
		// Metal 3 needs the parent CB to host the MTLParallelRenderCommandEncoder.
		if (!Encoder.GetCommandBuffer())
		{
			StartCommandBuffer();
			check(Encoder.GetCommandBuffer());
		}

		check(Encoder.GetCommandBuffer());
	}

	StateCache.SetStateDirty();
	StateCache.SetRenderTargetsActive(true);

	FMetalQueryBufferRef VisBuffer = nullptr;
	if(RenderPassInfo.NumOcclusionQueries > 0)
	{
		VisBuffer = QueryBuffer->AcquireQueryBuffer(RenderPassInfo.NumOcclusionQueries);
	}

	StateCache.StartRenderPass(RenderPassInfo, VisBuffer, FMetalRenderPassDesc(), false);
	RenderPassDesc = StateCache.GetRenderPassDescriptor();

	if (Encoder.IsAnyCommandEncoderActive())
	{
		Encoder.EndEncoding();
	}

	check(IsInParallelRenderingThread());

	if constexpr (TEnc::bIsMetal4)
	{
		ParallelRenderPassInfo->RenderPassDesc = RenderPassDesc;
		ParallelRenderPassInfo->ParallelEncoder = nullptr;
	}
	else
	{
		Encoder.SetRenderPassDescriptor(RenderPassDesc.GetMetal3());
		MTLParallelRenderCommandEncoderPtr ParallelEncoder = Encoder.BeginParallelRenderCommandEncoding();

		ParallelRenderPassInfo->ParallelEncoder = ParallelEncoder;
		ParallelRenderPassInfo->RenderPassDesc = RenderPassDesc;

		StateCache.SetRenderStoreActions(&Encoder);
	}

	bWithinRenderPass = true;
	
	// Set the viewport to the full size of render target 0.
	if (RenderPassInfo.ColorRenderTargets[0].RenderTarget)
	{
		const FRHIRenderPassInfo::FColorEntry& RenderTargetView = RenderPassInfo.ColorRenderTargets[0];
		FMetalSurface* RenderTarget = GetMetalSurfaceFromRHITexture(RenderTargetView.RenderTarget);

		uint32 Width = FMath::Max((uint32)(RenderTarget->Texture->width() >> RenderTargetView.MipIndex), (uint32)1);
		uint32 Height = FMath::Max((uint32)(RenderTarget->Texture->height() >> RenderTargetView.MipIndex), (uint32)1);

		RHISetViewport(0.0f, 0.0f, 0.0f, (float)Width, (float)Height, 1.0f);
	}
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIEndParallelRenderPass()
{
	check(bWithinRenderPass);

	if constexpr (TEnc::bIsMetal4)
	{
		FMetalPayload* ParentPayload = GetPayload(EPhase::Execute);
		{
			FScopeLock Lock(&ParallelRenderPassInfo->ChildPayloadsCS);
			for (FMetalPayload* Child : ParallelRenderPassInfo->ChildPayloads)
			{
				ParentPayload->Merge(*Child);
				delete Child;
			}
			ParallelRenderPassInfo->ChildPayloads.Reset();
		}

		MTL4::RenderPassDescriptor* ChainDesc = ParallelRenderPassInfo->RenderPassDesc.GetMetal4();
		check(ChainDesc);
		FMetalCommandBuffer* ClosingCB = CommandQueue.CreateCommandBuffer();
		{
			MTL_SCOPED_AUTORELEASE_POOL;
			NS::SharedPtr<MTL4::RenderPassDescriptor> ClosingDesc = NS::TransferPtr(ChainDesc->copy());

			const MTL::StoreAction* ResolvedColorStores = StateCache.GetColorStoreActions();
			MTL::RenderPassColorAttachmentDescriptorArray* ColorAttachments = ClosingDesc->colorAttachments();
			for (uint32 i = 0; i < MaxSimultaneousRenderTargets; ++i)
			{
				MTL::RenderPassColorAttachmentDescriptor* ColorAttachment = ColorAttachments->object(i);
				if (ColorAttachment->texture())
				{
					if (ColorAttachment->storeAction() == MTL::StoreActionUnknown)
					{
						ColorAttachment->setStoreAction(ResolvedColorStores[i]);
					}
					// Memoryless attachments have no backing memory to Load from; keep their original action.
					if (ColorAttachment->texture()->storageMode() != MTL::StorageModeMemoryless)
					{
						ColorAttachment->setLoadAction(MTL::LoadActionLoad);
					}
				}
			}
			if (ClosingDesc->depthAttachment()->texture())
			{
				if (ClosingDesc->depthAttachment()->storeAction() == MTL::StoreActionUnknown)
				{
					ClosingDesc->depthAttachment()->setStoreAction(StateCache.GetDepthStoreAction());
				}
				if (ClosingDesc->depthAttachment()->texture()->storageMode() != MTL::StorageModeMemoryless)
				{
					ClosingDesc->depthAttachment()->setLoadAction(MTL::LoadActionLoad);
				}
			}
			if (ClosingDesc->stencilAttachment()->texture())
			{
				if (ClosingDesc->stencilAttachment()->storeAction() == MTL::StoreActionUnknown)
				{
					ClosingDesc->stencilAttachment()->setStoreAction(StateCache.GetStencilStoreAction());
				}
				if (ClosingDesc->stencilAttachment()->texture()->storageMode() != MTL::StorageModeMemoryless)
				{
					ClosingDesc->stencilAttachment()->setLoadAction(MTL::LoadActionLoad);
				}
			}

			NS::SharedPtr<MTL4::RenderCommandEncoder> ClosingEncoder = NS::RetainPtr(
				ClosingCB->GetMTL4CmdBuffer()->renderCommandEncoder(ClosingDesc.get(),
					MTL4::RenderEncoderOptionResuming));
			ClosingEncoder->endEncoding();
		}
		ParentPayload->CommandBuffersToExecute.Add(ClosingCB);

		// Force the next parent work into a fresh payload so this chain's commit() batch ends here
		NewPayload();

		bWithinRenderPass = false;
		RenderPassDesc.Reset();
		delete ParallelRenderPassInfo;
		ParallelRenderPassInfo = nullptr;

		// Resolve uses a blit encoder, so it must run after EndEncoding.
		UE::RHICore::ResolveRenderPassTargets(RenderPassInfo, [this](UE::RHICore::FResolveTextureInfo Info)
		{
			ResolveTexture(Info);
		});

		return;
	}

	Encoder.EndEncoding();
	StateCache.ResetBindings();

	bWithinRenderPass = false;

	UE::RHICore::ResolveRenderPassTargets(RenderPassInfo, [this](UE::RHICore::FResolveTextureInfo Info)
	{
		ResolveTexture(Info);
	});

	RenderPassDesc.Reset();

	delete ParallelRenderPassInfo;
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIBeginRenderPass(const FRHIRenderPassInfo& InInfo, const TCHAR* InName)
{
    MTL_SCOPED_AUTORELEASE_POOL;

	PushDescriptorUpdates();

	RenderPassInfo = InInfo;

	if (!Encoder.GetCommandBuffer())
	{
		StartCommandBuffer();
		check(Encoder.GetCommandBuffer());
	}

	StateCache.SetStateDirty();
	StateCache.SetRenderTargetsActive(true);

	FMetalQueryBufferRef VisBuffer = nullptr;
	if(InInfo.NumOcclusionQueries > 0)
	{
		VisBuffer = QueryBuffer->AcquireQueryBuffer(InInfo.NumOcclusionQueries);
	}

	StateCache.StartRenderPass(InInfo, VisBuffer, FMetalRenderPassDesc(), false);

	RenderPassDesc = StateCache.GetRenderPassDescriptor();

	if (!Encoder.IsRenderCommandEncoderActive())
	{
		if (Encoder.IsAnyCommandEncoderActive())
		{
			Encoder.EndEncoding();
			StateCache.ResetBindings();
		}
		if constexpr (TEnc::bIsMetal4)
		{
			Encoder.SetRenderPassDescriptor(RenderPassDesc.GetMetal4());
		}
		else
		{
			Encoder.SetRenderPassDescriptor(RenderPassDesc.GetMetal3());
		}
		Encoder.BeginRenderCommandEncoding();
	}

	StateCache.SetRenderStoreActions(&Encoder, false);
	check(Encoder.IsRenderCommandEncoderActive());

	bWithinRenderPass = true;
	
	// Set the viewport to the full size of render target 0.
	if (InInfo.ColorRenderTargets[0].RenderTarget)
	{
		const FRHIRenderPassInfo::FColorEntry& RenderTargetView = InInfo.ColorRenderTargets[0];
		FMetalSurface* RenderTarget = GetMetalSurfaceFromRHITexture(RenderTargetView.RenderTarget);

		uint32 Width = FMath::Max((uint32)(RenderTarget->Texture->width() >> RenderTargetView.MipIndex), (uint32)1);
		uint32 Height = FMath::Max((uint32)(RenderTarget->Texture->height() >> RenderTargetView.MipIndex), (uint32)1);

		RHISetViewport(0.0f, 0.0f, 0.0f, (float)Width, (float)Height, 1.0f);
	}
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIEndRenderPass()
{
	check(bWithinRenderPass);
	check(Encoder.IsRenderCommandEncoderActive());

	if constexpr (TEnc::bIsMetal4)
	{
		// Parked so the pass epilogue's RHIBeginTransitions can put its producer barrier on this encoder.
		Encoder.EndEncoding(/*bParkRenderEncoder*/ true);
	}
	else
	{
		Encoder.EndEncoding();
	}

	bWithinRenderPass = false;

	// Resolve uses a blit encoder, so it must run after EndEncoding.
	bool bFencedForResolve = false;
	UE::RHICore::ResolveRenderPassTargets(RenderPassInfo, [this, &bFencedForResolve](UE::RHICore::FResolveTextureInfo Info)
	{
		if constexpr (TEnc::bIsMetal4)
		{
			// The resolve's blit ends the parked encoder before the epilogue's RHIBeginTransitions can barrier on it.
			if (!bFencedForResolve)
			{
				Encoder.EmitBeginTransitionProducerBarrier(MTL::StageAll, MTL::StageAll);
				bFencedForResolve = true;
			}
		}
		ResolveTexture(Info);
	});
	
	StateCache.EndRenderPass();
	StateCache.ResetBindings();
	RenderPassDesc.Reset();
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::ResolveTexture(UE::RHICore::FResolveTextureInfo Info)
{
    MTL_SCOPED_AUTORELEASE_POOL;
    
	FMetalSurface* Source = GetMetalSurfaceFromRHITexture(Info.SourceTexture);
	FMetalSurface* Destination = GetMetalSurfaceFromRHITexture(Info.DestTexture);

	const FRHITextureDesc& SourceDesc = Source->GetDesc();
	const FRHITextureDesc& DestinationDesc = Destination->GetDesc();

	const bool bDepthStencil = SourceDesc.Format == PF_DepthStencil;
	const bool bSupportsMSAADepthResolve = Device.SupportsFeature(EMetalFeaturesMSAADepthResolve);
	const bool bSupportsMSAAStoreAndResolve = Device.SupportsFeature(EMetalFeaturesMSAAStoreAndResolve);
	
	// Resolve required - Device must support this - Using Shader for resolve not supported amd NumSamples should be 1
	check((!bDepthStencil && bSupportsMSAAStoreAndResolve) || (bDepthStencil && bSupportsMSAADepthResolve));

	MTL::Origin Origin(0, 0, 0);
    MTL::Size Size(0, 0, 1);

	if (Info.ResolveRect.IsValid())
	{
		Origin.x    = Info.ResolveRect.X1;
		Origin.y    = Info.ResolveRect.Y1;
		Size.width  = Info.ResolveRect.X2 - Info.ResolveRect.X1;
		Size.height = Info.ResolveRect.Y2 - Info.ResolveRect.Y1;
	}
	else
	{
		Size.width  = FMath::Max<uint32>(1, SourceDesc.Extent.X >> Info.MipLevel);
		Size.height = FMath::Max<uint32>(1, SourceDesc.Extent.Y >> Info.MipLevel);
	}

	int32 ArraySliceBegin = Info.ArraySlice;
	int32 ArraySliceEnd   = Info.ArraySlice + 1;

	if (Info.ArraySlice < 0)
	{
		ArraySliceBegin = 0;
		ArraySliceEnd   = SourceDesc.ArraySize;
	}

	BeginBlitEncoder();

	Encoder.EmitConsumerBarrier(MTL::StageAll, MTL::StageBlit, /*bResourceAlias=*/true);

	for (int32 ArraySlice = ArraySliceBegin; ArraySlice < ArraySliceEnd; ArraySlice++)
	{
		Encoder.CopyFromTextureToTexture(Source->MSAAResolveTexture.get(), ArraySlice, Info.MipLevel, Origin, Size, Destination->Texture.get(), ArraySlice, Info.MipLevel, Origin);
	}

	EndBlitEncoder();
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHINextSubpass()
{
#if PLATFORM_MAC
	if (RenderPassInfo.SubpassHint == ESubpassHint::DepthReadSubpass)
	{
		if (Encoder.IsRenderCommandEncoderActive())
		{
			if constexpr (TEnc::bIsMetal4)
			{
				Encoder.SetIntraPassBarrier(MTL::StageFragment, MTL::StageVertex, /*bResourceAlias=*/false);
				Encoder.FlushBarriers();
			}
			else
			{
				// Metal 3: explicit render-target-scoped memory barrier between subpasses.
				MTL::RenderCommandEncoder* RenderEncoder = Encoder.GetRenderCommandEncoder();
				check(RenderEncoder);
				RenderEncoder->memoryBarrier(MTL::BarrierScopeRenderTargets, MTL::RenderStageFragment, MTL::RenderStageVertex);
			}
		}
	}
#endif
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::FillBuffer(MTL::Buffer* Buffer, NS::Range Range, uint8 Value)
{
	check(Buffer);

	Encoder.EmitConsumerBarrier(MTL::StageAll, MTL::StageBlit);

	BeginBlitEncoder();
	Encoder.FillBuffer(Buffer, Range, Value);
	EndBlitEncoder();
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::CopyFromTextureToBuffer(MTL::Texture* Texture, uint32 sourceSlice, uint32 sourceLevel, MTL::Origin sourceOrigin, MTL::Size sourceSize, FMetalBufferPtr toBuffer, uint32 destinationOffset, uint32 destinationBytesPerRow, uint32 destinationBytesPerImage, MTL::BlitOption options)
{
	Encoder.EmitConsumerBarrier(MTL::StageAll, MTL::StageBlit);

	BeginBlitEncoder();
	Encoder.CopyFromTextureToBuffer(Texture, sourceSlice, sourceLevel, sourceOrigin, sourceSize, toBuffer, destinationOffset, destinationBytesPerRow, destinationBytesPerImage, options);
	EndBlitEncoder();
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::CopyFromBufferToTexture(FMetalBufferPtr Buffer, uint32 sourceOffset, uint32 sourceBytesPerRow, uint32 sourceBytesPerImage, MTL::Size sourceSize, MTL::Texture* toTexture, uint32 destinationSlice, uint32 destinationLevel, MTL::Origin destinationOrigin, MTL::BlitOption options)
{
	Encoder.EmitConsumerBarrier(MTL::StageAll, MTL::StageBlit);

	BeginBlitEncoder();
	Encoder.CopyFromBufferToTexture(Buffer, sourceOffset, sourceBytesPerRow, sourceBytesPerImage, sourceSize, toTexture, destinationSlice, destinationLevel, destinationOrigin, options);
	EndBlitEncoder();
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::CopyFromTextureToTexture(MTL::Texture* Texture, uint32 sourceSlice, uint32 sourceLevel, MTL::Origin sourceOrigin, MTL::Size sourceSize, MTL::Texture* toTexture, uint32 destinationSlice, uint32 destinationLevel, MTL::Origin destinationOrigin)
{
	Encoder.EmitConsumerBarrier(MTL::StageAll, MTL::StageBlit);

	BeginBlitEncoder();
	Encoder.CopyFromTextureToTexture(Texture, sourceSlice, sourceLevel, sourceOrigin, sourceSize, toTexture, destinationSlice, destinationLevel, destinationOrigin);
	EndBlitEncoder();
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::CopyFromTextureToTexture(MTL::Texture* Texture, MTL::Texture* toTexture)
{
	Encoder.EmitConsumerBarrier(MTL::StageAll, MTL::StageBlit);

	BeginBlitEncoder();
	Encoder.CopyFromTextureToTexture(Texture, toTexture);
	EndBlitEncoder();
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::CopyFromBufferToBuffer(FMetalBufferPtr SourceBuffer, NS::UInteger SourceOffset, FMetalBufferPtr DestinationBuffer, NS::UInteger DestinationOffset, NS::UInteger Size)
{
	Encoder.EmitConsumerBarrier(MTL::StageAll, MTL::StageBlit);

	BeginBlitEncoder();
	Encoder.CopyFromBufferToBuffer(SourceBuffer, SourceOffset, DestinationBuffer, DestinationOffset, Size);
	EndBlitEncoder();
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::EmitProducerBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias)
{
	Encoder.EmitProducerBarrier(BeforeStage, AfterStage, bResourceAlias);
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::EmitConsumerBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias)
{
	Encoder.EmitConsumerBarrier(BeforeStage, AfterStage, bResourceAlias);
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::SetIntraPassBarrier(MTL::Stages BeforeStage, MTL::Stages AfterStage, bool bResourceAlias)
{
	Encoder.SetIntraPassBarrier(BeforeStage, AfterStage, bResourceAlias);
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::Finalize(TArray<FMetalPayload*>& OutPayloads)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	FlushProfilerStats();
	
	// A suspending chain encoder (parallel children only) leaves the command buffer in a suspended
	// state once closed, after which WriteTimestamp can no longer target it. The teardown below
	// closes it via RHIEndRenderPass, so take the end-of-work timestamp here while the encoder is
	// still open — otherwise FEndWork resolves to zero and the CB's work marker is never drawn.
	if constexpr (TEnc::bIsMetal4)
	{
		FMetalCommandBuffer* CommandBuffer = Encoder.GetCommandBuffer();
		if (CommandBuffer
			&& ChainPosition != EMetal4RenderEncoderChainPosition::Standalone
			&& Encoder.IsAnyCommandEncoderActive()
			&& !CommandBuffer->EndWorkTimestamp)
		{
			auto& Event = CommandBuffer->EmplaceProfilerEvent<UE::RHI::GPUProfiler::FEvent::FEndWork>();
			Event.GPUTimestampBOP = 0;
			CommandBuffer->SetEndWorkTimestamp(&Event.GPUTimestampBOP);
#if WITH_RHI_BREADCRUMBS
			Encoder.WriteTimestamp(EMetal4TimestampStage::Bottom, &Event.GPUTimestampBOP);
#endif
		}
	}

	if (Encoder.IsAnyCommandEncoderActive())
	{
		if (Encoder.IsRenderCommandEncoderActive())
		{
			RHIEndRenderPass();
		}
		else
		{
			Encoder.EndEncoding();
		}
	}

	PushDescriptorUpdates();

	if (Encoder.GetCommandBuffer())
	{
		check(!bIsParallelContext || TEnc::bIsMetal4);
		EndCommandBuffer();
	}

	// Collect the context's batch of sync points to wait/signal
	if (BatchedSyncPoints.ToWait.Num())
	{
		FMetalPayload* Payload = Payloads.Num()
			? Payloads[0]
			: GetPayload(EPhase::Wait);

		Payload->SyncPointsToWait.Append(BatchedSyncPoints.ToWait);
		BatchedSyncPoints.ToWait.Reset();
	}

	if (BatchedSyncPoints.ToSignal.Num())
	{
		GetPayload(EPhase::Signal)->SyncPointsToSignal.Append(BatchedSyncPoints.ToSignal);
		BatchedSyncPoints.ToSignal.Reset();
	}

	ContextSyncPoint = nullptr;

	// Metal 4 parallel-child path hand the payload off to the parent's FMetalParallelRenderPassInfo
	if (ParallelInfo != nullptr)
	{
		check(TEnc::bIsMetal4);
		FScopeLock Lock(&ParallelInfo->ChildPayloadsCS);

		if (ChainPosition == EMetal4RenderEncoderChainPosition::Suspending)
		{
			ParallelInfo->ChildPayloads.Insert(MoveTemp(Payloads), 0);
		}
		else
		{
			ParallelInfo->ChildPayloads.Append(MoveTemp(Payloads));
		}
	}
	else
	{
		OutPayloads.Append(MoveTemp(Payloads));
	}
}

void FMetalRHICommandContext::SignalSyncPoint(FMetalSyncPoint* SyncPoint)
{
	if (EncoderCommon.GetCommandBuffer())
	{
		EndCommandBuffer();
	}

	GetPayload(EPhase::Signal)->SyncPointsToSignal.Add(SyncPoint);
}

void FMetalRHICommandContext::WaitSyncPoint(FMetalSyncPoint* SyncPoint)
{
	if (EncoderCommon.GetCommandBuffer())
	{
		EndCommandBuffer();
	}

	GetPayload(EPhase::Wait)->SyncPointsToWait.Add(SyncPoint);
}

void FMetalRHICommandContext::SignalEvent(MTLEventPtr Event, uint32_t SignalCount)
{
	GetCurrentCommandBuffer()->AddSignalEvent(Event.get(), SignalCount);
}

void FMetalRHICommandContext::WaitForEvent(MTLEventPtr Event, uint32_t SignalCount)
{
	GetCurrentCommandBuffer()->AddWaitEvent(Event.get(), SignalCount);
}

void FMetalRHICommandContext::SignalSharedEvent(MTLSharedEventPtr Event, uint32_t SignalCount)
{
	GetCurrentCommandBuffer()->AddSignalSharedEvent(Event.get(), SignalCount);
}

void FMetalRHICommandContext::WaitForSharedEvent(MTLSharedEventPtr Event, uint32_t SignalCount)
{
	GetCurrentCommandBuffer()->AddWaitSharedEvent(Event.get(), SignalCount);
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::StartCommandBuffer()
{
	check(!Encoder.GetCommandBuffer());

	Encoder.StartCommandBuffer();

	FMetalCommandBuffer* CommandBuffer = Encoder.GetCommandBuffer();
	auto& Event = CommandBuffer->EmplaceProfilerEvent<UE::RHI::GPUProfiler::FEvent::FBeginWork>(0);
	Event.GPUTimestampTOP = 0;
	CommandBuffer->SetBeginWorkTimestamp(&Event.GPUTimestampTOP);

	if constexpr (TEnc::bIsMetal4)
	{
#if WITH_RHI_BREADCRUMBS
		// A CB-level write ahead of a resuming chain encoder reads back 0; SetupParallelContext writes it on the encoder instead.
		if (ChainPosition != EMetal4RenderEncoderChainPosition::ResumingAndSuspending)
		{
			Encoder.WriteTimestamp(EMetal4TimestampStage::Top, &Event.GPUTimestampTOP);
		}
#endif
	}

	// Add new command buffer to payload
	GetPayload(EPhase::Execute)->CommandBuffersToExecute.Add(Encoder.GetCommandBuffer());
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::EndCommandBuffer()
{
	check(Encoder.GetCommandBuffer());
	check(!bWithinRenderPass);

	FMetalCommandBuffer* CommandBuffer = Encoder.GetCommandBuffer();

	// Finalize may already have taken this CB's end-of-work timestamp before closing a suspending
	// chain encoder; a second FEndWork here would unbalance the profiler's work markers.
	UE::RHI::GPUProfiler::FEvent::FEndWork* EndWorkEvent = nullptr;
	if (!CommandBuffer->EndWorkTimestamp)
	{
		EndWorkEvent = &CommandBuffer->EmplaceProfilerEvent<UE::RHI::GPUProfiler::FEvent::FEndWork>();
		EndWorkEvent->GPUTimestampBOP = 0;
		CommandBuffer->SetEndWorkTimestamp(&EndWorkEvent->GPUTimestampBOP);
	}

	if (Encoder.IsAnyCommandEncoderActive())
	{
		Encoder.EndEncoding();
	}

	if constexpr (TEnc::bIsMetal4)
	{
		if (EndWorkEvent)
		{
#if WITH_RHI_BREADCRUMBS
			Encoder.WriteTimestamp(EMetal4TimestampStage::Bottom, &EndWorkEvent->GPUTimestampBOP);
#endif
		}
	}

	Encoder.EndCommandBuffer(this);
}

FMetalCommandBuffer* FMetalRHICommandContext::GetCurrentCommandBuffer()
{
	if (!EncoderCommon.GetCommandBuffer())
	{
		StartCommandBuffer();
	}
	return EncoderCommon.GetCommandBuffer();
}

void FMetalRHICommandContext::FlushProfilerStats()
{
	// Flush accumulated draw stats
	if (StatEvent && !bIsParallelContext)
	{
		GetCurrentCommandBuffer()->EmplaceProfilerEvent<UE::RHI::GPUProfiler::FEvent::FStats>() = StatEvent;
		StatEvent = {};
	}
}

void FMetalRHICommandContext::FlushCommands(EMetalFlushFlags FlushFlags)
{
	FMetalSyncPointRef SyncPoint;
	if (EnumHasAnyFlags(FlushFlags, EMetalFlushFlags::WaitForCompletion))
	{
		SyncPoint = FMetalSyncPoint::Create(EMetalSyncPointType::GPUAndCPU);
		SignalSyncPoint(SyncPoint);
	}

	FGraphEventRef SubmissionEvent;
	if (EnumHasAnyFlags(FlushFlags, EMetalFlushFlags::WaitForSubmission))
	{
		SubmissionEvent = FGraphEvent::CreateGraphEvent();
		GetPayload(EPhase::Signal)->SubmissionEvent = SubmissionEvent;
	}

	FMetalFinalizedCommands* FinalizedPayloads = new FMetalFinalizedCommands;
	Finalize(*FinalizedPayloads);

	FDynamicRHI::FRHISubmitCommandListsArgs Args;
	Args.CommandLists.Add(FinalizedPayloads);
	FMetalDynamicRHI::Get().RHISubmitCommandLists(MoveTemp(Args));

	if (SyncPoint)
	{
		SyncPoint->Wait();
	}

	if (SubmissionEvent && !SubmissionEvent->IsComplete())
	{
		SCOPED_NAMED_EVENT_TEXT("Submission_Wait", FColor::Turquoise);
		SubmissionEvent->Wait();
	}
}

FMetalRHIUploadContext::FMetalRHIUploadContext(FMetalDevice& Device)
{
	UploadContext = CreateMetalRHICommandContext(Device);
	UploadContext->ResetContext();
}

FMetalRHIUploadContext::~FMetalRHIUploadContext()
{
	delete UploadContext;
}

void FMetalRHIUploadContext::Finalize(TArray<FMetalPayload*>& OutPayloads)
{
	for(auto& Function : UploadFunctions)
	{
		Function(UploadContext);
	}
	
	UploadContext->Finalize(OutPayloads);
	
	UploadFunctions.Reset();
	UploadContext->ResetContext();
}

FMetalContextArray::FMetalContextArray(FRHIContextArray const& Contexts)
	: TRHIPipelineArray(InPlace, nullptr)
{
	for (ERHIPipeline Pipeline : MakeFlagsRange(ERHIPipeline::All))
	{
		IRHIComputeContext* Context = Contexts[Pipeline];

		switch (Pipeline)
		{
		default:
			checkNoEntry();
			break;

		case ERHIPipeline::Graphics:
			(*this)[Pipeline] = Context ? static_cast<FMetalRHICommandContext*>(&Context->GetLowestLevelContext()) : nullptr;
			break;

		case ERHIPipeline::AsyncCompute:
			(*this)[Pipeline] = Context ? static_cast<FMetalRHICommandContext*>(&Context->GetLowestLevelContext()) : nullptr;
			break;
		}
	}
}

#define METAL_INSTANTIATE_CONTEXT_LIFECYCLE(TEnc) \
	template void TMetalRHICommandContext<TEnc>::ResetContext(); \
	template void TMetalRHICommandContext<TEnc>::SetupParallelContext(const FRHIParallelRenderPassInfo*); \
	template void TMetalRHICommandContext<TEnc>::BeginComputeEncoder(); \
	template void TMetalRHICommandContext<TEnc>::EndComputeEncoder(); \
	template void TMetalRHICommandContext<TEnc>::BeginBlitEncoder(); \
	template void TMetalRHICommandContext<TEnc>::EndBlitEncoder(); \
	template void TMetalRHICommandContext<TEnc>::PushDescriptorUpdates(); \
	template void TMetalRHICommandContext<TEnc>::RHIBeginParallelRenderPass(TSharedPtr<FRHIParallelRenderPassInfo>, const TCHAR*); \
	template void TMetalRHICommandContext<TEnc>::RHIEndParallelRenderPass(); \
	template void TMetalRHICommandContext<TEnc>::RHIBeginRenderPass(const FRHIRenderPassInfo&, const TCHAR*); \
	template void TMetalRHICommandContext<TEnc>::RHIEndRenderPass(); \
	template void TMetalRHICommandContext<TEnc>::ResolveTexture(UE::RHICore::FResolveTextureInfo); \
	template void TMetalRHICommandContext<TEnc>::RHINextSubpass(); \
	template void TMetalRHICommandContext<TEnc>::FillBuffer(MTL::Buffer*, NS::Range, uint8); \
	template void TMetalRHICommandContext<TEnc>::CopyFromTextureToBuffer(MTL::Texture*, uint32, uint32, MTL::Origin, MTL::Size, FMetalBufferPtr, uint32, uint32, uint32, MTL::BlitOption); \
	template void TMetalRHICommandContext<TEnc>::CopyFromBufferToTexture(FMetalBufferPtr, uint32, uint32, uint32, MTL::Size, MTL::Texture*, uint32, uint32, MTL::Origin, MTL::BlitOption); \
	template void TMetalRHICommandContext<TEnc>::CopyFromTextureToTexture(MTL::Texture*, uint32, uint32, MTL::Origin, MTL::Size, MTL::Texture*, uint32, uint32, MTL::Origin); \
	template void TMetalRHICommandContext<TEnc>::CopyFromTextureToTexture(MTL::Texture*, MTL::Texture*); \
	template void TMetalRHICommandContext<TEnc>::CopyFromBufferToBuffer(FMetalBufferPtr, NS::UInteger, FMetalBufferPtr, NS::UInteger, NS::UInteger); \
	template void TMetalRHICommandContext<TEnc>::EmitProducerBarrier(MTL::Stages, MTL::Stages, bool); \
	template void TMetalRHICommandContext<TEnc>::EmitConsumerBarrier(MTL::Stages, MTL::Stages, bool); \
	template void TMetalRHICommandContext<TEnc>::SetIntraPassBarrier(MTL::Stages, MTL::Stages, bool); \
	template void TMetalRHICommandContext<TEnc>::Finalize(TArray<FMetalPayload*>&); \
	template void TMetalRHICommandContext<TEnc>::StartCommandBuffer(); \
	template void TMetalRHICommandContext<TEnc>::EndCommandBuffer();

METAL_INSTANTIATE_CONTEXT_LIFECYCLE(FMetal3CommandEncoder)
METAL_INSTANTIATE_CONTEXT_LIFECYCLE(FMetal4CommandEncoder)
#undef METAL_INSTANTIATE_CONTEXT_LIFECYCLE
