// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Microsoft/AllowMicrosoftPlatformTypes.h"
THIRD_PARTY_INCLUDES_START

#if PLATFORM_WINDOWS
	#include <windef.h>	// For APP_LOCAL_DEVICE_ID
#endif	// PLATFORM_WINDOWS

#include "Microsoft/COMPointer.h"
#include <combaseapi.h>	// StringFromGUID2, used by GameInputStringUtils.h

#if UE_GAME_INPUT_SUPPORTS_NUGET
	// This is the NuGet version of game input, which is recommended for use on all platforms
	#include "MicrosoftGameInput/GameInput.h"
#else
	// Fall back to the GDK version of GameInput.h if you can't use the NuGet version.
	// The NuGet version is preferred, but requires a GDK version of 2510 or newer.
	#include "GameInput.h"
#endif

#ifndef GAMEINPUT_API_VERSION
	#define GAMEINPUT_API_VERSION 0
#endif

#if GAMEINPUT_API_VERSION == 0

#elif GAMEINPUT_API_VERSION == 1

	using namespace GameInput::v1;

#elif GAMEINPUT_API_VERSION == 2

	using namespace GameInput::v2;

#elif GAMEINPUT_API_VERSION == 3

	using namespace GameInput::v3;

#endif

// Depending on the Game Input API version it will support different types of input processing,
// so device processors a version cannot support are compiled out. Touch is not version-gated:
// it is read through the GDK "v0" interfaces via GameInputUtilities' GameInputTouch.h on every
// header version.

#if GAMEINPUT_API_VERSION <= 0

	#define UE_GAMEINPUT_SUPPORTS_RAW 1
	#define UE_GAMEINPUT_SUPPORTS_DEVICE_STATUS 1
	#define UE_GAMEINPUT_SUPPORTS_TRIGGER_HAPTICS 0
	#define UE_GAMEINPUT_SUPPORTS_SENSORS 0
	
#elif GAMEINPUT_API_VERSION == 1 

	#define UE_GAMEINPUT_SUPPORTS_RAW 0
	#define UE_GAMEINPUT_SUPPORTS_DEVICE_STATUS 0
	#define UE_GAMEINPUT_SUPPORTS_TRIGGER_HAPTICS 0
	#define UE_GAMEINPUT_SUPPORTS_SENSORS 0

#elif GAMEINPUT_API_VERSION == 2

	#define UE_GAMEINPUT_SUPPORTS_RAW 0
	#define UE_GAMEINPUT_SUPPORTS_DEVICE_STATUS 0
	#define UE_GAMEINPUT_SUPPORTS_TRIGGER_HAPTICS 1
	#define UE_GAMEINPUT_SUPPORTS_SENSORS 1

#else // version 3+

	#define UE_GAMEINPUT_SUPPORTS_RAW 1
	#define UE_GAMEINPUT_SUPPORTS_DEVICE_STATUS 0
	#define UE_GAMEINPUT_SUPPORTS_TRIGGER_HAPTICS 1
	#define UE_GAMEINPUT_SUPPORTS_SENSORS 1
	
#endif


THIRD_PARTY_INCLUDES_END
#include "Microsoft/HideMicrosoftPlatformTypes.h"

