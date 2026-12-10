// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Diagnostics/DiagnosticsLog.h"

// Utilities for working with UE/Verse logging and mapping to OpenTelemetry types
namespace UE::OpenTelemetry
{
	// Converts a Verse log level to an OpenTelemetry equivalent. eg `Elog_level::Warning` produces the string "WARNING".
	FString ConvertVerseLogLevel(Elog_level InLogLevel);

	// Converts a Verse log level to the equivalent OpenTelemetry SeverityNumber, consistent with ConvertVerseLogLevel. eg `Elog_level::Warning` produces 13 (WARN).
	int32 ConvertVerseLogLevelToSeverityNumber(Elog_level InLogLevel);
}
