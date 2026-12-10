// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Textures/TextureResource.h"

#include "RHIResources.h"
#include "RHITextureReference.h"

FTextureResource::FTextureResource() = default;
FTextureResource::~FTextureResource() = default;

void FTextureResource::SetTextureReference(FRHITextureReference* TextureReference)
{
	TextureReferenceRHI = TextureReference;
}

void FTextureResource::ResolvePendingTextureReference()
{
	if (!TextureReferenceRHI.IsValid() && PendingTextureReference)
	{
		TextureReferenceRHI = PendingTextureReference->TextureReferenceRHI;
	}
	PendingTextureReference = nullptr;
}

int32 FTextureResource::GetCurrentMipCount() const
{
	return TextureRHI.IsValid() ? TextureRHI->GetNumMips() : 0;
}

bool FTextureResource::IsTextureRHIPartiallyResident() const
{
	return TextureRHI.IsValid() && !!(TextureRHI->GetFlags() & TexCreate_Virtual);
}

FRHITexture* FTextureResource::GetTexture2DRHI() const
{
	return TextureRHI.IsValid() ? TextureRHI->GetTexture2D() : nullptr;
}

FRHITexture* FTextureResource::GetTexture3DRHI() const
{
	return TextureRHI.IsValid() ? TextureRHI->GetTexture3D() : nullptr;
}

FRHITexture* FTextureResource::GetTexture2DArrayRHI() const
{
	return TextureRHI.IsValid() ? TextureRHI->GetTexture2DArray() : nullptr;
}
