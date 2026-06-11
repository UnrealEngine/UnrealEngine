// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Colors/VerseColor.h"
#include "Temporary.Diagnostics.log.gen.h"
#include "Temporary.Diagnostics.log_channel.gen.h"
#include "Temporary.Diagnostics.log_level.gen.h"
#include "VerseString.h"

template<typename ObjectType>
class TNonNullPtr;
class UObject;

namespace verse
{
	class message;
	class diagnostic;
}

namespace DiagnosticUtils
{
	void Print(verse::string const& Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color);
	void Print(TNonNullPtr<verse::message> Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color, const UObject* WorldContext);
}

namespace verse
{
	class log_channel : public UObject
	{
		LOG_CHANNEL_BODY()
	};

	class log : public UObject
	{
		LOG_BODY()
	public:
		// Verse API
		void PrivatePrintImpl(verse::string const& Message, Elog_level Level);
		void PrintCallStack(TOptional<Elog_level> const& Level);
		TVal<verse::subtype<verse::log_channel>> Channel{ EDefaultConstructNativeType::UnsafeDoNotUse };
		TVal<Elog_level> DefaultLevel;
		TVal<double> Duration;
		TVal<verse::color> Color;
	};
}