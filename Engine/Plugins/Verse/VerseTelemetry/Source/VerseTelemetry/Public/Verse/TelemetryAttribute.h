// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "VerseField.h"
#include "VerseString.h"
#include "Verse/TelemetryTypes.h"
#include "Telemetry.telemetry_attribute.gen.h"

namespace verse
{
	class telemetry_attribute : public UObject
	{
		TELEMETRY_ATTRIBUTE_BODY()

	public:

		TVal<verse::string> Key;
		TVal<verse::string> Value;
		TVal<Etelemetry_attribute_kind> Kind;
	};
} // namespace verse
