// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogVerseSimulation, Log, All);

// Helper macro for ease of VerseSimulation-based logging
#define VERSESIMULATION_LOGF(Verbosity, Format, ...) \
{ \
	UE_LOGF(LogVerseSimulation, Verbosity, Format, ##__VA_ARGS__); \
}

#define VERSESIMULATION_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "VERSESIMULATION_LOG has been deprecated, please use VERSESIMULATION_LOGF instead.") \
{ \
	UE_LOG(LogVerseSimulation, Verbosity, Format, ##__VA_ARGS__); \
}