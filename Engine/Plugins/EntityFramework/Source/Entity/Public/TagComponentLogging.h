// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"

ENTITY_API DECLARE_LOG_CATEGORY_EXTERN(LogVerseTagComponent, Log, All);

#define VERSE_TAG_COMPONENT_LOGF(Verbosity, Format, ...) \
{ \
	UE_LOGF(LogVerseTagComponent, Verbosity, Format, ##__VA_ARGS__); \
}

#define VERSE_TAG_COMPONENT_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "VERSE_TAG_COMPONENT_LOG has been deprecated, please use VERSE_TAG_COMPONENT_LOGF instead.") \
{ \
	UE_LOG(LogVerseTagComponent, Verbosity, Format, ##__VA_ARGS__); \
}

#if WITH_SERVER_CODE 
#define VERSE_TAG_COMPONENT_SERVER_ONLY_LOGF(Verbosity, Format, ...) \
{ \
	UE_LOGF(LogVerseTagComponent, Verbosity, Format, ##__VA_ARGS__); \
}

#define VERSE_TAG_COMPONENT_SERVER_ONLY_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "VERSE_TAG_COMPONENT_SERVER_ONLY_LOG has been deprecated, please use VERSE_TAG_COMPONENT_SERVER_ONLY_LOGF instead.") \
{ \
	UE_LOG(LogVerseTagComponent, Verbosity, Format, ##__VA_ARGS__); \
}
#else
#define VERSE_TAG_COMPONENT_SERVER_ONLY_LOGF(Verbosity, Format, ...)

#define VERSE_TAG_COMPONENT_SERVER_ONLY_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "VERSE_TAG_COMPONENT_SERVER_ONLY_LOG has been deprecated, please use VERSE_TAG_COMPONENT_SERVER_ONLY_LOGF instead.")
#endif

