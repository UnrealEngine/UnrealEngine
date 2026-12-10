// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogVerseTags, Log, All);

// Helper macro for ease of VerseTags-based logging
#define VERSETAGS_LOGF(Verbosity, Format, ...) \
{ \
	UE_LOGF(LogVerseTags, Verbosity, Format, ##__VA_ARGS__); \
}

#define VERSETAGS_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "VERSETAGS_LOG has been deprecated, please use VERSETAGS_LOGF instead.") \
{ \
	UE_LOG(LogVerseTags, Verbosity, Format, ##__VA_ARGS__); \
}