// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"

ENTITYREGISTRY_API DECLARE_LOG_CATEGORY_EXTERN(LogEntityRegistry, Log, All);

#define ENTITYREGISTRY_LOGF(Verbosity, Format, ...) \
{ \
	UE_LOGF(LogEntityRegistry, Verbosity, Format, ##__VA_ARGS__); \
}

#define ENTITYREGISTRY_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "ENTITYREGISTRY_LOG has been deprecated, please use ENTITYREGISTRY_LOGF instead.") \
{ \
	UE_LOG(LogEntityRegistry, Verbosity, Format, ##__VA_ARGS__); \
}

#if WITH_SERVER_CODE 
#if WITH_EDITOR
#define ENTITYREGISTRY_SERVER_ONLY_LOGF(Verbosity, Format, ...) \
if (!GIsEditor) \
{ \
UE_LOGF(LogEntityRegistry, Verbosity, Format, ##__VA_ARGS__); \
}

#define ENTITYREGISTRY_SERVER_ONLY_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "ENTITYREGISTRY_SERVER_ONLY_LOG has been deprecated, please use ENTITYREGISTRY_SERVER_ONLY_LOGF instead.") \
if (!GIsEditor) \
{ \
UE_LOG(LogEntityRegistry, Verbosity, Format, ##__VA_ARGS__); \
}
#else
#define ENTITYREGISTRY_SERVER_ONLY_LOGF(Verbosity, Format, ...) \
{ \
    UE_LOGF(LogEntityRegistry, Verbosity, Format, ##__VA_ARGS__); \
}

#define ENTITYREGISTRY_SERVER_ONLY_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "ENTITYREGISTRY_SERVER_ONLY_LOG has been deprecated, please use ENTITYREGISTRY_SERVER_ONLY_LOGF instead.") \
{ \
    UE_LOG(LogEntityRegistry, Verbosity, Format, ##__VA_ARGS__); \
}
#endif // WITH_EDITOR
#else // WITH_SERVER_CODE
#define ENTITYREGISTRY_SERVER_ONLY_LOGF(Verbosity, Format, ...)

#define ENTITYREGISTRY_SERVER_ONLY_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "ENTITYREGISTRY_SERVER_ONLY_LOG has been deprecated, please use ENTITYREGISTRY_SERVER_ONLY_LOGF instead.")
#endif // WITH_SERVER_CODE

