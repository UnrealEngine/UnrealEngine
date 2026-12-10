// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
Texture2DMipAllocator_Reload.cpp: Implementation of FTextureMipAllocator for reloading a streaming texture
=============================================================================*/

#include "Streaming/Texture2DMipAllocator_Reload.h"
#include "RHICommandList.h"
#include "Texture2DMipMap.h"
#include "RenderUtils.h"
#include "Rendering/StreamableTextureResource.h"
#include "Streaming/TextureMipAllocator.h"

extern TAutoConsoleVariable<int32> CVarFlushRHIThreadOnSTreamingTextureLocks;

FTexture2DMipAllocator_Reload::FTexture2DMipAllocator_Reload(const FStreamableRenderResourceState& InPostInitState, const FStreamableRenderResourceState& InPostStreamState, FTexture2DResource::FMipData&& InPostInitMipData)
	: FTextureMipAllocator(InPostStreamState, ETickState::AllocateMips, ETickThread::Render)
	, PostInitState(InPostInitState)
	, PostInitMipData(MoveTemp(InPostInitMipData))
{
	
}

FTexture2DMipAllocator_Reload::~FTexture2DMipAllocator_Reload()
{
	check(!MipData.Num());
}

bool FTexture2DMipAllocator_Reload::AllocateMips(
	const FTextureUpdateContext& Context, 
	FTextureMipInfoArray& OutMipInfos, 
	const FTextureUpdateSyncOptions& SyncOptions)
{

	check(PendingFirstLODIdx < CurrentFirstLODIdx);

	FRHITexture* Texture2DRHI = Context.Resource ? Context.Resource->GetTexture2DRHI() : nullptr;
	if (!Texture2DRHI)
	{
		return false;
	}

	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	IntermediateTextureRHI = Texture2DRHI;

	if (IntermediateTextureRHI)
	{
		OutMipInfos.AddDefaulted(CurrentFirstLODIdx);

		for (int32 MipIndex = PendingFirstLODIdx; MipIndex < CurrentFirstLODIdx; ++MipIndex)
		{
			const FTexture2DMipMap& OwnerMip = *Context.MipsView[MipIndex];
			FTextureMipInfo& MipInfo = OutMipInfos[MipIndex];

			MipInfo.Format = Context.Resource->GetPixelFormat();
			MipInfo.SizeX = OwnerMip.SizeX;
			MipInfo.SizeY = OwnerMip.SizeY;
			MipInfo.DataSize = CalcTextureMipMapSize(MipInfo.SizeX, MipInfo.SizeY, MipInfo.Format, 0);

			MipInfo.DestData = FMemory::Malloc(MipInfo.DataSize);

			FMipData& PerMipData = MipData.Emplace_GetRef();
			PerMipData.AllocatedData = MipInfo.DestData;
			PerMipData.DataSize = MipInfo.DataSize;
			PerMipData.RowPitch = MipInfo.RowPitch;

		}

		// New mips are ready to be written by the FTextureMipDataProvider implementation.
		AdvanceTo(ETickState::UploadMips, ETickThread::Render);
		return true;
	}
	else
	{
		Cancel(SyncOptions);
		return false;
	}
}

bool FTexture2DMipAllocator_Reload::UploadMips(const FTextureUpdateContext& Context, const FTextureUpdateSyncOptions& SyncOptions)
{
	if (!IntermediateTextureRHI)
	{
		return false;
	}

	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();

	// Apply the post init state at the same time we apply the streaming mips
	PostInitMipData.ApplyPostInitState(RHICmdList, PostInitState, IntermediateTextureRHI);

	const bool bFlushRHIThread = CVarFlushRHIThreadOnSTreamingTextureLocks.GetValueOnAnyThread() > 0;

	for (int32 MipIndex = PendingFirstLODIdx; MipIndex < CurrentFirstLODIdx; ++MipIndex)
	{
		int32 LockIndex = MipIndex - PendingFirstLODIdx;
		FMipData& PerMipData = MipData[LockIndex];

		// RowPitch is ignored because the mip provider is expected to handle any pitch requirements.
		void* DestData = RHICmdList.LockTexture2D(IntermediateTextureRHI, LockIndex, RLM_WriteOnly, PerMipData.RowPitch, false, bFlushRHIThread);
		FMemory::Memcpy(DestData, PerMipData.AllocatedData, PerMipData.DataSize);
		RHICmdList.UnlockTexture2D(IntermediateTextureRHI, LockIndex, false, bFlushRHIThread);
	}

	FreeAllocatedMips();

	AdvanceTo(ETickState::Done, ETickThread::None);
	return true;
}

void FTexture2DMipAllocator_Reload::Cancel(const FTextureUpdateSyncOptions& SyncOptions)
{
	// Clean up allocations
	FreeAllocatedMips();
}

FTextureMipAllocator::ETickThread FTexture2DMipAllocator_Reload::GetCancelThread() const
{
	return ETickThread::None;
}

void FTexture2DMipAllocator_Reload::FreeAllocatedMips()
{
	for (FMipData& PerMipData : MipData)
	{
		FMemory::Free(PerMipData.AllocatedData);
		PerMipData.AllocatedData = nullptr;
	}
	MipData.Reset();
}
