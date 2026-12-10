// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
