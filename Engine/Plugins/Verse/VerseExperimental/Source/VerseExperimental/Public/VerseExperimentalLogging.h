// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogVerseExperimental, Log, All);

// Helper macro for ease of VerseExperimental-based logging
#define VERSEEXPERIMENTAL_LOGF(Verbosity, Format, ...) \
{ \
	UE_LOGF(LogVerseExperimental, Verbosity, Format, ##__VA_ARGS__); \
}
#define VERSEEXPERIMENTAL_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "VERSEEXPERIMENTAL_LOG has been deprecated, please use VERSEEXPERIMENTAL_LOGF instead.") \
{ \
	UE_LOG(LogVerseExperimental, Verbosity, Format, ##__VA_ARGS__); \
}