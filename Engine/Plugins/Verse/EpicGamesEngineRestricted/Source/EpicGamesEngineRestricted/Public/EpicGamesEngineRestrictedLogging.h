// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogEpicGamesEngineRestricted, Log, All);

// Helper macro for ease of EpicGamesEngineRestricted-based logging
#define EPICGAMESENGINERESTRICTED_LOGF(Verbosity, Format, ...) \
{ \
	UE_LOGF(LogEpicGamesEngineRestricted, Verbosity, Format, ##__VA_ARGS__); \
}
#define EPICGAMESENGINERESTRICTED_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "EPICGAMESENGINERESTRICTED_LOG has been deprecated, please use EPICGAMESENGINERESTRICTED_LOGF instead.") \
{ \
	UE_LOG(LogEpicGamesEngineRestricted, Verbosity, Format, ##__VA_ARGS__); \
}