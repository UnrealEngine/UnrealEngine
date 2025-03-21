// Copyright Epic Games, Inc. All Rights Reserved.

#include "LayoutBuilders/Text3DShapedGlyphText.h"

#include "Misc/EnumerateRange.h"

FText3DShapedGlyphText::FText3DShapedGlyphText()
{
	Reset();
}

void FText3DShapedGlyphText::Reset()
{
	LineHeight = 0.0f;
	FontAscender = 0.0f;
	FontDescender = 0.0f;
	Kerning = 0.0f;
	WordSpacing = 0.0f;
	bWrap = false;
	Lines.Reset();
	GlyphIndexToFontFace.Empty();
}

void FText3DShapedGlyphText::CalculateWidth()
{
	TArray<FShapedGlyphLine> NewLines;
	NewLines.Reserve(Lines.Num());

	int32 TextGlyphIdx = 0;
	for (const FShapedGlyphLine& GlyphLine : Lines)
	{
		FShapedGlyphLine* CurrentLine = &NewLines.AddDefaulted_GetRef();
		TArray<FShapedGlyphEntry> CurrentWord;

		float LineWidth = 0.0f;
		float CurrentWordLength = 0.0f;

		for (TConstEnumerateRef<FShapedGlyphEntry> CurrentGlyph : EnumerateRange(GlyphLine.GlyphsToRender))
		{
			// Trim for proper positioning
			if (!CurrentGlyph->bIsVisible && CurrentGlyph.GetIndex() == 0)
			{
				continue;
			}

			const bool bWordBreak = !CurrentGlyph->bIsVisible || CurrentGlyph.GetIndex() == GlyphLine.GlyphsToRender.Num() - 1;
			const float GlyphAdv = GlyphLine.GetAdvance(CurrentGlyph.GetIndex(), Kerning, WordSpacing);

			// If we're at the end the line or at whitespace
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

			if (bWordBreak)
			{
				CurrentLine->GlyphsToRender.Append(CurrentWord);
				CurrentWordLength = 0.0f;
				CurrentWord.Empty();
			}

			TextGlyphIdx++;
		}

		CurrentLine->Width = LineWidth;
	}

	TextGlyphIdx = 0;
	for (FShapedGlyphLine& NewLine : NewLines)
	{
		if (NewLine.GlyphsToRender.IsEmpty())
		{
			continue;
		}

		const FShapedGlyphEntry& FirstGlyph = NewLine.GlyphsToRender[0];
		if (!FirstGlyph.bIsVisible)
		{
			NewLine.Width -= NewLine.GetAdvance(0, Kerning, WordSpacing);
			NewLine.GlyphsToRender.RemoveAt(0);
		}

		const int32 LastIndex = NewLine.GlyphsToRender.Num() - 1;
		TextGlyphIdx += LastIndex;
		const FShapedGlyphEntry& LastGlyph = NewLine.GlyphsToRender[LastIndex];
		if (!LastGlyph.bIsVisible)
		{
			NewLine.Width -= NewLine.GetAdvance(LastIndex, Kerning, WordSpacing);
			NewLine.GlyphsToRender.RemoveAt(LastIndex);
		}
	}
	
	Lines = NewLines;
}
