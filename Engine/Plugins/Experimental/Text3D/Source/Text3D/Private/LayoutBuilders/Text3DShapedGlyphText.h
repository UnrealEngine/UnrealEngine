// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Text3DShapedGlyphLine.h"

class FFreeTypeFace;
struct FShapedGlyphLine;
struct FT_FaceRec_;

/** Contains text metrics with sufficient information to fetch and transform each line. */
struct FText3DShapedGlyphText
{
	static bool IsValidGlyph(const FShapedGlyphEntry& InGlyph);

	FText3DShapedGlyphText();

	void Reset();
	void CalculateWidth();

	/** Individual character kerning */
	TArray<float> Kernings;

	/** Individual character font faces */
	TArray<TSharedPtr<FFreeTypeFace>> FontFaces;

	/** General tracking for all characters */
	float Tracking;

	/** Spacing between words */
	float WordSpacing;

	/** Maximum width allowed */
	float MaxWidth;

	/** Whether to wrap words */
	bool bWrap;

	/** Lines calculated based on current text */
	TArray<FShapedGlyphLine> Lines;
};
