// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseField.h"
#include "VerseString.h"
#include "Telemetry.telemetry_scope.gen.h"

namespace verse
{
	class telemetry_scope : public UObject
	{
		TELEMETRY_SCOPE_BODY()
		
	public:
		TVal<verse::string> Kind;
		TVal<verse::string> Id;
	};
} // namespace verse
