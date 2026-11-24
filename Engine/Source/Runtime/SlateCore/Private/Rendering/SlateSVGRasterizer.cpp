// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rendering/SlateSVGRasterizer.h"

#if !UE_SERVER
THIRD_PARTY_INCLUDES_START
#include <nanosvg.h>
#include <nanosvgrast.h>
THIRD_PARTY_INCLUDES_END
#endif

#include "Misc/FileHelper.h"
#include "Containers/StringConv.h"
#include "SlateGlobals.h"

#if !UE_SERVER
namespace SVGConstants
{
	// The DPI is only used for unit conversion
	static const float DPI = 96.0f;
	// Bytes per pixel (RGBA)
	static const int32 BPP = 4;
}
#endif

TArray<uint8> FSlateSVGRasterizer::RasterizeSVGFromFile(const FString& Filename, FIntPoint PixelSize)
{
	TArray<uint8> PixelData;

#if !UE_SERVER
	// Reject empty, negative or too large sizes: the buffer size below is an int32 and would otherwise overflow,
	// making nanosvg write past the end of the allocation.
	if (PixelSize.X <= 0 || PixelSize.Y <= 0)
	{
		// Nothing to rasterize, e.g. a sub-pixel brush size.
		return PixelData;
	}
	const int64 NumPixels = (int64)PixelSize.X * (int64)PixelSize.Y;
	if (NumPixels > (int64)MAX_int32 / SVGConstants::BPP)
	{
		UE_LOGF(LogSlate, Warning, "Unable to rasterize '%ls'. Pixel size %dx%d is too large.", *Filename, PixelSize.X, PixelSize.Y);
		return PixelData;
	}
	const int32 NumBytes = (int32)(NumPixels * SVGConstants::BPP);
#endif

	FString SVGString;
	if (FFileHelper::LoadFileToString(SVGString, *Filename))
	{
#if !UE_SERVER
		NSVGimage* Image = nsvgParse(TCHAR_TO_ANSI(*SVGString), "px", SVGConstants::DPI);

		if (Image && (Image->width <= 0.0f || Image->height <= 0.0f))
		{
			// A zero sized image would make the scale below infinite or NaN, so produce a transparent image without rasterizing it.
			UE_LOGF(LogSlate, Warning, "Unable to rasterize '%ls'. The SVG has an empty size.", *Filename);
			nsvgDelete(Image);
			Image = nullptr;
			PixelData.AddZeroed(NumBytes);
		}

		if (Image)
		{
			PixelData.AddUninitialized(NumBytes);

			NSVGrasterizer* Rasterizer = nsvgCreateRasterizer();

			const float SVGScaleX = (float)PixelSize.X / Image->width;
			const float SVGScaleY = (float)PixelSize.Y / Image->height;

			const int32 Stride = PixelSize.X * SVGConstants::BPP;
			nsvgRasterizeFull(Rasterizer, Image, 0, 0, SVGScaleX, SVGScaleY, PixelData.GetData(), PixelSize.X, PixelSize.Y, Stride);

			nsvgDeleteRasterizer(Rasterizer);

			nsvgDelete(Image);
		}
#else
		UE_LOGF(LogSlate, Warning, "Unable to rasterize '%ls'. Nanosvg library not available in server build.", *Filename);
#endif
	}
	else
	{
		UE_LOGF(LogSlate, Warning, "Unable to rasterize '%ls'. File could not be found", *Filename);
	}

	return PixelData;
}

