// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

DECLARE_LOG_CATEGORY_CLASS(LogDMXRuntime, Log, All);

#define UE_LOGF_DMXRUNTIME(Verbosity, Format, ...) \
{ \
	UE_LOGF(LogDMXRuntime, Verbosity, Format, ##__VA_ARGS__); \
}

#define UE_LOG_DMXRUNTIME(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "UE_LOG_DMXRUNTIME has been deprecated, please use UE_LOGF_DMXRUNTIME instead.") \
{ \
	UE_LOG(LogDMXRuntime, Verbosity, Format, ##__VA_ARGS__); \
}

#define UE_CLOGF_DMXRUNTIME(Conditional, Verbosity, Format, ...) \
{ \
	UE_CLOGF(Conditional, LogDMXRuntime, Verbosity, Format, ##__VA_ARGS__); \
}

#define UE_CLOG_DMXRUNTIME(Conditional, Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "UE_CLOG_DMXRUNTIME has been deprecated, please use UE_CLOGF_DMXRUNTIME instead.") \
{ \
	UE_CLOG(Conditional, LogDMXRuntime, Verbosity, Format, ##__VA_ARGS__); \
}
