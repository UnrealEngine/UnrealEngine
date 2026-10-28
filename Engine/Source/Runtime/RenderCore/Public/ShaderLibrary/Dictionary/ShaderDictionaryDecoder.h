// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#if PLATFORM_WINDOWS
#include "ShaderLibrary/Dictionary/Desktop/ShaderDictionaryDecoderWin32.h"
#else // PLATFORM_WINDOWS
#include "ShaderLibrary/Dictionary/ShaderDictionaryDecoderGeneric.h"
#endif // PLATFORM_WINDOWS
