// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Fonts/ShapedTextFwd.h"
#include "Styling/SlateTypes.h"

enum class ETextOverflowPolicy : uint8;

enum class ETextOverflowDirection : uint8
{
	// No overflow
	NoOverflow,
	// Left justification overflow
	LeftToRight,
	// Right justification overflow
	RightToLeft
};

struct FTextOverflowArgs
{
	FTextOverflowArgs(FShapedGlyphSequencePtr& InOverflowText, ETextOverflowDirection InOverflowDirection, ETextOverflowPolicy InOverflowPolicy)
		: OverflowTextPtr(InOverflowText)
		, OverflowDirection(InOverflowDirection)
		, OverflowPolicy(InOverflowPolicy)
		, bIsLastVisibleBlock(false)
		, bIsNextBlockClipped(false)
	{}

	SLATECORE_API FTextOverflowArgs(FShapedGlyphSequencePtr& InOverflowText, ETextOverflowDirection InOverflowDirection);

	SLATECORE_API FTextOverflowArgs();

	/** Sequence that represents the ellipsis glyph */
	FShapedGlyphSequencePtr OverflowTextPtr;
	ETextOverflowDirection OverflowDirection;
	ETextOverflowPolicy OverflowPolicy;
	bool bIsLastVisibleBlock;
	bool bIsNextBlockClipped;
};
