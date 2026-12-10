// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalUAV.cpp: Metal RHI UAV and SRV implementation.
=============================================================================*/

#include "MetalRHIPrivate.h"
#include "Apple/ScopeAutoreleasePool.h"
#include "MetalDynamicRHI.h"
#include "MetalRHIContext.h"
#include "MetalRHIStagingBuffer.h"
#include "MetalCommandBuffer.h"
#include "RenderUtils.h"
#include "ClearReplacementShaders.h"
#include "MetalTransitionData.h"
#include "MetalBindlessDescriptors.h"
#include "MetalViewUtils.h"

static int32 GMetalUseEventForGPUFence = 1;
static FAutoConsoleVariableRef CVarMetalUseEventForGPUFence(
	TEXT("rhi.Metal.UseEventForGPUFence"),
	GMetalUseEventForGPUFence,
	TEXT("When enabled use an Event to signal GPUFence completion to save splitting command buffers default: on"));


void FMetalViewableResource::UpdateLinkedViews(FMetalRHICommandContext* Context)
{
	for (FMetalResourceViewBase* View = LinkedViews; View; View = View->Next())
	{
		View->UpdateView(Context, false);
	}
}


FMetalResourceViewBase::~FMetalResourceViewBase()
{
	Invalidate();
	Unlink();
}

void FMetalResourceViewBase::Invalidate()
{
	if (bOwnsResource)
	{
		// @todo - SRV/UAV refactor - is releasing objects like this safe / correct?
		switch (GetMetalType())
		{
		case EMetalType::TextureView:
			FMetalDynamicRHI::Get().DeferredDelete(Storage.Get<MTLTexturePtr>());
			break;

		case EMetalType::BufferView:
			FMetalDynamicRHI::Get().DeferredDelete(Storage.Get<FBufferView>().Buffer);
			break;
                
        case EMetalType::TextureBufferBacked:
            FTextureBufferBacked & View = Storage.Get<FTextureBufferBacked>();
			// If it is a buffer we don't own the resource
			if (View.bIsBuffer)
			{
				FMetalDynamicRHI::Get().DeferredDelete(View.Texture);
			}
			else
			{
				FMetalDynamicRHI::Get().DeferredDelete(View.Buffer);
				FMetalDynamicRHI::Get().DeferredDelete(View.Texture);
			}
            break;
		}
	}

	Storage.Emplace<FEmptyVariantState>();
	bOwnsResource = true;
}

void FMetalResourceViewBase::SetViewData(FViewData&& InData)
{
	check(GetMetalType() == EMetalType::Null);
	Storage = MoveTemp(InData.Storage);
	bOwnsResource = InData.bOwnsResource;
}

FMetalShaderResourceView::FMetalShaderResourceView(FMetalDevice& InDevice, FRHICommandListBase& RHICmdList, FRHIViewableResource* InResource, FRHIViewDesc const& InViewDesc)
	: FRHIShaderResourceView(InResource, InViewDesc),
	  FMetalResourceViewBase(InDevice)
{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	if (IsMetalBindlessEnabled())
	{
		FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
		check(BindlessDescriptorManager);
	
		BindlessHandle = BindlessDescriptorManager->AllocateDescriptor(ERHIDescriptorType::TextureSRV);
	}
	
	SurfaceOverride = nullptr;
#endif

	RHICmdList.EnqueueLambda([this](FRHICommandListBase& InCmdList)
	{
		LinkHead(GetBaseResource()->LinkedViews);
		FMetalRHICommandContext& Context = FMetalRHICommandContext::Get(InCmdList);
		UpdateView(&Context, true);
	});
	
	RHICmdList.RHIThreadFence(true);
}

FMetalShaderResourceView::~FMetalShaderResourceView()
{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	// Leave the surface's LinkedViews list before dropping our reference to it.
	Unlink();
	SurfaceOverride = nullptr;

	if (IsMetalBindlessEnabled())
	{
		FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
		check(BindlessDescriptorManager);

		BindlessDescriptorManager->FreeDescriptor(BindlessHandle);
	}
#endif
}

