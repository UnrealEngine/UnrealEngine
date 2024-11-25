// Copyright Epic Games, Inc. All Rights Reserved.

#include "FontGeometryPreprocessing.h"

#if WITH_EDITOR && WITH_FREETYPE

#define MSDFGEN_USE_SKIA
#include "ThirdParty/skia/skia-simplify.h"

#define MSDFGEN_PARENT_NAMESPACE SlateMsdfgen
#include "ThirdParty/msdfgen/msdfgen.h"

namespace UE
{
namespace Slate
{

using namespace SlateMsdfgen;

// Corners with an angle greater than 3 radians (~171 degrees) won't be treated as corners.
static constexpr double SdfCornerAngleThreshold = 3.0;

bool PreprocessFontGeometry(FPreprocessedFontGeometry& OutPreprocessedFontGeometry, FT_Face InFreeTypeFace)
{
	int NumCorrectWindings = 0;
	int NumReverseWindings = 0;
	/** Maps winding directions of each glyph in font:
	 *      +1 = correct winding (and no preprocessing required)
	 *      -1 = reversed winding
	 *       0 = inconsistend winding or unnormalized geometry (individual glyph preprocessing data will be stored) or empty shape
	 */
	TArray<int8> GlyphWindingDirections;
	GlyphWindingDirections.SetNumZeroed(InFreeTypeFace->num_glyphs);
	for (FT_Long GlyphIndex = 0; GlyphIndex < InFreeTypeFace->num_glyphs; ++GlyphIndex)
	{
		// Load glyph into an MSDFgen Shape object
		if (FT_Load_Glyph(InFreeTypeFace, GlyphIndex, FT_LOAD_NO_SCALE))
		{
			continue;
		}
		msdfgen::Shape MsdfgenShape;
		if (msdfgen::readFreetypeOutline(MsdfgenShape, &InFreeTypeFace->glyph->outline, 1))
		{
			continue;
		}
		if (MsdfgenShape.contours.empty())
		{
			continue;
		}

		// Detect reversed or inconsistent contour windings
		bool bPreprocessed = false;
		bool bReversedWindings = false;
		FPreprocessedGlyphGeometry PreprocessedGlyphGeometry;
		FPreprocessedGlyphGeometry::FWindingFingerprint OriginalGlyphWinding(MsdfgenShape);
		MsdfgenShape.orientContours();
		FPreprocessedGlyphGeometry::FWindingFingerprint ResolvedGlyphWinding(MsdfgenShape);
		if (ResolvedGlyphWinding != OriginalGlyphWinding)
		{
			PreprocessedGlyphGeometry = FPreprocessedGlyphGeometry(OriginalGlyphWinding, ResolvedGlyphWinding);
			const FPreprocessedGlyphGeometryView PreprocessedGlyphGeometryView = PreprocessedGlyphGeometry.View();
			// Restore MsdfgenShape to its initial state by re-applying contour reversals
			PreprocessedGlyphGeometryView.UpdateWindings(MsdfgenShape);
			// If contour windings are fully reversed, do not store individual glyph preprocessing data yet in case this is true for the majority of glyphs
			if (PreprocessedGlyphGeometryView.ReversedWindings())
			{
				bReversedWindings = true;
			}
			else // Inconsistent windings case - list of contours to reverse must be stored either way
			{
				bPreprocessed = true;
			}
		}

		// Detect self-intersecting geometry and store full geometry of the resolved shape
		FPreprocessedGlyphGeometry::FGeometryFingerprint OriginalGeometry(MsdfgenShape);
		msdfgen::resolveShapeGeometry(MsdfgenShape);
		FPreprocessedGlyphGeometry::FGeometryFingerprint ResolvedGeometry(MsdfgenShape);
		if (ResolvedGeometry != OriginalGeometry)
		{
			msdfgen::edgeColoringInkTrap(MsdfgenShape, SdfCornerAngleThreshold);
			PreprocessedGlyphGeometry = FPreprocessedGlyphGeometry(MsdfgenShape);
			bPreprocessed = true;
		}

		if (bPreprocessed)
		{
			OutPreprocessedFontGeometry.AddGlyph((int32) GlyphIndex, PreprocessedGlyphGeometry.View());
		}
		else
		{
			if (bReversedWindings)
			{
				++NumReverseWindings;
				GlyphWindingDirections[GlyphIndex] = -1;
			}
			else
			{
				++NumCorrectWindings;
				GlyphWindingDirections[GlyphIndex] = 1;
			}
		}
	}

	int8 AtypicalWinding = -1;
	// If at least 2/3 of (non-preprocessed) glyphs have reversed windings, make that the default and mark correctly oriented glyphs as "reversed" to negate this.
	if (NumReverseWindings > 2*NumCorrectWindings)
	{
		OutPreprocessedFontGeometry.SetGlobalWindingReversal(true);
		AtypicalWinding = 1;
	}
	// Mark the winding direction deemed as "atypical" with the reversal flag
	const FPreprocessedGlyphGeometryView GlyphWindingReversalView(FPreprocessedGlyphGeometry::FLAG_REVERSE_WINDINGS, 0, nullptr, nullptr, 0, 0);
	for (int32 GlyphIndex = 0; GlyphIndex < GlyphWindingDirections.Num(); ++GlyphIndex)
	{
		if (GlyphWindingDirections[GlyphIndex] == AtypicalWinding)
		{
			OutPreprocessedFontGeometry.AddGlyph(GlyphIndex, GlyphWindingReversalView);
		}
	}
	return true;
}

} // namespace Slate
} // namespace UE

#endif
