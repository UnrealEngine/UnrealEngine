// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rendering/DrawElementTextOverflowArgs.h"
#include "Styling/SlateTypes.h"

FTextOverflowArgs::FTextOverflowArgs(FShapedGlyphSequencePtr& InOverflowText, ETextOverflowDirection InOverflowDirection)
	: OverflowTextPtr(InOverflowText)
	, OverflowDirection(InOverflowDirection)
	, OverflowPolicy(ETextOverflowPolicy::Clip)
	, bIsLastVisibleBlock(false)
	, bIsNextBlockClipped(false)
{}

FTextOverflowArgs::FTextOverflowArgs()
	: OverflowDirection(ETextOverflowDirection::NoOverflow)
	, OverflowPolicy(ETextOverflowPolicy::Clip)
	, bIsLastVisibleBlock(false)
	, bIsNextBlockClipped(false)
{}
