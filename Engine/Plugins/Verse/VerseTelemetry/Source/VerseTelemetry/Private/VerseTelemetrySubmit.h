// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "Templates/NonNullPointer.h"
#include "VerseString.h"
#include "VerseTelemetryRecord.h"
#include "VerseType.h"

namespace verse
{
	class telemetry_attribute;
	class telemetry_channel;
	class telemetry_scope;
}

namespace UE::VerseTelemetry::Private
{
	/**
	 * Captures a measurement from Verse types, stamped with the current time.
	 * The caller fills in the instrument-specific fields: Value, and the severity for events.
	 */
	FVerseTelemetryRecord MakeRecord(
		EVerseTelemetryInstrument Instrument,
		const verse::subtype<verse::telemetry_channel>& Channel,
		const verse::telemetry_scope& Scope,
		const TOptional<TArray<TNonNullPtr<verse::telemetry_attribute>>>& Attributes);

	/**
	 * Sends a record to UVerseTelemetrySubsystem's sinks once the current Verse transaction commits.
	 * The record is dropped if the transaction rolls back.
	 * @return The record as OTLP/JSON, for Verse to echo to the log
	 */
	verse::string SubmitRecord(FVerseTelemetryRecord&& Record);

	// Sends a record to UVerseTelemetrySubsystem's sinks immediately
	void DispatchToSinks(const FVerseTelemetryRecord& Record);
}
