// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Verse/TelemetryModule.h"
#include "Colors/VerseColor.h"
#include "Diagnostics/DiagnosticsLog.h"
#include "Math/Color.h"
#include "Verse/TelemetryChannel.h"
#include "Verse/TelemetryCounter.h"
#include "Verse/TelemetryEvent.h"
#include "Verse/TelemetryGauge.h"
#include "Verse/TelemetryHistogram.h"
#include "Verse/TelemetryScope.h"
#include "Verse/TelemetryUpDownCounter.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseVM/VVMInstantiationContext.h"

#include "VerseTelemetry.gen.ipp"

namespace UE::VerseTelemetry::Private
{
	/**
	 * Creates an object as a Verse constructor would. Class field defaults and module-scope constants must get the same name on the
	 * content worker and the server, which NAME_None doesn't guarantee.
	 */
	template<typename ObjectType>
	TNonNullPtr<ObjectType> NewInstantiatedObject()
	{
		UClass* const Class = ObjectType::StaticClass();
		UObject* const Outer = verse::GetInstantiationOuter();
		const EObjectFlags Flags = verse::GetInstantiationFlags();

		FName Name = NAME_None;
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
		if (EnumHasAnyFlags(Flags, RF_DefaultSubObject) || ::Verse::FInstantiationScope::Get().bModuleTopLevel)
		{
			Name = ::Verse::MakeUniqueObjectNameForDefaultSubObject(Outer, Class);
		}
#endif

		return NewObject<ObjectType>(Outer, Class, Name, Flags);
	}

	/**
	 * Native so that the Make*Telemetry* factories can be <converges>, which Verse requires of a call that initializes a class field
	 * or module-scope constant. Builds what log{ Channel := Channel } would, so every field of the log, including those with Verse
	 * defaults, is set here. The level is Normal so the TLM echo is visible in the Verse log without raising LogVerse's verbosity.
	 */
	template<typename InstrumentType>
	TNonNullPtr<InstrumentType> MakeInstrument(const verse::subtype<verse::telemetry_channel>& Channel)
	{
		TNonNullPtr<verse::log> Logger = NewInstantiatedObject<verse::log>();
		Logger->Channel.Init(verse::subtype<verse::log_channel>(Channel), Logger);
		Logger->DefaultLevel.Init(Elog_level::Normal, Logger);
		Logger->Color.Init(verse::Colors::ToColor(FLinearColor::White), Logger);
		Logger->Duration.Init(-1.0, Logger);

		TNonNullPtr<InstrumentType> Instrument = NewInstantiatedObject<InstrumentType>();
		Instrument->Channel.Init(Channel, Instrument);
		Instrument->Logger.Init(Logger, Instrument);
		return Instrument;
	}
}

namespace verse
{
	namespace Telemetry
	{
		TNonNullPtr<verse::telemetry_scope> PlayerScope(TNonNullPtr<verse::player> Player)
		{
			// TODO: update once the PPID API is available
			verse::telemetry_scope* CreatedPlayerScope = NewObject<verse::telemetry_scope>();
			CreatedPlayerScope->Kind.Init(FUtf8StringViewToVerseString("player"), CreatedPlayerScope);
			CreatedPlayerScope->Id.Init(FUtf8StringViewToVerseString("ppid_unresolved"), CreatedPlayerScope);

			return CreatedPlayerScope;
		}

		TNonNullPtr<verse::telemetry_counter> MakeTelemetryCounter(verse::subtype<verse::telemetry_channel> Channel)
		{
			return UE::VerseTelemetry::Private::MakeInstrument<verse::telemetry_counter>(Channel);
		}

		TNonNullPtr<verse::telemetry_updown_counter> MakeTelemetryUpDownCounter(verse::subtype<verse::telemetry_channel> Channel)
		{
			return UE::VerseTelemetry::Private::MakeInstrument<verse::telemetry_updown_counter>(Channel);
		}

		TNonNullPtr<verse::telemetry_gauge> MakeTelemetryGauge(verse::subtype<verse::telemetry_channel> Channel)
		{
			return UE::VerseTelemetry::Private::MakeInstrument<verse::telemetry_gauge>(Channel);
		}

		TNonNullPtr<verse::telemetry_histogram> MakeTelemetryHistogram(verse::subtype<verse::telemetry_channel> Channel)
		{
			return UE::VerseTelemetry::Private::MakeInstrument<verse::telemetry_histogram>(Channel);
		}

		TNonNullPtr<verse::telemetry_event> MakeTelemetryEvent(verse::subtype<verse::telemetry_channel> Channel)
		{
			return UE::VerseTelemetry::Private::MakeInstrument<verse::telemetry_event>(Channel);
		}
	}
}
