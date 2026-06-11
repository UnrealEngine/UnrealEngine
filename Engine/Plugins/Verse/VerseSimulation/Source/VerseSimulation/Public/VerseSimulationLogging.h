// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogVerseSimulation, Log, All);

// Helper macro for ease of VerseSimulation-based logging
#define VERSESIMULATION_LOG(Verbosity, Format, ...) \
{ \
	UE_LOG(LogVerseSimulation, Verbosity, Format, ##__VA_ARGS__); \
}