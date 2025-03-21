// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Fonts/FontCache.h"

/** Contains text line metric with sufficient information to fetch and transform each character. */
struct FShapedGlyphLine
{
	/** Get's the offset from the previous character, accounting for kerning and word spacing. */
	float GetAdvance(const int32 InIndex, const float InKerning, const float InWordSpacing) const;

	/** Calculates the total width of this line. */
	void CalculateWidth(const float InKerning, const float InWordSpacing);

	/** The corresponding shaped glyph for each character in this line of text. */
	TArray<FShapedGlyphEntry> GlyphsToRender;

	/** Stored result of CalculateWidth. */
	float Width = 0.0f;
};