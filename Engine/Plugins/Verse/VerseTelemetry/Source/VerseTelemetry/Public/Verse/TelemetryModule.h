// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "VerseType.h"
#include "VerseTelemetry.gen.h"

namespace verse
{
	class player;
	class telemetry_channel;
	class telemetry_counter;
	class telemetry_event;
	class telemetry_gauge;
	class telemetry_histogram;
	class telemetry_scope;
	class telemetry_updown_counter;

	namespace Telemetry
	{
		TNonNullPtr<verse::telemetry_scope> PlayerScope(TNonNullPtr<verse::player> Player);

		TNonNullPtr<verse::telemetry_counter> MakeTelemetryCounter(verse::subtype<verse::telemetry_channel> Channel);
		TNonNullPtr<verse::telemetry_updown_counter> MakeTelemetryUpDownCounter(verse::subtype<verse::telemetry_channel> Channel);
		TNonNullPtr<verse::telemetry_gauge> MakeTelemetryGauge(verse::subtype<verse::telemetry_channel> Channel);
		TNonNullPtr<verse::telemetry_histogram> MakeTelemetryHistogram(verse::subtype<verse::telemetry_channel> Channel);
		TNonNullPtr<verse::telemetry_event> MakeTelemetryEvent(verse::subtype<verse::telemetry_channel> Channel);
	}
} // namespace verse
