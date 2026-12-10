// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Logging/LogCategory.h"

DECLARE_LOG_CATEGORY_EXTERN(LogTraceAnalyzer, Log, All);

#define LogTraceAnalyzerError(Format, ...) \
	{ \
		printf("Error: " Format "\n", ##__VA_ARGS__); \
		UE_LOGF(LogTraceAnalyzer, Error, Format, ##__VA_ARGS__); \
	}
#define LogTraceAnalyzerWarning(Format, ...) \
	{ \
		printf("Warning: " Format "\n", ##__VA_ARGS__); \
		UE_LOGF(LogTraceAnalyzer, Warning, Format, ##__VA_ARGS__); \
	}
#define LogTraceAnalyzerMessage(Format, ...) \
	{ \
		printf("" Format "\n", ##__VA_ARGS__); \
		UE_LOGF(LogTraceAnalyzer, Log, Format, ##__VA_ARGS__); \
	}
