// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

struct FSlateBrush;

class FSlateSVGRasterizer
{
public:
	/** BGRA pixels of the SVG stretched to PixelSize; empty on failure. */
	SLATECORE_API static TArray<uint8> RasterizeSVGFromFile(const FString& Filename, FIntPoint PixelSize);

	/** As above, keeping the aspect ratio with the longest side at MaxPixelSize (under a pixel of padding). */
	SLATECORE_API static TArray<uint8> RasterizeSVGFromFile(const FString& Filename, int32 MaxPixelSize, FIntPoint& OutPixelSize);
};
