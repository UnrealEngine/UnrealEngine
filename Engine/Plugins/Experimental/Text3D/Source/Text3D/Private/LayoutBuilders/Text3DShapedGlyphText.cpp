// Copyright Epic Games, Inc. All Rights Reserved.

#include "LayoutBuilders/Text3DShapedGlyphText.h"

#include "Misc/EnumerateRange.h"

FText3DShapedGlyphText::FText3DShapedGlyphText()
{
	Reset();
}

void FText3DShapedGlyphText::Reset()
{
	FontHeight = 0.0f;
	PivotHAlignment = EText3DHorizontalTextAlignment::Left;
	PivotVAlignment = EText3DVerticalTextAlignment::Bottom;
	Kernings.Reset();
	GlyphSizes.Reset();
	Kerning = 0.f;
	WordSpacing = 0.0f;
	bWrap = false;
	Lines.Reset();
	GlyphIndexToFontFace.Reset();
	CharacterGlyphMap.Reset();
}

void FText3DShapedGlyphText::CalculateWidth()
{
	TArray<FShapedGlyphLine> NewLines;
	NewLines.Reserve(Lines.Num());

	int32 LayoutIndex = 0;
	for (const TConstEnumerateRef<FShapedGlyphLine> GlyphLine : EnumerateRange(Lines))
	{
		FShapedGlyphLine* CurrentLine = &NewLines.AddDefaulted_GetRef();

		TArray<float> CurrentAdvances;
		TArray<FShapedGlyphEntry> CurrentWord;
		float LineWidth = 0.0f;
		float CurrentWordLength = 0.0f;

		for (TConstEnumerateRef<FShapedGlyphEntry> CurrentGlyph : EnumerateRange(GlyphLine->GlyphsToRender))
		{
			// Trim for proper positioning
			if (!CurrentGlyph->bIsVisible && CurrentGlyph.GetIndex() == 0)
			{
				LayoutIndex++;
				continue;
			}

			const int32* CharacterIndex = CharacterGlyphMap.Find(LayoutIndex);
			const float CurrentKerning = !!CharacterIndex ? Kernings[*CharacterIndex] : Kerning;
			const float GlyphAdv = GlyphLine->GetWidthAdvance(CurrentGlyph.GetIndex(), CurrentKerning, WordSpacing);

			// If we're at the end the line or at whitespace
			const bool bWordBreak = !CurrentGlyph->bIsVisible || CurrentGlyph.GetIndex() == GlyphLine->GlyphsToRender.Num() - 1;
			if (bWrap                               // when we're wrapping
				&& bWordBreak                       // and at a word break
				&& LineWidth > MaxWidth             // and the current line is longer than the max
				&& CurrentWordLength != LineWidth)  // and the line is not just a single word that we can't break
			{
				CurrentLine->Width = LineWidth - CurrentWordLength;
				CurrentLine = &NewLines.AddDefaulted_GetRef();
				LineWidth = CurrentWordLength;
			}

			CurrentWord.Add(*CurrentGlyph);
			LineWidth += GlyphAdv;
			CurrentWordLength += GlyphAdv;
			CurrentAdvances.Add(GlyphAdv);

			if (bWordBreak)
			{
				CurrentLine->GlyphsToRender.Append(CurrentWord);
				CurrentLine->GlyphAdvances.Append(CurrentAdvances);
				CurrentWordLength = 0.0f;
				CurrentWord.Reset();
				CurrentAdvances.Reset();
			}

			LayoutIndex++;
		}

		CurrentLine->Width = LineWidth;
	}
	
	Lines = NewLines;
}

