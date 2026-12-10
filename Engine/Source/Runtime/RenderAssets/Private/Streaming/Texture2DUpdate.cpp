// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
Texture2DUpdate.cpp: Helpers to stream in and out mips.
=============================================================================*/

#include "Streaming/Texture2DUpdate.h"
#include "Texture2DMipMap.h"
#include "RHICommandList.h"
#include "Containers/ResourceArray.h"
#include "Rendering/Texture2DResource.h"
#include "Streaming/RenderAssetUpdate.inl"

// Instantiate TRenderAssetUpdate for FTexture2DUpdateContext
template class TRenderAssetUpdate<FTexture2DUpdateContext>;

#if STATS
volatile int64 GPending2DUpdateCount = 0;
#endif

static TAutoConsoleVariable<int32> CVarStreamingTextureIoDispatcherPriority(
	TEXT("r.Streaming.Texture.IoDispatcherPriority"),
	IoDispatcherPriority_Low,
	TEXT("Raw I/O dispatcher priority used for non-prioritized texture mip streaming reads (offscreen / low importance).\n")
	TEXT("This integer is passed straight to the I/O dispatcher (see EIoDispatcherPriority): higher orders ahead of lower.\n")
	TEXT("Default matches the legacy AIOP_Low behavior (INT32_MIN/2)."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarStreamingTexturePrioritizedIoDispatcherPriority(
	TEXT("r.Streaming.Texture.PrioritizedIoDispatcherPriority"),
	IoDispatcherPriority_Medium - 1,
	TEXT("Raw I/O dispatcher priority used for prioritized texture mip streaming reads (visible / force-loaded / missing too many mips).\n")
	TEXT("This integer is passed straight to the I/O dispatcher (see EIoDispatcherPriority): higher orders ahead of lower.\n")
	TEXT("Default matches the legacy AIOP_BelowNormal behavior (IoDispatcherPriority_Medium - 1)."),
	ECVF_Default);

int32 GetTextureStreamingIoDispatcherPriority(bool bPrioritizedIORequest)
{
	return (bPrioritizedIORequest ? CVarStreamingTexturePrioritizedIoDispatcherPriority : CVarStreamingTextureIoDispatcherPriority).GetValueOnAnyThread();
}

FTexture2DUpdateContext::FTexture2DUpdateContext(const UTexture2D* InTexture, EThreadType InCurrentThread)
	: Texture(InTexture)
	, CurrentThread(InCurrentThread)
{
	if (InTexture)
	{
		checkSlow(InCurrentThread != FTexture2DUpdate::TT_Render || IsInRenderingThread());
		Resource = Texture->GetResource() ? const_cast<UTexture2D*>(Texture)->GetResource()->GetTexture2DResource() : nullptr;
		if (Resource)
		{
			MipsView = Resource->GetPlatformMipsView();
		}
	}
}

FTexture2DUpdateContext::FTexture2DUpdateContext(const UStreamableRenderAsset* InTexture, EThreadType InCurrentThread)
	: FTexture2DUpdateContext(Cast<UTexture2D>(InTexture), InCurrentThread)
{}

FTexture2DUpdate::FTexture2DUpdate(UTexture2D* InTexture) 
	: TRenderAssetUpdate<FTexture2DUpdateContext>(InTexture)
{
	if (!InTexture || !InTexture->GetResource())
	{
		bIsCancelled = true;
	}

	STAT(FPlatformAtomics::InterlockedIncrement(&GPending2DUpdateCount));
}

FTexture2DUpdate::~FTexture2DUpdate()
{
	ensure(!IntermediateTextureRHI);

	STAT(FPlatformAtomics::InterlockedDecrement(&GPending2DUpdateCount));
}


// ****************************
// ********* Helpers **********
// ****************************

void FTexture2DUpdate::DoAsyncReallocate(FRHICommandListImmediate& RHICmdList, const FContext& Context)
{
	check(Context.CurrentThread == TT_Render);

	if (!IsCancelled() && Context.Texture && Context.Resource)
	{
		const FTexture2DMipMap& RequestedMipMap = *Context.MipsView[PendingFirstLODIdx];

		TaskSynchronization.Set(1);

		ensure(!IntermediateTextureRHI);

		IntermediateTextureRHI = RHICmdList.AsyncReallocateTexture2D(
			Context.Resource->GetTexture2DRHI(),
			ResourceState.NumRequestedLODs,
			RequestedMipMap.SizeX,
			RequestedMipMap.SizeY,
			&TaskSynchronization);
	}
}

#if PLATFORM_SUPPORTS_VIRTUAL_TEXTURES
void FTexture2DUpdate::DoConvertToVirtualWithNewMips(FRHICommandListImmediate& RHICmdList, const FContext& Context)
{
	check(Context.CurrentThread == TT_Render);

	if (!IsCancelled() && Context.Resource)
	{
		// If the texture is not virtual, then make it virtual immediately.
		if (!Context.Resource->IsTextureRHIPartiallyResident())
		{
			const FTexture2DMipMap& MipMap0 = *Context.MipsView[0];

			ensure(!IntermediateTextureRHI);

			// Create a copy of the texture that is a virtual texture.
			const FRHITextureCreateDesc Desc =
				FRHITextureCreateDesc::Create2D(TEXT("FTexture2DUpdate"), MipMap0.SizeX, MipMap0.SizeY, Context.Resource->GetPixelFormat())
				.SetNumMips(ResourceState.MaxNumLODs)
				.SetFlags(Context.Resource->GetCreationFlags() | ETextureCreateFlags::Virtual)
				// Note: intentional set of *pending* index for both InMemory and Visible mip, since this is a new resource, there's no risk of anyone trying to use it before Finalize
				.SetFirstVirtualMipLevel(PendingFirstLODIdx)
				.DetermineInititialState();

			IntermediateTextureRHI = RHICmdList.CreateTexture(Desc);

			UE::RHI::CopySharedMips_AssumeSRVMaskState(
				RHICmdList,
				Context.Resource->GetTexture2DRHI(),
				IntermediateTextureRHI);
		}
		else
		{
			// Otherwise the current texture is already virtual and we can update it directly.
			IntermediateTextureRHI = Context.Resource->GetTexture2DRHI();

			// Update the existing texture to have the number of InMemory mips we will need for this update. Visibility will only be changed when we finalize.
			RHICmdList.VirtualTextureSetFirstMipInMemory(IntermediateTextureRHI, PendingFirstLODIdx);
		}
	}
}

bool FTexture2DUpdate::DoConvertToNonVirtual(FRHICommandListImmediate& RHICmdList, const FContext& Context)
{
	check(Context.CurrentThread == TT_Render);

	// If the texture is virtual, then create a new copy of the texture.
	if (!IsCancelled() && !IntermediateTextureRHI && Context.Texture && Context.Resource)
	{
		if (Context.Resource->IsTextureRHIPartiallyResident())
		{
			const FTexture2DMipMap& PendingFirstMipMap = *Context.MipsView[PendingFirstLODIdx];

			ensure(!IntermediateTextureRHI);

			const FRHITextureCreateDesc Desc =
				FRHITextureCreateDesc::Create2D(TEXT("FTexture2DUpdate"), PendingFirstMipMap.SizeX, PendingFirstMipMap.SizeY, Context.Resource->GetPixelFormat())
				.SetNumMips(ResourceState.NumRequestedLODs)
				.SetFlags(Context.Resource->GetCreationFlags())
				.DetermineInititialState();

			IntermediateTextureRHI = RHICmdList.CreateTexture(Desc);

			UE::RHI::CopySharedMips_AssumeSRVMaskState(
				RHICmdList,
				Context.Resource->GetTexture2DRHI(),
				IntermediateTextureRHI);

			return true;
		}
	}
	return false;
}

void FTexture2DUpdate::DoFinalizeVirtual(FRHICommandListImmediate& RHICmdList, const FContext& Context)
{
	if (IntermediateTextureRHI)
	{
		// We were successful, so make the new mip data visible the next time the texture is used.
		RHICmdList.VirtualTextureSetFirstMipVisible(IntermediateTextureRHI, PendingFirstLODIdx);
	}
}

void FTexture2DUpdate::DoCancelVirtual(FRHICommandListImmediate& RHICmdList, const FContext& Context)
{
	if (IntermediateTextureRHI)
	{
		// When cancelling, make sure we roll back to the mip residency from before we attempted the update.
		RHICmdList.VirtualTextureSetFirstMipInMemory(IntermediateTextureRHI, CurrentFirstLODIdx);
	}
}
#endif // PLATFORM_SUPPORTS_VIRTUAL_TEXTURES

void FTexture2DUpdate::DoFinishUpdate(FRHICommandListImmediate& RHICmdList, const FContext& Context)
{
	check(Context.CurrentThread == TT_Render);

	if (IntermediateTextureRHI && Context.Resource)
	{
		if (!IsCancelled())
		{
			Context.Resource->FinalizeStreaming(RHICmdList, IntermediateTextureRHI);
			MarkAsSuccessfullyFinished();
		}
		IntermediateTextureRHI.SafeRelease();

	}
}
