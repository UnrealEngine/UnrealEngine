// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/DateTime.h"

// Utility functions for converting from UE or Verse types to corresponding OpenTelemetry types
namespace UE::OpenTelemetry
{
	// Converts a specified DateTime into a Unix timestamp (with nanosecond precision).
	int64 DateTimeToUnixNano(const FDateTime& InDateTime);
	
	// Gets the current date and time as a Unix timestamp (with nanosecond precision).
	int64 DateTimeNowToUnixNano();
}
