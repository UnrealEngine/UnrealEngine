// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "VerseField.h"
#include "VerseString.h"
#include "VerseType.h"
#include "Telemetry.telemetry_updown_counter.gen.h"

namespace verse
{
	class log;
	class telemetry_attribute;
	class telemetry_channel;
	class telemetry_scope;
	
	class telemetry_updown_counter : public UObject
	{
		TELEMETRY_UPDOWN_COUNTER_BODY()

	public:
		
		// Verse API
		verse::string Submit(TNonNullPtr<verse::telemetry_scope> Scope, int64 Delta, TOptional<TArray<TNonNullPtr<verse::telemetry_attribute>>> const& Attributes) const;
		TVal<verse::subtype<verse::telemetry_channel>> Channel{EDefaultConstructNativeType::UnsafeDoNotUse};
		TVal<TNonNullPtr<verse::log>> Logger{EDefaultConstructNonNullPtr::UnsafeDoNotUse};

	};
} // namespace verse