FMetalViewableResource* FMetalShaderResourceView::GetBaseResource() const
{
	return IsBuffer()
		? static_cast<FMetalViewableResource*>(ResourceCast(GetBuffer()))
		: static_cast<FMetalViewableResource*>(ResourceCast(GetTexture()));
}

void FMetalShaderResourceView::UpdateView(FMetalRHICommandContext* Context, const bool bConstructing)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	Invalidate();
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	FMetalSurface* SurfaceOverrideTexture = SurfaceOverride.GetReference();
#else
	FMetalSurface* SurfaceOverrideTexture = nullptr;
#endif

	SetViewData(UE::MetalViewUtils::TranslateSRV(Device, GetResource(), ViewDesc, SurfaceOverrideTexture));

	// Null views (e.g. zero sized buffers) have no descriptor.
	if (GetMetalType() == EMetalType::Null)
	{
		return;
	}

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	if (IsMetalBindlessEnabled())
	{
		FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
		check(BindlessDescriptorManager);

		BindlessDescriptorManager->UpdateDescriptor(Context, BindlessHandle, this, bConstructing ? EMetalDescriptorUpdateType::Immediate : EMetalDescriptorUpdateType::GPU);
	}
#endif
}

FMetalUnorderedAccessView::FMetalUnorderedAccessView(FMetalDevice& InDevice, FRHICommandListBase& RHICmdList,
													FRHIViewableResource* InResource, FRHIViewDesc const& InViewDesc)
	: FRHIUnorderedAccessView(InResource, InViewDesc)
	, FMetalResourceViewBase(InDevice)
{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	if (IsMetalBindlessEnabled())
	{
		FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
		check(BindlessDescriptorManager);

		BindlessHandle = BindlessDescriptorManager->AllocateDescriptor(ERHIDescriptorType::TextureUAV);
	}
#endif

	RHICmdList.EnqueueLambda([this](FRHICommandListBase& InRHICmdList)
	{
		LinkHead(GetBaseResource()->LinkedViews);
		
		FMetalRHICommandContext& Context = FMetalRHICommandContext::Get(InRHICmdList);
		UpdateView(&Context, true);
	});
	
	if (RHICmdList.IsTopOfPipe())
	{
		RHICmdList.RHIThreadFence(true);
	}
}

FMetalUnorderedAccessView::~FMetalUnorderedAccessView()
{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	if(IsMetalBindlessEnabled())
	{
		FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
		check(BindlessDescriptorManager);

		BindlessDescriptorManager->FreeDescriptor(BindlessHandle);
	}
#endif
}

FMetalViewableResource* FMetalUnorderedAccessView::GetBaseResource() const
{
	return IsBuffer()
		? static_cast<FMetalViewableResource*>(ResourceCast(GetBuffer()))
		: static_cast<FMetalViewableResource*>(ResourceCast(GetTexture()));
}

void FMetalUnorderedAccessView::UpdateView(FMetalRHICommandContext* Context, const bool bConstructing)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	Invalidate();
	SetViewData(UE::MetalViewUtils::TranslateUAV(Device, GetResource(), ViewDesc));

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	if(IsMetalBindlessEnabled())
	{
		FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
		check(BindlessDescriptorManager);
		
		BindlessDescriptorManager->UpdateDescriptor(Context, BindlessHandle, this, bConstructing ? EMetalDescriptorUpdateType::Immediate : EMetalDescriptorUpdateType::GPU);
	}
#endif
}

FShaderResourceViewRHIRef FMetalDynamicRHI::RHICreateShaderResourceView(FRHICommandListBase& RHICmdList, FRHIViewableResource* Resource, FRHIViewDesc const& ViewDesc)
{
    return new FMetalShaderResourceView(*Device, RHICmdList, Resource, ViewDesc);
}

FUnorderedAccessViewRHIRef FMetalDynamicRHI::RHICreateUnorderedAccessView(FRHICommandListBase& RHICmdList, FRHIViewableResource* Resource, FRHIViewDesc const& ViewDesc)
{
    return new FMetalUnorderedAccessView(*Device, RHICmdList, Resource, ViewDesc);
}

