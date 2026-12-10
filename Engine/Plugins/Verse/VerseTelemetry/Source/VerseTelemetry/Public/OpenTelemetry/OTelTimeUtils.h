// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
