// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

ENTITY_API DECLARE_LOG_CATEGORY_EXTERN(LogVerseTagComponent, Log, All);

#define VERSE_TAG_COMPONENT_LOG(Verbosity, Format, ...) \
{ \
	UE_LOG(LogVerseTagComponent, Verbosity, Format, ##__VA_ARGS__); \
}

#if WITH_SERVER_CODE 
#define VERSE_TAG_COMPONENT_SERVER_ONLY_LOG(Verbosity, Format, ...) \
{ \
	UE_LOG(LogVerseTagComponent, Verbosity, Format, ##__VA_ARGS__); \
}
#else
#define VERSE_TAG_COMPONENT_SERVER_ONLY_LOG(Verbosity, Format, ...)
#endif