#if UE_METAL_RHI_SUPPORT_CLEAR_UAV_WITH_BLIT_ENCODER
void FMetalUnorderedAccessView::ClearUAVWithBlitEncoder(TRHICommandList_RecursiveHazardous<FMetalRHICommandContext>& RHICmdList,
														uint32 Pattern)
{
	RHICmdList.RunOnContext([this, Pattern](FMetalRHICommandContext& Context)
	{
        MTL_SCOPED_AUTORELEASE_POOL;

		FMetalRHIBuffer* SourceBuffer = ResourceCast(GetBuffer());
        auto const &Info = ViewDesc.Buffer.UAV.GetViewInfo(SourceBuffer);
		FMetalBufferPtr Buffer = SourceBuffer->GetCurrentBuffer();
		uint32 Size = Info.SizeInBytes;
		uint32 AlignedSize = Align(Size, BufferOffsetAlignment);

		// The clear runs as blit-stage work but UAV transitions only gate dispatch stages, so order it ourselves (no-op
		// on Metal 3). A reserved buffer's barriers need ResourceAlias visibility.
		const bool bReservedBuffer = SourceBuffer->IsReservedBuffer();
		if (bReservedBuffer)
		{
			Context.EmitConsumerBarrier(MTL::StageAll, MTL::StageBlit, /*bResourceAlias=*/true);
		}
		Context.SetIntraPassBarrier(MTL::StageDispatch | MTL::StageBlit, MTL::StageBlit, bReservedBuffer);

		const uint8 PatternByte = uint8(Pattern & 0xFF);
		if (Pattern == PatternByte * 0x01010101u)
		{
			// Uniform byte pattern (the common case, incl. clear-to-zero): native fillBuffer avoids
			// the CPU-staged temp buffer and copy below.
			Context.FillBuffer(Buffer->GetMTLBuffer(), NS::Range(Buffer->GetOffset() + Info.OffsetInBytes, Size), PatternByte);
		}
		else
		{
			FMetalBufferPtr Temp = Device.GetTransferAllocator()->Allocate(AlignedSize);

			uint32* ContentBytes = (uint32*)Temp->Contents();
			for (uint32 Element = 0; Element < (AlignedSize >> 2); ++Element)
			{
				ContentBytes[Element] = Pattern;
			}

			Context.CopyFromBufferToBuffer(Temp, 0, Buffer, Info.OffsetInBytes, Size);
		}
		// UAV transitions don't name the blit stage, so order later same-encoder consumers here.
		Context.SetIntraPassBarrier(MTL::StageBlit, MTL::StageDispatch | MTL::StageBlit, bReservedBuffer);
		if (bReservedBuffer)
		{
			Context.EmitProducerBarrier(MTL::StageBlit, MTL::StageAll, /*bResourceAlias=*/true);
		}
	});
}
#endif // UE_METAL_RHI_SUPPORT_CLEAR_UAV_WITH_BLIT_ENCODER

void FMetalRHICommandContext::RHIClearUAVFloat(FRHIUnorderedAccessView* UnorderedAccessViewRHI, const FVector4f& Values)
{
	TRHICommandList_RecursiveHazardous<FMetalRHICommandContext> RHICmdList(this);
	ResourceCast(UnorderedAccessViewRHI)->ClearUAV(RHICmdList, &Values, true);
}

void FMetalRHICommandContext::RHIClearUAVUint(FRHIUnorderedAccessView* UnorderedAccessViewRHI, const FUintVector4& Values)
{
	TRHICommandList_RecursiveHazardous<FMetalRHICommandContext> RHICmdList(this);
	ResourceCast(UnorderedAccessViewRHI)->ClearUAV(RHICmdList, &Values, false);
}

