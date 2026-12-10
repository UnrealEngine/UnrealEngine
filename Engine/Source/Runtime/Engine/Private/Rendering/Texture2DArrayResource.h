// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/*=============================================================================
	Texture2DArrayResource.h: Declaration of FTexture2DArrayResource used by streamable UTexture2DArray.
=============================================================================*/

#include "CoreMinimal.h"
#include "Rendering/StreamableTextureResource.h"
#include "Containers/ResourceArray.h"
#include "Memory/SharedBuffer.h"

class UTexture2DArray;

/** Represents a 2D Texture Array to the renderer. */
class FTexture2DArrayResource : public FStreamableTextureResource
{
public:

	FTexture2DArrayResource(UTexture2DArray* InOwner, const FStreamableRenderResourceState& InState);

	/**
	 * Make this Texture2DArrayResource Proxy another one.
	 *
	 * @param InOwner             UTexture2DArray which this FTexture2DArrayResource represents.
	 * @param InProxiedResource   The resource to proxy.
	 */
	FTexture2DArrayResource(UTexture2DArray* InOwner, const FTexture2DArrayResource* InProxiedResource);

	// Dynamic cast methods.
	virtual FTexture2DArrayResource* GetTexture2DArrayResource() override { return this; }
	// Dynamic cast methods (const).
	virtual const FTexture2DArrayResource* GetTexture2DArrayResource() const override { return this; }

	virtual uint64 GetPlatformMipsSize(uint32 NumMips) const override;

	virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
	virtual bool IsProxy() const override { return ProxiedResource != nullptr; }

protected:

	void CreateTexture(FRHICommandListBase& RHICmdList) final override;

	// Supplies a mip/array-slice's source data to the RHI during creation.
	FRHITextureDataProvider::FSubresourceData GetTextureData(FRHITextureSubresourceIndex Subresource) const;

	// Frees a mip once the RHI has consumed it.
	// Every array slice reads the same mip buffer, so this only reclaims once the last slice has been served.
	void DiscardTextureData(FRHITextureSubresourceIndex Subresource);

	/** Another resource being proxied by this one. */
	const FTexture2DArrayResource* const ProxiedResource = nullptr;

	// Each mip has all array slices. This will be [State.NumRequestedLODs] long, less any packed mips.
	TArray<FUniqueBuffer, TInlineAllocator<MAX_TEXTURE_MIP_COUNT>> AllMipsData;
};
