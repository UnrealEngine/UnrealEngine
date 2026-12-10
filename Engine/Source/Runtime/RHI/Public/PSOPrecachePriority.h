// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

/**
 * PSO Precache request priority
 */
enum class EPSOPrecachePriority : uint8
{
	Low = 0,
	Medium,
	High,
	Highest,
	Critical,
	Num,
	NotSet = Num,
};
