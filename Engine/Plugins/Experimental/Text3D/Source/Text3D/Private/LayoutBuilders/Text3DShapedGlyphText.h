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

	/** Maps character layout index to character index */
	TMap<int32, int32> CharacterGlyphMap;

	/** Font height expected */
	float FontHeight;

	/** Pivot Horizontal alignment */
	EText3DHorizontalTextAlignment PivotHAlignment;

	/** Pivot Vertical alignment */
	EText3DVerticalTextAlignment PivotVAlignment;

	/** Individual character kerning */
	TArray<float> Kernings;

	/** Individual character size */
	TArray<FVector> GlyphSizes;

	/** General kerning for invisible character */
	float Kerning;

	/** Spacing between words */
	float WordSpacing;

	/** Maximum width allowed */
	float MaxWidth;

	/** Whether to wrap words */
	bool bWrap;

	/** Lines calculated based on current text */
	TArray<FShapedGlyphLine> Lines;

	/** Glyph index to font face */
	TMap<uint32, const FFreeTypeFace*> GlyphIndexToFontFace;
};
