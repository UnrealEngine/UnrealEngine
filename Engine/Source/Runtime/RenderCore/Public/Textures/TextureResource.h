// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderResource.h"

#define UE_API RENDERCORE_API

class FStreamableTextureResource;
class FTexture2DArrayResource;
class FTexture2DResource;
class FTexture3DResource;
class FVirtualTexture2DResource;

/** 
 * The rendering resource which represents a texture.
 */
class FTextureResource : public FTexture
{
public:

	UE_API FTextureResource();
	UE_API virtual ~FTextureResource();

	/**
	* Returns true if the resource is proxying another one.
	*/
	virtual bool IsProxy() const { return false; }

	// Dynamic cast methods.
	virtual FTexture2DResource* GetTexture2DResource() { return nullptr; }
	virtual FTexture3DResource* GetTexture3DResource() { return nullptr; }
	virtual FTexture2DArrayResource* GetTexture2DArrayResource() { return nullptr; }
	virtual FStreamableTextureResource* GetStreamableTextureResource() { return nullptr; }
	virtual FVirtualTexture2DResource* GetVirtualTexture2DResource() { return nullptr; }
	// Dynamic cast methods (const).
	virtual const FTexture2DResource* GetTexture2DResource() const { return nullptr; }
	virtual const FTexture3DResource* GetTexture3DResource() const { return nullptr; }
	virtual const FTexture2DArrayResource* GetTexture2DArrayResource() const { return nullptr; }
	virtual const FStreamableTextureResource* GetStreamableTextureResource() const { return nullptr; }
	virtual const FVirtualTexture2DResource* GetVirtualTexture2DResource() const { return nullptr; }

	// Current mip count. We use "current" to specify that it is not computed from SizeX() which is the size when fully streamed in.
	UE_API int32 GetCurrentMipCount() const;
	UE_API bool IsTextureRHIPartiallyResident() const;
	UE_API FRHITexture* GetTexture2DRHI() const;
	UE_API FRHITexture* GetTexture3DRHI() const;
	UE_API FRHITexture* GetTexture2DArrayRHI() const;

	UE_API void SetTextureReference(FRHITextureReference* TextureReference);

	/**
	 * For a resource created before RHI initialization, when the owner's texture reference has no RHI object yet:
	 * InitRHI picks the reference up from here once it does.
	 */
	void SetPendingTextureReference(const FTextureReference* InTextureReference)
	{
		PendingTextureReference = InTextureReference;
	}

	FRHITextureReference* GetTextureReference() const
	{
		return TextureReferenceRHI;
	}

protected :
	// A FRHITextureReference to update whenever the FTexture::TextureRHI changes.
	// It allows to prevent dereferencing the UAsset pointers when updating a texture resource.
	FTextureReferenceRHIRef TextureReferenceRHI;

	/** Takes the owner's texture reference RHI object if the resource was created before it existed. Call from InitRHI. */
	UE_API void ResolvePendingTextureReference();

private:
	const FTextureReference* PendingTextureReference = nullptr;
};

#undef UE_API
