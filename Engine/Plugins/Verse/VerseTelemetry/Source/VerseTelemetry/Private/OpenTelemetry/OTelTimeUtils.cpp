// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenTelemetry/OTelTimeUtils.h"
#include "Misc/Timespan.h"

namespace UE::OpenTelemetry
{
	int64 DateTimeToUnixNano(const FDateTime& InDateTime)
	{
		// Work in ticks rather than ToUnixTimestampDecimal(), as a double cannot hold nanosecond precision for present-day timestamps
		return (InDateTime - FDateTime::FromUnixTimestamp(0)).GetTicks() * ETimespan::NanosecondsPerTick;
	}

	int64 DateTimeNowToUnixNano()
	{
		return DateTimeToUnixNano(FDateTime::UtcNow());
	}
}
