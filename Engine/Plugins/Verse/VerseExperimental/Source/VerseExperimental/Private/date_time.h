// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "VerseExperimental.date_time.gen.h"
#include "VerseExperimental.date_parts.gen.h"
#include "VerseExperimental.time_of_day_parts.gen.h"

namespace verse
{
struct date_time
{
	DATE_TIME_BODY()
	int64 Ticks;
};

struct date_parts
{
	DATE_PARTS_BODY()
		int64 Year;
	int64 Month;
	int64 Day;
};

struct time_of_day_parts
{
	TIME_OF_DAY_PARTS_BODY()
		int64 Hours;
	int64 Minutes;
	int64 Seconds;
	int64 Milliseconds;
	int64 Microseconds;
	int64 Nanoseconds;
};
}
