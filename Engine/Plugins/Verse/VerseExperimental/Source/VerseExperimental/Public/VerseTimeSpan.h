// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
