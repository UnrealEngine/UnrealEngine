// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#ifndef UE_ENABLE_DEBUG_DRAWING
	// we can debug render data in Debug/Development builds, or the Editor in Shipping or Test builds (not a common situation, but it is possible), but never on dedicated servers
	#define UE_ENABLE_DEBUG_DRAWING (WITH_EDITOR || (!UE_SERVER && !(UE_BUILD_SHIPPING || UE_BUILD_TEST)))
#endif // UE_ENABLE_DEBUG_DRAWING

/** bits needed to store DPG value */
#define SDPG_NumBits 3

/** Bits needed to store an ERuntimeVirtualTextureMaterialType value. */
namespace RuntimeVirtualTexture { enum { MaterialType_NumBits = 3 }; }
