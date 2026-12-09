// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ImageViewers/TextureMipCache.h"

#include "Engine/Texture.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::MediaViewer::Private
{

FTextureMipCache::FTextureMipCache()
{
	Invalidate();
}

FTextureMipCache::FTextureMipCache(TNotNull<UTexture*> InTexture)
{
	if (!InTexture->GetPartial<FTextureBuildData>().Source.IsValid())
	{
		Invalidate();
		return;
	}

	TextureWeak = InTexture;
	Mips.SetNumZeroed(InTexture->GetPartial<FTextureBuildData>().Source.GetNumMips());
}

const FImage* FTextureMipCache::GetMipImage(int32 InMipLevel) const
{
	if (!Mips.IsValidIndex(InMipLevel))
	{
		return nullptr;
	}

	if (Mips[InMipLevel].State == EMipState::NotCached)
	{
		const_cast<FTextureMipCache*>(this)->CreateMipImage(InMipLevel);
	}

	if (Mips[InMipLevel].State == EMipState::Failed)
	{
		return nullptr;
	}

	return &Mips[InMipLevel].Image;
}

void FTextureMipCache::Invalidate()
{
	UTexture* Texture = TextureWeak.Get();

	if (!Texture)
	{
		Mips.SetNum(0);
		return;
	}

	Mips.SetNumZeroed(Texture->GetPartial<FTextureBuildData>().Source.GetNumMips());
}

void FTextureMipCache::CreateMipImage(int32 InMipLevel)
{
	UTexture* Texture = TextureWeak.Get();

	if (!Texture)
	{
		Mips[InMipLevel].State = EMipState::Failed;
		return;
	}

	Mips[InMipLevel].State = Texture->GetPartial<FTextureBuildData>().Source.GetMipImage(Mips[InMipLevel].Image, InMipLevel)
		? EMipState::Cached
		: EMipState::Failed;	
}

} // UE::MediaViewer::Private
