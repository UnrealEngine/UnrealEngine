// Copyright Epic Games, Inc. All Rights Reserved.

#include "ImageViewers/TextureSampleCache.h"

#include "Engine/Texture.h"
#include "RenderingThread.h"
#include "TextureResource.h"

namespace UE::MediaViewer::Private
{

FTextureSampleCache::FTextureSampleCache()
{
}

FTextureSampleCache::FTextureSampleCache(TNotNull<UTexture*> InTexture)
	: Texture(InTexture)
{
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
}

} // UE::MediaViewer::Private
