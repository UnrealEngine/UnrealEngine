// Copyright Epic Games, Inc. All Rights Reserved.

#include "ImageViewers/TextureSampleCache.h"

#include "Engine/Texture.h"
#include "ImageViewers/TextureMipCache.h"
#include "Misc/ScopeLock.h"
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
	, SampleCS(FCriticalSection())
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

bool FTextureSampleCache::NeedsUpdate(const FIntPoint& InPixelCoordinates, const TOptional<FTimespan>& InTime) const
{
	FScopeLock Lock(&SampleCS);
	return bDirty || !PixelColorSample.IsSet() || InPixelCoordinates != PixelColorSample->Coordinates
		|| (InTime.IsSet() && (PixelColorSample->Time != InTime.GetValue()));
}

const FLinearColor* FTextureSampleCache::GetPixelColor(const FIntPoint& InPixelCoordinates, const TOptional<FTimespan>& InTime)
{
	if (!Texture)
	{
		return nullptr;
	}

	const bool bNeedsUpdate = NeedsUpdate(InPixelCoordinates, InTime);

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

	{
		FScopeLock Lock(&SampleCS);

		if (PixelColorSample.IsSet())
		{
			return &PixelColorSample->Color;
		}
	}

	return nullptr;
}

void FTextureSampleCache::MarkDirty()
{
	FScopeLock Lock(&SampleCS);
	bDirty = true;
}

void FTextureSampleCache::Invalidate()
{
	{
		FScopeLock Lock(&SampleCS);
		PixelColorSample.Reset();
	}

	if (MipCache.IsValid())
	{
		MipCache->Invalidate();
	}
}

FTextureSampleCache& FTextureSampleCache::operator=(const FTextureSampleCache& InOther)
{
	FScopeLock MyLock(&SampleCS);
	FScopeLock OtherLock(&InOther.SampleCS);

	Texture = InOther.Texture;
	PixelFormat = InOther.PixelFormat;
	bDirty = InOther.bDirty;
	PixelColorSample = InOther.PixelColorSample;
	MipCache = InOther.MipCache;
	
	return *this;
}

void FTextureSampleCache::SetPixelColor_RHI(const FIntPoint& InPixelCoordinates, const TOptional<FTimespan>& InTime)
{
	ENQUEUE_RENDER_COMMAND(GetPixelColors)
	(
		[ThisWeak = SharedThis(this).ToWeakPtr(), InPixelCoordinates, InTime](FRHICommandListImmediate& RHICmdList)
		{
			TSharedPtr<FTextureSampleCache> This = ThisWeak.Pin();

			if (!This.IsValid() || !This->IsValid())
			{
				return;
			}

			if (FTextureResource* TextureResource = This->Texture->GetResource())
			{
				const FIntVector Size = TextureResource->TextureRHI->GetSizeXYZ();
				TArray<FLinearColor> Data;
				FIntRect Rect(InPixelCoordinates.X, InPixelCoordinates.Y, InPixelCoordinates.X + 1, InPixelCoordinates.Y + 1);
				RHICmdList.ReadSurfaceData(TextureResource->TextureRHI, Rect, Data, FReadSurfaceDataFlags());

				if (!Data.IsEmpty())
				{
					{
						FScopeLock Lock(&This->SampleCS);

						This->PixelColorSample = {
							InPixelCoordinates,
							InTime,
							Data[0]
						};

						This->bDirty = false;
					}
					return;
				}
			}

			{
				FScopeLock Lock(&This->SampleCS);
				This->PixelColorSample.Reset();
			}
		}
	);
}

void FTextureSampleCache::SetPixelColor_Mip(const FIntPoint& InPixelCoordinates, const TOptional<FTimespan>& InTime)
{
	if (!MipCache.IsValid())
	{
		return;
	}

	const FImage* Mip = MipCache->GetMipImage(/* Mip level */ 0);

	if (!Mip)
	{
		FScopeLock Lock(&SampleCS);
		PixelColorSample.Reset();
		return;
	}

	{
		FScopeLock Lock(&SampleCS);

		PixelColorSample = {
			InPixelCoordinates,
			InTime,
			Mip->GetOnePixelLinear(InPixelCoordinates.X, InPixelCoordinates.Y)
		};

		bDirty = false;
	}
}

} // UE::MediaViewer::Private
