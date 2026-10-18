// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "UObject/ObjectMacros.h"

#include "FilterBarLayout.generated.h"

/** Describes if the filters are laid out horizontally (ScrollBox) or vertically (WrapBox) */
UENUM()
enum class EFilterBarLayout : uint8
{
	Horizontal,
	Vertical
};
