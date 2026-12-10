// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
