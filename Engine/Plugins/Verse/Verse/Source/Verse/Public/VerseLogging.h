// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

VERSE_API DECLARE_LOG_CATEGORY_EXTERN(LogVerse, Log, All);

// Helper macro for ease of Verse-based logging
#define VERSE_LOG(Verbosity, Format, ...) \
{ \
	UE_LOG(LogVerse, Verbosity, Format, ##__VA_ARGS__); \
}