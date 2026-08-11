// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

DECLARE_LOG_CATEGORY_EXTERN(LogDMXProtocolBlueprintGraph, Log, All);

#define UE_LOG_DMXPROTOCOLBLUEPRINTGRAPH(Verbosity, Format, ...) \
{ \
	UE_LOGF(LogDMXProtocolBlueprintGraph, Verbosity, Format, ##__VA_ARGS__); \
}

#define UE_CLOG_DMXPROTOCOLBLUEPRINTGRAPH(Conditional, Verbosity, Format, ...) \
{ \
	UE_CLOGF(Conditional, LogDMXProtocolBlueprintGraph, Verbosity, Format, ##__VA_ARGS__); \
}
