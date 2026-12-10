// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenTelemetry/OTelLogUtils.h"

namespace UE::OpenTelemetry
{
	FString ConvertVerseLogLevel(Elog_level InLogLevel)
	{
		switch (InLogLevel)
		{
		case Elog_level::Debug:
			return "TRACE";
			
		case Elog_level::Verbose:
			return "DEBUG";
			
		case Elog_level::Warning:
			return "WARNING";
			
		case Elog_level::Error:
			return "ERROR";
			
		case Elog_level::Normal:
		default:
			return "INFO";
		}
	}

	int32 ConvertVerseLogLevelToSeverityNumber(Elog_level InLogLevel)
	{
		switch (InLogLevel)
		{
		case Elog_level::Debug:
			return 1; // TRACE

		case Elog_level::Verbose:
			return 5; // DEBUG

		case Elog_level::Warning:
			return 13; // WARN

		case Elog_level::Error:
			return 17; // ERROR

		case Elog_level::Normal:
		default:
			return 9; // INFO
		}
	}
}
