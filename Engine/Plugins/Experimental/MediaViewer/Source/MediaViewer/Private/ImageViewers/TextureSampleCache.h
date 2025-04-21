// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"
#include "Misc/Timespan.h"

class UTexture;

namespace UE::MediaViewer::Private
{

class FTextureSampleCache
{
public:
	FTextureSampleCache();
	FTextureSampleCache(TNotNull<UTexture*> InTexture);

	const FLinearColor* GetPixelColor(const FIntPoint& InPixelCoordinates, const TOptional<FTimespan>& InTime = {});

	void MarkDirty();

	void Invalidate();

protected:
	struct FPixelColorSample
	{
		FIntPoint Coordinates;
		TOptional<FTimespan> Time;
		FLinearColor Color;
	};

	UTexture* Texture = nullptr;
	bool bDirty = true;
	TOptional<FPixelColorSample> PixelColorSample;
};

} // UE::MediaViewer::Private
