// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogFab, Log, All);

#define FAB_LOG(Format, ...)         UE_LOGF(LogFab, Display, Format, ##__VA_ARGS__)
#define FAB_LOG_ERROR(Format, ...)   UE_LOGF(LogFab, Error,   Format, ##__VA_ARGS__)

// Off unless a developer raises LogFab, which is what makes it the right home for detail that is
// useful when diagnosing a specific failure but must not be written on an ordinary run - a server
// response body, for one. It logged at Display until now, so it was Display under another name.
#define FAB_LOG_VERBOSE(Format, ...) UE_LOGF(LogFab, Verbose, Format, ##__VA_ARGS__)
