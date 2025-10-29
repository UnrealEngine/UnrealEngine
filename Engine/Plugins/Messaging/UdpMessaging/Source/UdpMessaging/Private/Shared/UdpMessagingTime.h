// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/PlatformTime.h"
#include "Misc/Timespan.h"


/** Thin wrapper to help migrate from FDateTime to FPlatformTime::Seconds for relative measurements. */
struct FUdpMessagingTime
{
	double RawValue = std::numeric_limits<double>::lowest();

	static FUdpMessagingTime Now()
	{
		return { .RawValue = FPlatformTime::Seconds() };
	}

	FTimespan operator-(FUdpMessagingTime Other) const
	{
		return FTimespan::FromSeconds(RawValue - Other.RawValue);
	}

	auto operator+(FUdpMessagingTime Other) const = delete;
	auto operator+=(FUdpMessagingTime Other) const = delete;

	FUdpMessagingTime operator-(FTimespan Other) const
	{
		return { .RawValue = RawValue - Other.GetTotalSeconds() };
	}

	FUdpMessagingTime operator+(FTimespan Other) const
	{
		return { .RawValue = RawValue + Other.GetTotalSeconds() };
	}

#if 0 // Enable some day when all our target toolchains support it.
	/** Consistent compiler generated default comparison operations based on RawValue. */
	friend auto operator<=>(FUdpMessagingTime, FUdpMessagingTime) = default;
#else
	bool operator==(FUdpMessagingTime Other) const { return RawValue == Other.RawValue; }
	bool operator!=(FUdpMessagingTime Other) const { return RawValue != Other.RawValue; }
	bool operator>(FUdpMessagingTime Other) const { return RawValue > Other.RawValue; }
	bool operator>=(FUdpMessagingTime Other) const { return RawValue >= Other.RawValue; }
	bool operator<(FUdpMessagingTime Other) const { return RawValue < Other.RawValue; }
	bool operator<=(FUdpMessagingTime Other) const { return RawValue <= Other.RawValue; }
#endif
};
