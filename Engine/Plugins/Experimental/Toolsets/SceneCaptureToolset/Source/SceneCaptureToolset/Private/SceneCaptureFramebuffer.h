// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"

enum class EDisplayOutputFormat;

namespace UE::SceneCaptureToolset
{
	bool IsSupportedHDRFramebufferFormat(EDisplayOutputFormat OutputFormat);

	/** Decodes using the engine screenshot path, then quantizes to sRGB8. Out-of-range channels are clipped. */
	bool ConvertHDRFramebufferToSDR(
		TArray<FLinearColor>& Pixels,
		FIntPoint Dimensions,
		EDisplayOutputFormat OutputFormat,
		TArray<FColor>& OutPixels);
}
