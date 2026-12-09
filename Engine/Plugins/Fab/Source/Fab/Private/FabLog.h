// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogFab, Log, All);

#define FAB_LOG(Format, ...)         UE_LOGF(LogFab, Display, Format, ##__VA_ARGS__)
#define FAB_LOG_WARNING(Format, ...) UE_LOGF(LogFab, Warning, Format, ##__VA_ARGS__)
#define FAB_LOG_ERROR(Format, ...)   UE_LOGF(LogFab, Error,   Format, ##__VA_ARGS__)

// Off unless a developer raises LogFab, which is what makes it the right home for detail that is
// useful when diagnosing a specific failure but must not be written on an ordinary run - a server
// response body, for one. It logged at Display until now, so it was Display under another name.
#define FAB_LOG_VERBOSE(Format, ...) UE_LOGF(LogFab, Verbose, Format, ##__VA_ARGS__)

// Aliases of the above, kept so code shared with UE5 branches (where FAB_LOG* is still TCHAR-based)
// merges unchanged. Untrusted text must always be passed as an *argument*
// (FAB_LOGF_ERROR("%ls", *WebText)) and never as the format string itself.
#define FAB_LOGF(Format, ...)         FAB_LOG(Format, ##__VA_ARGS__)
#define FAB_LOGF_WARNING(Format, ...) FAB_LOG_WARNING(Format, ##__VA_ARGS__)
#define FAB_LOGF_ERROR(Format, ...)   FAB_LOG_ERROR(Format, ##__VA_ARGS__)
#define FAB_LOGF_VERBOSE(Format, ...) FAB_LOG_VERBOSE(Format, ##__VA_ARGS__)
