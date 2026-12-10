// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
