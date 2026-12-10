// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/*=============================================================================
	Texture2DResource.h: Declaration of FTexture2DResource used by streamable UTexture2D.
=============================================================================*/

#include "CoreMinimal.h"
#include "RHIResources.h"
#include "Rendering/StreamableTextureResource.h"

class UTexture2D;

/**
 * FTextureResource implementation for streamable 2D textures.
 */
class FTexture2DResource : public FStreamableTextureResource
{
public:
	/**
	 * Minimal initialization constructor.
	 *
	 * @param InOwner			UTexture2D which this FTexture2DResource represents.
	 * @param InPostInitState	The renderthread coherent state the resource will have once InitRHI() will be called.		
 	 */
	FTexture2DResource(UTexture2D* InOwner, const FStreamableRenderResourceState& InPostInitState);

	/**
	 * Destructor, freeing MipData in the case of resource being destroyed without ever 
	 * having been initialized by the rendering thread via InitRHI.
	 */
	virtual ~FTexture2DResource();

	// Dynamic cast methods.
	virtual FTexture2DResource* GetTexture2DResource() override { return this; }
	// Dynamic cast methods (const).
	virtual const FTexture2DResource* GetTexture2DResource() const override { return this; }

	/** Set the value of Filter, AddressU, AddressV, AddressW and MipBias from FStreamableTextureResource on the gamethread. */
	void CacheSamplerStateInitializer(const UTexture2D* InOwner);

	/** Returns the platform mip size for the given mip count. */
	virtual uint64 GetPlatformMipsSize(uint32 NumMips) const override;

	// Supplies a mip's source data to the RHI during creation.
	// ResourceMipOffset is the resource mip that the descriptor's mip 0 maps to: the requested first LOD normally, 0 for a partially resident texture.
	FRHITextureDataProvider::FSubresourceData GetTextureData(FRHITextureSubresourceIndex Subresource, int32 ResourceMipOffset);

	// Frees a mip once the RHI has consumed it, so creation doesn't hold the whole chain live.
	void DiscardTextureData(FRHITextureSubresourceIndex Subresource, int32 ResourceMipOffset);

	virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
	virtual bool IsProxy() const override { return ProxiedResource != nullptr; }
	
	// returns mip size in bytes; fills OutPitch
	static uint32 CalculateTightPackedMipSize(int32 SizeX,int32 SizeY,EPixelFormat PixelFormat,uint32 & OutPitch);

	// warn if "Pitch" is not compatible with tight-packed requirement
	static void WarnRequiresTightPackedMip(int32 SizeX,int32 SizeY,EPixelFormat PixelFormat,uint32 Pitch);

private:

	/**
	 * Make this Texture2DResource Proxy another one.
	 *
	 * @param InOwner             UTexture2D which this FTexture2DResource represents.
	 * @param InProxiedResource   The resource to proxy.
	 */
	FTexture2DResource(UTexture2D* InOwner, const FTexture2DResource* InProxiedResource);

	virtual void CreateTexture(FRHICommandListBase& RHICmdList) final override;
#if PLATFORM_SUPPORTS_VIRTUAL_TEXTURES
	virtual void CreatePartiallyResidentTexture(FRHICommandListBase& RHICmdList) final override;
#endif

	struct FMipData
	{
		FMipData();
		FMipData(const FMipData&) = delete;
		FMipData(FMipData&&);
		FMipData& operator=(const FMipData&) = delete;
		FMipData& operator=(FMipData&&) = delete;
		~FMipData();

		void AcquireMipData(UTexture2D* InOwner, FTexture2DResource* InResource, const FStreamableRenderResourceState& InState);
		void ReleaseMipData();
		void FreeMip(int32 MipIndex);

		/**
		* Uses the post init state to write lock and write each mip with the mip data stored by this struct.
		* @param RHICmdList			RHI command list to queue commands
		* @param InPostInitState	The post init state that the texture is expected have applied
		* @param InTextureRHI		The texture to write data to
		*/
		void ApplyPostInitState(FRHICommandListBase& RHICmdList, const FStreamableRenderResourceState& InPostInitState, const FTextureRHIRef& InTextureRHI);

		/**
		* Writes the data for a single mip-level into a destination buffer.
		* @param MipIndex	The index of the mip-level to read.
		* @param Dest		The address of the destination buffer to receive the mip-level's data.
		* @param DestPitch	Number of bytes per row
		*/
		void GetData(uint32 MipIndex, void* Dest, uint32 DestPitch, uint64 DestSize);

		struct FMipSizeInfo
		{
			uint16 SizeX = 0;
			uint16 SizeY = 0;
			int64 DataSize = 0;
		};
		TArray<void*, TInlineAllocator<MAX_TEXTURE_MIP_COUNT> > Data;
		TArray<FMipSizeInfo, TInlineAllocator<MAX_TEXTURE_MIP_COUNT> > MipSizeInfo;
		EPixelFormat PixelFormat = PF_Unknown;
		FName TextureName;
	};

	/** Texture streaming command classes that need to be friends in order to call Update/FinalizeMipCount.	*/
	friend class UTexture2D;
	friend class FTexture2DUpdate;
	friend class FTexture2DMipAllocator_Virtual;
	friend class FTexture2DMipAllocator_Reload;

	/** Another resource being proxied by this one. */
	const FTexture2DResource* const ProxiedResource = nullptr;

	/** Local copy/ cache of mip data between creation and first call to InitRHI.							*/
	FMipData InitRHIMipData;
};
