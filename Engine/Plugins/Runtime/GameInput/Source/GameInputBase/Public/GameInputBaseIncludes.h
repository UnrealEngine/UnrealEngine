// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if GAME_INPUT_SUPPORT

#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START

#if PLATFORM_WINDOWS
	#include <windef.h>	// For APP_LOCAL_DEVICE_ID
#endif	// PLATFORM_WINDOWS

#include "Microsoft/COMPointer.h"

#include "GameInput.h"

THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"

#endif	// GAME_INPUT_SUPPORT