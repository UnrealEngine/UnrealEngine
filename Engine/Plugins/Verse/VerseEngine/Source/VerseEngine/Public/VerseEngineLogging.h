// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogVerseEngine, Log, All);

// Helper macro for ease of VerseEngine-based logging
#define VERSEENGINE_LOG(Verbosity, Format, ...) \
{ \
	UE_LOG(LogVerseEngine, Verbosity, Format, ##__VA_ARGS__); \
}