// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogVerseEngine, Log, All);

// Helper macro for ease of VerseEngine-based logging
#define VERSEENGINE_LOGF(Verbosity, Format, ...) \
{ \
	UE_LOGF(LogVerseEngine, Verbosity, Format, ##__VA_ARGS__); \
}
#define VERSEENGINE_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "VERSEENGINE_LOG has been deprecated, please use VERSEENGINE_LOGF instead.") \
{ \
	UE_LOG(LogVerseEngine, Verbosity, Format, ##__VA_ARGS__); \
}