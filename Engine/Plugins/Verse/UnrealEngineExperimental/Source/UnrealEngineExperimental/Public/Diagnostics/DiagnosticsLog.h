// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Colors/VerseColor.h"
#include "VerseValue.h"
#include "Temporary.Diagnostics.log.gen.h"
#include "Temporary.Diagnostics.log_channel.gen.h"
#include "Temporary.Diagnostics.log_level.gen.h"
#include "VerseString.h"

template<typename ObjectType>
class TNonNullPtr;
struct FLogCategoryBase;
class UObject;

namespace verse
{
	class message;
	class diagnostic;
}

namespace DiagnosticUtils
{
#if WITH_DEV_AUTOMATION_TESTS
	UNREALENGINEEXPERIMENTAL_API FLogCategoryBase& GetVersePrintLogCategoryForTests();
#endif

	void Print(verse::string const& Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color);
	void Print(TNonNullPtr<verse::message> Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color, const UObject* WorldContext);
	void CachePrintStringDefaultDuration();

	/**
	 * Selects the object that owns Visual Logger output at the time the output is recorded.
	 * @param ContextOwner The object given as explicit context, may be null
	 * @param FallbackOwner The world context of the content scope, may be null
	 * @return ContextOwner, or FallbackOwner when ContextOwner is null or has no world
	 */
	const UObject* ResolveVisualLogOwner(const UObject* ContextOwner, const UObject* FallbackOwner);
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
		void PrivatePrintWithContextImpl(verse::string const& Message, Elog_level Level, TOptional<FVerseValue> const& ContextObject);
		void PrintCallStack(TOptional<Elog_level> const& Level);
		TVal<verse::subtype<verse::log_channel>> Channel{ EDefaultConstructNativeType::UnsafeDoNotUse };
		TVal<Elog_level> DefaultLevel;
		TVal<double> Duration;
		TVal<verse::color> Color;

	private:
		/**
		 * Prints Message. The Visual Logger output exists only when Verse.Diagnostics.UseVLOG is set.
		 * When ExplicitLogOwner is set, it owns the Visual Logger output instead of the world context of the active content scope.
		 * The world context of the active content scope owns the output when ExplicitLogOwner has no world at the time the output is recorded.
		 */
		void PrintInternal(verse::string const& Message, Elog_level Level, const UObject* ExplicitLogOwner);
	};
}