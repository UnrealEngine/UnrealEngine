// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verse/TelemetryEvent.h"
#include "Diagnostics/DiagnosticsLog.h"
#include "OpenTelemetry/OTelLogUtils.h"
#include "Verse/TelemetryChannel.h"
#include "Verse/TelemetryScope.h"
#include "VerseTelemetrySubmit.h"
#include "Telemetry.telemetry_event.gen.ipp"

namespace verse
{
	verse::string telemetry_event::Submit(TNonNullPtr<verse::telemetry_scope> Scope,
		TOptional<TArray<TNonNullPtr<verse::telemetry_attribute>>> const& Attributes) const
	{
		using namespace UE::VerseTelemetry::Private;

		// Emit() prints at the Logger's default level, so that is the event's severity
		const Elog_level EventLogLevel = Logger->DefaultLevel.Get();

		FVerseTelemetryRecord Record = MakeRecord(EVerseTelemetryInstrument::Event, Channel, *Scope, Attributes);
		Record.SeverityNumber = UE::OpenTelemetry::ConvertVerseLogLevelToSeverityNumber(EventLogLevel);
		Record.SeverityText = UE::OpenTelemetry::ConvertVerseLogLevel(EventLogLevel);

		return SubmitRecord(MoveTemp(Record));
	}
}
