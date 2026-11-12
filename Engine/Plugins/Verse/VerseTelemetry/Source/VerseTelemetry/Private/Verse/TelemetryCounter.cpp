// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verse/TelemetryCounter.h"
#include "Verse/TelemetryChannel.h"
#include "Verse/TelemetryScope.h"
#include "VerseTelemetrySubmit.h"
#include "Telemetry.telemetry_counter.gen.ipp"

namespace verse
{
	verse::string telemetry_counter::Submit(TNonNullPtr<verse::telemetry_scope> Scope, int64 Delta,
		TOptional<TArray<TNonNullPtr<verse::telemetry_attribute>>> const& Attributes) const
	{
		using namespace UE::VerseTelemetry::Private;

		FVerseTelemetryRecord Record = MakeRecord(EVerseTelemetryInstrument::Counter, Channel, *Scope, Attributes);
		Record.Value.Emplace<int64>(Delta);

		return SubmitRecord(MoveTemp(Record));
	}
}
