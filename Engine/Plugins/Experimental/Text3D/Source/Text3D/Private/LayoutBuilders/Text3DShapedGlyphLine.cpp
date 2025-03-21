// Copyright Epic Games, Inc. All Rights Reserved.

#include "LayoutBuilders/Text3DShapedGlyphLine.h"

float FShapedGlyphLine::GetAdvance(const int32 InIndex, const float InKerning, const float InWordSpacing) const
{
	check(InIndex >= 0 && InIndex < GlyphsToRender.Num());

	const FShapedGlyphEntry& Glyph = GlyphsToRender[InIndex];
	float Advance = Glyph.XOffset + Glyph.XAdvance;

	if (InIndex < GlyphsToRender.Num() - 1)
	{
		// @note: as per FSlateElementBatcher::BuildShapedTextSequence, per Glyph Kerning isn't used
		Advance += InKerning;

		if (!Glyph.bIsVisible)
		{
			Advance += InWordSpacing;
		}
	}

	return Advance;
}

void FShapedGlyphLine::CalculateWidth(const float InKerning, const float InWordSpacing)
{
	Width = 0.0f;
	for (int32 Index = 0; Index < GlyphsToRender.Num(); Index++)
	{
		Width += GetAdvance(Index, InKerning, InWordSpacing);
	}
}
