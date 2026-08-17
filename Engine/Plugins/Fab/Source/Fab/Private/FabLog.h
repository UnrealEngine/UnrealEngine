// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogFab, Log, All);

#define FAB_LOG(Format, ...)         UE_LOGF(LogFab, Display, Format, ##__VA_ARGS__)
#define FAB_LOG_ERROR(Format, ...)   UE_LOGF(LogFab, Error,   Format, ##__VA_ARGS__)
#define FAB_LOG_VERBOSE(Format, ...) UE_LOGF(LogFab, Display, Format, ##__VA_ARGS__)
