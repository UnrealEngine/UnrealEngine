// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogVerseTags, Log, All);

// Helper macro for ease of VerseTags-based logging
#define VERSETAGS_LOG(Verbosity, Format, ...) \
{ \
	UE_LOG(LogVerseTags, Verbosity, Format, ##__VA_ARGS__); \
}