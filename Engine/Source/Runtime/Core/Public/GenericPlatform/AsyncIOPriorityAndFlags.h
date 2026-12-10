// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/EnumClassFlags.h"

/**
* Enum for async IO priorities. 
*/
enum EAsyncIOPriorityAndFlags : int32
{
	AIOP_PRIORITY_MASK = 0x000000ff,

	// Flags - combine with priorities if needed
	AIOP_FLAG_PRECACHE			= 0x00000100,
	AIOP_FLAG_DONTCACHE			= 0x00000200,
	// Use it to specify memory where read from cpu can be slow
	AIOP_FLAG_HW_TARGET_MEMORY	= 0x00000400,	

	// Priorities
	AIOP_MIN = 0,
	AIOP_Low,
	AIOP_BelowNormal,
	AIOP_Normal,
	AIOP_High,
	AIOP_CriticalPath,
	AIOP_MAX = AIOP_CriticalPath,
	AIOP_NUM,

	// Legacy (for back-compat). Better to specify priority and AIOP_FLAG_PRECACHE separately
	AIOP_Precache = AIOP_MIN | AIOP_FLAG_PRECACHE,
};
ENUM_CLASS_FLAGS(EAsyncIOPriorityAndFlags);
