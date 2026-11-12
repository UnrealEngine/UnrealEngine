// Copyright Epic Games, Inc. All Rights Reserved.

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
