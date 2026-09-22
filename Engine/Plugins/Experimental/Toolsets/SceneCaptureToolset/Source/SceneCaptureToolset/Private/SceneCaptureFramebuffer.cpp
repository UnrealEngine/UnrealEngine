// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneCaptureFramebuffer.h"

#include "GenericPlatform/GenericPlatformMisc.h"
#include "HDRHelper.h"
#include "ImageCore.h"

namespace UE::SceneCaptureToolset
{
	bool IsSupportedHDRFramebufferFormat(EDisplayOutputFormat OutputFormat)
	{
		switch (OutputFormat)
		{
		case EDisplayOutputFormat::HDR_ACES_1000nit_ST2084:
		case EDisplayOutputFormat::HDR_ACES_2000nit_ST2084:
		case EDisplayOutputFormat::HDR_ACES_1000nit_ScRGB:
		case EDisplayOutputFormat::HDR_ACES_2000nit_ScRGB:
			return true;
		default:
			return false;
		}
	}

	bool ConvertHDRFramebufferToSDR(
		TArray<FLinearColor>& Pixels,
		FIntPoint Dimensions,
		EDisplayOutputFormat OutputFormat,
		TArray<FColor>& OutPixels)
	{
		OutPixels.Reset();
		if (!IsSupportedHDRFramebufferFormat(OutputFormat) || Dimensions.X <= 0 || Dimensions.Y <= 0
			|| static_cast<int64>(Dimensions.X) * Dimensions.Y != Pixels.Num())
		{
			return false;
		}

		// Matches GameViewportClient's HDR screenshot decoding; scRGB input is already linear sRGB.
		ConvertPixelDataToSCRGB(Pixels, OutputFormat);
		OutPixels.SetNumUninitialized(Pixels.Num());
		FImageCore::CopyImage(
			FImageView(Pixels.GetData(), Dimensions.X, Dimensions.Y),
			FImageView(OutPixels.GetData(), Dimensions.X, Dimensions.Y, EGammaSpace::sRGB));
		return true;
	}
}