void FMetalUnorderedAccessView::ClearUAV(TRHICommandList_RecursiveHazardous<FMetalRHICommandContext>& RHICmdList, const void* ClearValue, bool bFloat)
{
    MTL_SCOPED_AUTORELEASE_POOL;
    auto GetValueType = [&](EPixelFormat InFormat)
    {
        if (bFloat)
		{
			return EClearReplacementValueType::Float;
		}

        // The Metal validation layer will complain about resources with a
        // signed format bound against an unsigned data format type as the
        // shader parameter.
        switch (InFormat)
        {
        case PF_R32_SINT:
        case PF_R16_SINT:
        case PF_R16G16B16A16_SINT:
            return EClearReplacementValueType::Int32;
        }

        return EClearReplacementValueType::Uint32;
    };

    if (IsBuffer())
    {
        FMetalRHIBuffer* Buffer = ResourceCast(GetBuffer());
        auto const Info = ViewDesc.Buffer.UAV.GetViewInfo(Buffer);

        switch (Info.BufferType)
        {
#if UE_METAL_RHI_SUPPORT_CLEAR_UAV_WITH_BLIT_ENCODER
        case FRHIViewDesc::EBufferType::Raw:
            ClearUAVWithBlitEncoder(RHICmdList, *(const uint32*)ClearValue);
            break;

        case FRHIViewDesc::EBufferType::Structured:
            ClearUAVWithBlitEncoder(RHICmdList, *(const uint32*)ClearValue);
            break;
#endif // UE_METAL_RHI_SUPPORT_CLEAR_UAV_WITH_BLIT_ENCODER

        default:
            ClearUAVShader_T<EClearReplacementResourceType::Buffer, 4, false>(RHICmdList, this, Info.NumElements, 1, 1, ClearValue, GetValueType(Info.Format));
            break;
        }
    }
    else
    {
        FMetalSurface* Texture = ResourceCast(GetTexture());
        auto const Info = ViewDesc.Texture.UAV.GetViewInfo(Texture);

        FIntVector SizeXYZ = Texture->GetMipDimensions(Info.MipLevel);

        switch (Texture->GetDesc().Dimension)
        {
        case ETextureDimension::Texture2D:
            ClearUAVShader_T<EClearReplacementResourceType::Texture2D, 4, false>(RHICmdList, this, SizeXYZ.X, SizeXYZ.Y, SizeXYZ.Z, ClearValue, GetValueType(Info.Format));
            break;

        case ETextureDimension::Texture2DArray:
            ClearUAVShader_T<EClearReplacementResourceType::Texture2DArray, 4, false>(RHICmdList, this, SizeXYZ.X, SizeXYZ.Y, Info.ArrayRange.Num, ClearValue, GetValueType(Info.Format));
            break;

        case ETextureDimension::TextureCube:
        case ETextureDimension::TextureCubeArray:
            ClearUAVShader_T<EClearReplacementResourceType::Texture2DArray, 4, false>(RHICmdList, this, SizeXYZ.X, SizeXYZ.Y, Info.ArrayRange.Num * 6, ClearValue, GetValueType(Info.Format));
            break;

        case ETextureDimension::Texture3D:
            ClearUAVShader_T<EClearReplacementResourceType::Texture3D, 4, false>(RHICmdList, this, SizeXYZ.X, SizeXYZ.Y, SizeXYZ.Z, ClearValue, GetValueType(Info.Format));
            break;

        default:
            checkNoEntry();
            break;
        }
    }
}

void FMetalRHICommandContext::RHICopyToStagingBuffer(FRHIBuffer* SourceBufferRHI, FRHIStagingBuffer* DestinationStagingBufferRHI, uint32 Offset, uint32 NumBytes)
{
    MTL_SCOPED_AUTORELEASE_POOL;
    
    check(DestinationStagingBufferRHI);

    FMetalRHIStagingBuffer* MetalStagingBuffer = ResourceCast(DestinationStagingBufferRHI);
    ensureMsgf(!MetalStagingBuffer->bIsLocked, TEXT("Attempting to Copy to a locked staging buffer. This may have undefined behavior"));
    FMetalRHIBuffer* SourceBuffer = ResourceCast(SourceBufferRHI);
    FMetalBufferPtr& ReadbackBuffer = MetalStagingBuffer->ShadowBuffer;

    // Need a shadow buffer for this read. If it hasn't been allocated in our FStagingBuffer or if
    // it's not big enough to hold our readback we need to allocate.
    if (!ReadbackBuffer || ReadbackBuffer->GetLength() < NumBytes)
    {
        if (ReadbackBuffer)
        {
			FMetalDynamicRHI::Get().DeferredDelete(ReadbackBuffer);
        }
        FMetalPooledBufferArgs ArgsCPU(&Device, NumBytes, BUF_Dynamic, MTL::StorageModeShared);
        ReadbackBuffer = Device.CreatePooledBuffer(ArgsCPU);
    }

    // Inline copy from the actual buffer to the shadow
    CopyFromBufferToBuffer(SourceBuffer->GetCurrentBuffer(), Offset, ReadbackBuffer, 0, NumBytes);
}

