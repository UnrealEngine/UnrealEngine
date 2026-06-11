// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "VerseExperimental.time_span.gen.h"

namespace verse {
struct time_span
{
	TIME_SPAN_BODY()

	time_span() = default;

	explicit time_span(int64 InTicks)
		: Ticks(InTicks)
	{
	}

	int64 Ticks;
};
}
