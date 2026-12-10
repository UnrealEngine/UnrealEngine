// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"

VERSE_API DECLARE_LOG_CATEGORY_EXTERN(LogVerseFramework, Log, All);

// Helper macro for ease of Verse-based logging
#define VERSE_LOGF(Verbosity, Format, ...) \
{ \
	UE_LOGF(LogVerseFramework, Verbosity, Format, ##__VA_ARGS__); \
}

#define VERSE_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "VERSE_LOG has been deprecated, please use VERSE_LOGF instead.") \
{ \
	UE_LOG(LogVerseFramework, Verbosity, Format, ##__VA_ARGS__); \
}