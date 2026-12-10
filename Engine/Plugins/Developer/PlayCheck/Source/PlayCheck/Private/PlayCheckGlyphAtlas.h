// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FPlayCheckGlyphAtlas;

// The text PlayCheck burns into pixels already on disk: every stamp line on a frame and every sheet, grid and combined
// label. Each character sits in a cell of (GlyphWidth + 1) by (GlyphHeight + 3) units at the caller's scale, with a
// darkened backing box behind the line; every size and layout derived from these metrics is fixed by them.
namespace PlayCheckTimecodeFont
{
	constexpr int32 GlyphWidth = 5;
	constexpr int32 GlyphHeight = 7;

	// Draws Text at (OriginX, OriginY) into Pixels at Scale, white on a dark backing box so it stays legible over a bright
	// sky and a dark interior. With an atlas each character is anti-aliased with a one-pixel dark halo; with
	// none, the built-in 5x7 bitmap font draws it, where nothing can render. Both darken the same box. Returns the
	// characters it could not draw, in order, so a caller reports them once per pass.
	FString DrawText(TArray<FColor>& Pixels, int32 ImageWidth, int32 ImageHeight, int32 OriginX, int32 OriginY, const FString& Text, int32 Scale,
		const FPlayCheckGlyphAtlas* Atlas);
}

// Anti-aliased coverage of every printable ASCII character (0x20..0x7E) in a monospace face, one cell per character per
// scale 1..16, each cell exactly BaseCellWidth * Scale by BaseCellHeight * Scale pixels. Rendered once per process through
// Slate's own font renderer, then read only, from any thread.
class FPlayCheckGlyphAtlas
{
public:
	static constexpr int32 MaxScale = 16;
	static constexpr TCHAR FirstCharacter = TEXT(' ');
	static constexpr TCHAR LastCharacter = TEXT('~');

	// The process's atlas, built on first use. Game thread only. Null, logged once, when nothing can render here.
	static TSharedPtr<const FPlayCheckGlyphAtlas> GetOrBuild(int32 BaseCellWidth, int32 BaseCellHeight);

	FIntPoint GetCellSize(int32 Scale) const;

	// Character's coverage at Scale, a cell of GetCellSize(Scale) bytes in rows from the top, or null for a character
	// outside printable ASCII. Its ink stays within the cell's top Scale * (BaseCellHeight - 1) rows.
	const uint8* FindCoverage(TCHAR Character, int32 Scale) const;

	// The coverage dilated by one pixel: the dark halo drawn under the character.
	const uint8* FindHalo(TCHAR Character, int32 Scale) const;

private:
	struct FScaleCells
	{
		FIntPoint CellSize = FIntPoint::ZeroValue;
		float FontSize = 0.0f;
		TArray<uint8> Coverage;
		TArray<uint8> Halo;
	};

	static TSharedPtr<const FPlayCheckGlyphAtlas> Build(int32 BaseCellWidth, int32 BaseCellHeight);

	int32 BaseCellWidth = 0;
	int32 BaseCellHeight = 0;
	TArray<FScaleCells> CellsByScale;
};
