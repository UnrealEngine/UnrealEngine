// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/VideoDeviceThumbnailExtractor.h"
#include "ImageUtils.h"
#include "MediaSample.h"
#include "Engine/Texture2D.h"
#include "CaptureManagerMediaRWModule.h"
#include "VideoLiveLinkDeviceLog.h"

DEFINE_LOG_CATEGORY(LogVideoLiveLinkDevice);


namespace UE::CaptureManager
{


FVideoDeviceThumbnailExtractor::FVideoDeviceThumbnailExtractor()
{
}

TArray<FColor> FVideoDeviceThumbnailExtractor::ExtractThumbnail(UE::CaptureManager::FMediaTextureSample* Sample)
{
	EMediaTexturePixelFormat SampleFormat = Sample->CurrentFormat;
	TArray<uint8>& Buffer = Sample->Buffer;

	TArray<FColor> ThumbnailRawColorData;
	switch (SampleFormat)
	{
	case EMediaTexturePixelFormat::U8_Mono:
	{
		ThumbnailRawColorData.Reserve(Buffer.Num());
		for (uint8& value : Buffer)
		{
			ThumbnailRawColorData.Add({ value, value, value, 0 });
		}
		break;
	}
	case EMediaTexturePixelFormat::U8_RGB:
	{
		ThumbnailRawColorData.Reserve(Buffer.Num() / 3);
		for (int32 ValueIndex = 0; ValueIndex < Buffer.Num(); ValueIndex += 3)
		{
			ThumbnailRawColorData.Add({ Buffer[ValueIndex], Buffer[ValueIndex + 1], Buffer[ValueIndex + 2], 0 });
		}
		break;
	}
	case EMediaTexturePixelFormat::U8_BGR:
	{
		ThumbnailRawColorData.Reserve(Buffer.Num() / 3);
		for (int32 ValueIndex = 0; ValueIndex < Buffer.Num(); ValueIndex += 3)
		{
			ThumbnailRawColorData.Add({ Buffer[ValueIndex + 2], Buffer[ValueIndex + 1], Buffer[ValueIndex], 0 });
		}
		break;
	}
	case EMediaTexturePixelFormat::U8_RGBA:
	{
		ThumbnailRawColorData.Reserve(Buffer.Num() / 4);
		for (int32 ValueIndex = 0; ValueIndex < Buffer.Num(); ValueIndex += 4)
		{
			ThumbnailRawColorData.Add({ Buffer[ValueIndex], Buffer[ValueIndex + 1], Buffer[ValueIndex + 2], Buffer[ValueIndex + 3] });
		}
		break;
	}
	case EMediaTexturePixelFormat::U8_BGRA:
	{
		ThumbnailRawColorData.Reserve(Buffer.Num() / 4);
		for (int32 ValueIndex = 0; ValueIndex < Buffer.Num(); ValueIndex += 4)
		{
			ThumbnailRawColorData.Add({ Buffer[ValueIndex + 2], Buffer[ValueIndex + 1], Buffer[ValueIndex], Buffer[ValueIndex + 3] });
		}
		break;
	}
	default:
	{
		UE_LOG(LogVideoLiveLinkDevice, Warning, TEXT("Unsupported image format"));
	}
	}

	return ThumbnailRawColorData;
}

}