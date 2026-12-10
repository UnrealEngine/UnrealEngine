// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
Texture2DMipAllocator_Reload.h: Implementation of FTextureMipAllocator for reloading a streaming texture
=============================================================================*/
#pragma once

#include "CoreMinimal.h"
#include "Streaming/TextureMipAllocator.h"
#include "Engine/Texture2D.h"
#include "Rendering/Texture2DResource.h"

class UTexture2D;

/**
* FTexture2DMipAllocator_Reload implements FTextureMipAllocator but will not create a new texture
* This is used for purposes of reloading streaming data, but should never get used for re-allocating texture mips.
*/
class FTexture2DMipAllocator_Reload : public FTextureMipAllocator
{
public:

	FTexture2DMipAllocator_Reload(const FStreamableRenderResourceState& InPostInitState, const FStreamableRenderResourceState& InPostStreamState, FTexture2DResource::FMipData&& InPostInitMipData);
	FTexture2DMipAllocator_Reload(const FTexture2DMipAllocator_Reload&) = delete;
	FTexture2DMipAllocator_Reload(const FTexture2DMipAllocator_Reload&&) = delete;
	~FTexture2DMipAllocator_Reload();


	// ********************************************************
	// ********* FTextureMipAllocator implementation **********
	// ********************************************************

	bool AllocateMips(const FTextureUpdateContext& Context, FTextureMipInfoArray& OutMipInfos, const FTextureUpdateSyncOptions& SyncOptions) final override;
	bool UploadMips(const FTextureUpdateContext& Context, const FTextureUpdateSyncOptions& SyncOptions) final override;
	void Cancel(const FTextureUpdateSyncOptions& SyncOptions) final override;
	ETickThread GetCancelThread() const final override;

protected:
	void FreeAllocatedMips();

	struct FMipData
	{
		void* AllocatedData = nullptr;
		uint64 DataSize = 0;
		uint32 RowPitch = 0;
	};
	TArray<FMipData, TInlineAllocator<MAX_TEXTURE_MIP_COUNT>> MipData;

	FStreamableRenderResourceState PostInitState;
	FTexture2DResource::FMipData PostInitMipData;
};

