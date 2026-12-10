// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Logging/LogCategory.h"

DECLARE_LOG_CATEGORY_EXTERN(LogTraceTrimmer, Log, All);

#define LogTraceTrimmerError(Format, ...) \
	{ \
		wprintf(L"Error: " Format "\n", ##__VA_ARGS__); \
		UE_LOGF(LogTraceTrimmer, Error, Format, ##__VA_ARGS__); \
	}
#define LogTraceTrimmerWarning(Format, ...) \
	{ \
		wprintf(L"Warning: " Format "\n", ##__VA_ARGS__); \
		UE_LOGF(LogTraceTrimmer, Warning, Format, ##__VA_ARGS__); \
	}
#define LogTraceTrimmerMessage(Format, ...) \
	{ \
		wprintf(L"" Format "\n", ##__VA_ARGS__); \
		UE_LOGF(LogTraceTrimmer, Log, Format, ##__VA_ARGS__); \
	}
