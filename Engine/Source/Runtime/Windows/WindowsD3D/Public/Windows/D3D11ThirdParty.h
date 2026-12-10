// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Microsoft/AllowMicrosoftPlatformTypes.h"

PRAGMA_PUSH_PLATFORM_DEFAULT_PACKING

THIRD_PARTY_INCLUDES_START
	#include <d3dcommon.h> // Skip D3D11 header guard in earlier Windows SDK
	#include <d3d11_4.h>
	#include <dxgi1_6.h>
	#include <dxgidebug.h>
THIRD_PARTY_INCLUDES_END

#undef DrawText

PRAGMA_POP_PLATFORM_DEFAULT_PACKING

#include "Microsoft/HideMicrosoftPlatformTypes.h"
