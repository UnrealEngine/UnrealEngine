// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogVerseExperimental, Log, All);

// Helper macro for ease of VerseExperimental-based logging
#define VERSEEXPERIMENTAL_LOG(Verbosity, Format, ...) \
{ \
	UE_LOG(LogVerseExperimental, Verbosity, Format, ##__VA_ARGS__); \
}