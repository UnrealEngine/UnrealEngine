// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

/** How a wardrobe section lays out its items (mirrors the asset picker's view types). */
enum class ECharacterWardrobeItemViewMode : uint8
{
	/** Thumbnail tiles in a wrapping grid. */
	Grid,

	/** A multi-column table (name + status), one item per row. */
	Column,
};
