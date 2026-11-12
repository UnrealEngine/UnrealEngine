// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Diagnostics/DiagnosticsLog.h"
#include "Telemetry.telemetry_channel.gen.h"

namespace verse
{
	class telemetry_channel : public log_channel
	{
		TELEMETRY_CHANNEL_BODY()
	};
} // namespace verse
