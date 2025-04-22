// Copyright Epic Games, Inc. All Rights Reserved.

#include "ImageViewers/TextureSampleCache.h"

#include "Engine/Texture.h"
#include "ImageViewers/TextureMipCache.h"
#include "PixelFormat.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::MediaViewer::Private
{

bool CanCopyTextureWithRHICommand(EPixelFormat InFormat)
{
	switch (InFormat)
	{
		// DirectX compressed textures cannot read using the RHI ReadSurface method.
		case EPixelFormat::PF_DXT1:
		case EPixelFormat::PF_DXT3:
		case EPixelFormat::PF_DXT5:
			return false;

		default:
			return true;
	}
}

FTextureSampleCache::FTextureSampleCache()
	: PixelFormat(PF_Unknown)
{
}

FTextureSampleCache::FTextureSampleCache(TNotNull<UTexture*> InTexture, EPixelFormat InPixelFormat)
	: Texture(InTexture)
	, PixelFormat(InPixelFormat)
{
	if (!CanCopyTextureWithRHICommand(PixelFormat))
	{
		MipCache = MakeShared<FTextureMipCache>(InTexture);
	}
}

bool FTextureSampleCache::IsValid() const
{
	return ::IsValid(Texture);
}

const FLinearColor* FTextureSampleCache::GetPixelColor(const FIntPoint& InPixelCoordinates, const TOptional<FTimespan>& InTime)
{
	if (!Texture)
	{
		return nullptr;
	}

	const bool bNeedsUpdate = bDirty || !PixelColorSample.IsSet() || InPixelCoordinates != PixelColorSample->Coordinates
		|| (InTime.IsSet() && (PixelColorSample->Time != InTime.GetValue()));

	if (bNeedsUpdate)
	{
		if (!CanCopyTextureWithRHICommand(PixelFormat))
		{
			SetPixelColor_Mip(InPixelCoordinates, InTime);
		}
		else
		{
			SetPixelColor_RHI(InPixelCoordinates, InTime);
		}
	}

	if (PixelColorSample.IsSet())
	{
		return &PixelColorSample->Color;
	}

	return nullptr;
}

void FTextureSampleCache::MarkDirty()
{
	bDirty = true;
}

void FTextureSampleCache::Invalidate()
{
	PixelColorSample.Reset();

	if (MipCache.IsValid())
	{
		MipCache->Invalidate();
	}
}

void FTextureSampleCache::SetPixelColor_RHI(const FIntPoint& InPixelCoordinates, const TOptional<FTimespan>& InTime)
{
	ENQUEUE_RENDER_COMMAND(GetPixelColors)
	(
		[this, InPixelCoordinates, InTime](FRHICommandListImmediate& RHICmdList)
		{
			if (FTextureResource* TextureResource = Texture->GetResource())
			{
				const FIntVector Size = TextureResource->TextureRHI->GetSizeXYZ();
				TArray<FLinearColor> Data;
				FIntRect Rect(InPixelCoordinates.X, InPixelCoordinates.Y, InPixelCoordinates.X + 1, InPixelCoordinates.Y + 1);
				RHICmdList.ReadSurfaceData(TextureResource->TextureRHI, Rect, Data, FReadSurfaceDataFlags());

				if (!Data.IsEmpty())
				{
					PixelColorSample = {
						InPixelCoordinates,
						InTime,
						Data[0]
					};
					bDirty = false;
					return;
				}
			}

			PixelColorSample.Reset();
		}
	);
}

void FTextureSampleCache::SetPixelColor_Mip(const FIntPoint& InPixelCoordinates, const TOptional<FTimespan>& InTime)
{
	if (!MipCache.IsValid())
	{
		return;
	}

	PixelColorSample.Reset();

	const FImage* Mip = MipCache->GetMipImage(/* Mip level */ 0);

	if (!Mip)
	{
		return;
	}

	PixelColorSample = {
		InPixelCoordinates,
		InTime,
		Mip->GetOnePixelLinear(InPixelCoordinates.X, InPixelCoordinates.Y)
	};

	bDirty = false;
}

} // UE::MediaViewer::Private
