// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Text3DShapedGlyphLine.h"

class FFreeTypeFace;

/** Contains text metrics with sufficient information to fetch and transform each line. */
struct FText3DShapedGlyphText
{
	FText3DShapedGlyphText();

	void Reset();
	void CalculateWidth();

	float LineHeight;
	float FontAscender;
	float FontDescender;
	float Kerning;
	float WordSpacing;
	float MaxWidth;
	bool bWrap;
	TArray<FShapedGlyphLine> Lines;
	TMap<uint32, const FFreeTypeFace*> GlyphIndexToFontFace;
};
