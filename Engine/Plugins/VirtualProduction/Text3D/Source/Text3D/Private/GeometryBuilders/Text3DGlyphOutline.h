// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Misc/NotNull.h"
#include "Text3DModule.h"

namespace UE::Text3D
{

#if WITH_FREETYPE
/**
 * Mirrors the struct of 'FT_Outline' to be used outside of the loaded glyph.
 * FT_Load_Glyph is not thread-safe when using the same FT_Face, so the data needs to be saved in this struct for 
 * expensive computations to be done in multiple threads.
 */
struct FGlyphOutline
{
	static FGlyphOutline MakeOutline(const FT_Outline& InOutline);

	/** Outline's points */
	TArray<FT_Vector> Points;

	/** Points flags */
	TArray<char> Tags; 

	/** Contour end points */
	TArray<short> Contours;

	/** Outline Masks */
	int32 Flags = 0;
};
#endif

} // UE::Text3D
