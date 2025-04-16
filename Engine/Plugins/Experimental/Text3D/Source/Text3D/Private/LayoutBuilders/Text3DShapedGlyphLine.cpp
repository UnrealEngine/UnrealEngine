// Copyright Epic Games, Inc. All Rights Reserved.

#include "LayoutBuilders/Text3DShapedGlyphLine.h"

float FShapedGlyphLine::GetWidthAdvance(const int32 InIndex, const float InKerning, const float InWordSpacing) const
{
	check(InIndex >= 0 && InIndex < GlyphsToRender.Num());

	const FShapedGlyphEntry& Glyph = GlyphsToRender[InIndex];

	float Advance = Glyph.XOffset + Glyph.XAdvance;

	// Skip first character kerning
	if (InIndex != 0)
	{
		// @note: as per FSlateElementBatcher::BuildShapedTextSequence, per Glyph Kerning isn't used
		Advance += InKerning;
	}

	if (InIndex < GlyphsToRender.Num() - 1)
	{
		if (!Glyph.bIsVisible)
		{
			Advance += InWordSpacing;
		}
	}

	return Advance;
}
