// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogEpicGamesEngineRestricted, Log, All);

// Helper macro for ease of EpicGamesEngineRestricted-based logging
#define EPICGAMESENGINERESTRICTED_LOG(Verbosity, Format, ...) \
{ \
	UE_LOG(LogEpicGamesEngineRestricted, Verbosity, Format, ##__VA_ARGS__); \
}