// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

namespace UE::Slate::Private::SVGRasterizer
{
	// Rejects empty, negative or too large sizes: the buffer size is an int32 and would otherwise overflow,
	// making nanosvg write past the end of the allocation.
	static bool TryGetBufferSize(const FString& Filename, FIntPoint PixelSize, int32& OutNumBytes)
	{
		if (PixelSize.X <= 0 || PixelSize.Y <= 0)
		{
			// Nothing to rasterize, e.g. a sub-pixel brush size.
			return false;
		}
		const int64 NumPixels = (int64)PixelSize.X * (int64)PixelSize.Y;
		if (NumPixels > (int64)MAX_int32 / SVGConstants::BPP)
		{
			UE_LOGF(LogSlate, Warning, "Unable to rasterize '%ls'. Pixel size %dx%d is too large.", *Filename, PixelSize.X, PixelSize.Y);
			return false;
		}
		OutNumBytes = (int32)(NumPixels * SVGConstants::BPP);
		return true;
	}
}
#endif

TArray<uint8> FSlateSVGRasterizer::RasterizeSVGFromFile(const FString& Filename, FIntPoint PixelSize)
{
	TArray<uint8> PixelData;

#if !UE_SERVER
	int32 NumBytes = 0;
	if (!UE::Slate::Private::SVGRasterizer::TryGetBufferSize(Filename, PixelSize, NumBytes))
	{
		return PixelData;
	}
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


TArray<uint8> FSlateSVGRasterizer::RasterizeSVGFromFile(const FString& Filename, int32 MaxPixelSize, FIntPoint& OutPixelSize)
{
	TArray<uint8> PixelData;
	OutPixelSize = FIntPoint::ZeroValue;

#if !UE_SERVER
	if (MaxPixelSize <= 0)
	{
		return PixelData;
	}

	FString SVGString;
	if (!FFileHelper::LoadFileToString(SVGString, *Filename))
	{
		UE_LOGF(LogSlate, Warning, "Unable to rasterize '%ls'. File could not be found", *Filename);
		return PixelData;
	}

	NSVGimage* Image = nsvgParse(TCHAR_TO_ANSI(*SVGString), "px", SVGConstants::DPI);
	if (Image == nullptr)
	{
		UE_LOGF(LogSlate, Warning, "Unable to rasterize '%ls'. The SVG could not be parsed.", *Filename);
		return PixelData;
	}

	if (Image->width <= 0.0f || Image->height <= 0.0f)
	{
		UE_LOGF(LogSlate, Warning, "Unable to rasterize '%ls'. The SVG has an empty size.", *Filename);
		nsvgDelete(Image);
		return PixelData;
	}

	const double Scale = static_cast<double>(MaxPixelSize) / FMath::Max(Image->width, Image->height);
	const double ScaledWidth = Image->width * Scale;
	const double ScaledHeight = Image->height * Scale;

	// Rounded up to fit. 64-bit: RoundToInt32 overflows on large sizes.
	constexpr double SizeTolerance = 1.0e-3;
	const FIntPoint PixelSize(
		static_cast<int32>(FMath::Clamp<int64>(FMath::CeilToInt64(ScaledWidth - SizeTolerance), 1, MaxPixelSize)),
		static_cast<int32>(FMath::Clamp<int64>(FMath::CeilToInt64(ScaledHeight - SizeTolerance), 1, MaxPixelSize)));

	int32 NumBytes = 0;
	if (UE::Slate::Private::SVGRasterizer::TryGetBufferSize(Filename, PixelSize, NumBytes))
	{
		PixelData.AddUninitialized(NumBytes);

		const float OffsetX = static_cast<float>(0.5 * (PixelSize.X - ScaledWidth));
		const float OffsetY = static_cast<float>(0.5 * (PixelSize.Y - ScaledHeight));
		const float RasterScale = static_cast<float>(Scale);

		NSVGrasterizer* Rasterizer = nsvgCreateRasterizer();
		const int32 Stride = PixelSize.X * SVGConstants::BPP;
		nsvgRasterizeFull(Rasterizer, Image, OffsetX, OffsetY, RasterScale, RasterScale, PixelData.GetData(), PixelSize.X, PixelSize.Y, Stride);
		nsvgDeleteRasterizer(Rasterizer);

		OutPixelSize = PixelSize;
	}

	nsvgDelete(Image);
#else
	UE_LOGF(LogSlate, Warning, "Unable to rasterize '%ls'. Nanosvg library not available in server build.", *Filename);
#endif

	return PixelData;
}
