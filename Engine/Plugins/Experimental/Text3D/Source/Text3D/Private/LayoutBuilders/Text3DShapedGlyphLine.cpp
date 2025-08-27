// Copyright Epic Games, Inc. All Rights Reserved.

#include "LayoutBuilders/Text3DShapedGlyphLine.h"

float UE::Text3D::Layout::FGlyphLine::GetWidthAdvance(const int32 InIndex, const float InKerning, const float InWordSpacing) const
{
	check(InIndex >= 0 && InIndex < Glyphs.Num());

	const FGlyphEntry& Glyph = Glyphs[InIndex];
	float Advance = Glyph.Entry.XOffset + Glyph.Entry.XAdvance;

	const bool bFirstCharacter = InIndex == 0;
	const bool bLastCharacter = InIndex == Glyphs.Num() - 1;
	const bool bSkipCharacter = TextDirection == TextBiDi::ETextDirection::RightToLeft ? bLastCharacter : bFirstCharacter;

	if (!bSkipCharacter)
	{
		// @note: as per FSlateElementBatcher::BuildShapedTextSequence, per Glyph Kerning isn't used
		Advance += InKerning;

		if (!Glyph.Entry.bIsVisible)
		{
			Advance += InWordSpacing;
		}
	}

	return Advance;
}