FMetalGPUFence::FMetalGPUFence(FMetalDevice& InDevice, FName InName)
	: FRHIGPUFence(InName),
	  Device(&InDevice)
{
	if(GMetalUseEventForGPUFence)
	{
		SharedEvent = Device->CreateSharedEvent();
	}
}

FMetalGPUFence::~FMetalGPUFence()
{
	if(GMetalUseEventForGPUFence)
	{
		FMetalDynamicRHI::Get().DeferredDelete([Event=SharedEvent]{});
	}
}

void FMetalGPUFence::Clear()
{
	SyncPoint = nullptr;

	if(GMetalUseEventForGPUFence)
	{
		FMetalDynamicRHI::Get().DeferredDelete([Event=SharedEvent]{});
		SharedEvent = Device->CreateSharedEvent();
	}
}

bool FMetalGPUFence::Poll() const
{
	bool bHasAnySyncPoint = false;
	
	if (SyncPoint && SyncPoint->IsComplete())
	{
		return true;
	}
	
	if (SharedEvent && SharedEvent->signaledValue() > 0)
	{
		return true;
	}
		
	return false;
}

void FMetalGPUFence::Wait(FRHICommandListImmediate& RHICmdList, FRHIGPUMask GPUMask) const
{
	if(!Poll())
	{
		bool bSuccess = false;
		if (SharedEvent)
		{
			static const uint64_t FENCE_EVENT_WAIT_TIMEOUT = 1000000;
			bSuccess = SharedEvent->waitUntilSignaledValue(1, FENCE_EVENT_WAIT_TIMEOUT);
		}
		if(!bSuccess && SyncPoint)
		{
			SyncPoint->Wait();
		}
	}	
}

void FMetalDynamicRHI::RHIWriteGPUFence_TopOfPipe(FRHICommandListBase& RHICmdList, FRHIGPUFence* FenceRHI)
{
	FMetalGPUFence* Fence = ResourceCast(FenceRHI);
	check(Fence);

	checkf(Fence->SyncPoint == nullptr, TEXT("The fence for the current GPU node has already been issued."));
	
	if(!Fence->SharedEvent)
	{
		Fence->SyncPoint = FMetalSyncPoint::Create(EMetalSyncPointType::GPUAndCPU);
	}

	Fence->NumPendingWriteCommands.Increment();
	RHICmdList.EnqueueLambda([Fence, SyncPoint = Fence->SyncPoint](FRHICommandListBase& CmdList)
	{
		FMetalRHICommandContext& Context = FMetalRHICommandContext::Get(CmdList);
		
		if(Fence->SharedEvent)
		{
			Context.SignalSharedEvent(Fence->SharedEvent, 1);
		}
		else
		{
			Context.SignalSyncPoint(SyncPoint);
		}
		
		Fence->NumPendingWriteCommands.Decrement();
	});
}

void FMetalRHICommandContext::RHIWriteGPUFence(FRHIGPUFence* FenceRHI)
{
	checkNoEntry(); // Should never be called
}

FGPUFenceRHIRef FMetalDynamicRHI::RHICreateGPUFence(const FName &Name)
{
    MTL_SCOPED_AUTORELEASE_POOL;
	return new FMetalGPUFence(*Device, Name);
}
