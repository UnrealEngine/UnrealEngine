// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Guid.h"
#include "Misc/TVariant.h"
#include "Templates/SharedPointer.h"

// The kind of Verse telemetry instrument that produced a record
enum class EVerseTelemetryInstrument : uint8
{
	Counter,
	UpDownCounter,
	Gauge,
	Histogram,
	Event,
};

// Measured value of a record. Counters carry an int64, gauges and histograms a double, and events have no value.
using FVerseTelemetryValue = TVariant<FEmptyVariantState, int64, double>;

using FVerseTelemetryAttributeValue = TVariant<FString, int64, double>;

// A typed attribute (dimension) attached to a measurement
struct FVerseTelemetryAttribute
{
	FString Key;
	FVerseTelemetryAttributeValue Value;
};

/**
 * A single committed telemetry measurement, captured from a Verse instrument.
 * Holds no Verse or UObject references, so sinks may retain or copy it freely.
 */
struct FVerseTelemetryRecord
{
	EVerseTelemetryInstrument Instrument = EVerseTelemetryInstrument::Counter;

	// Verse path of the telemetry_channel subclass that names the instrument
	FString InstrumentName;

	// Time the measurement was made, as a Unix timestamp in nanoseconds
	int64 TimeUnixNano = 0;

	FVerseTelemetryValue Value;

	// Recording grain of the measurement, from the Verse telemetry_scope
	FString ScopeKind;
	FString ScopeId;

	// Caller-supplied attributes, in the order they were given
	TArray<FVerseTelemetryAttribute> Attributes;

	// OpenTelemetry severity of an event. Unused by other instruments. Zero or empty leaves the field out of the output.
	int32 SeverityNumber = 0;
	FString SeverityText;

	/**
	 * Unique id of an event, written as the log.record.uid attribute so consumers can deduplicate events ingested more than once.
	 * Assigned when the Verse transaction commits, so it is invalid in the OTLP/JSON that SubmitRecord returns for the Verse log.
	 */
	FGuid LogRecordUid;

	// OpenTelemetry service.name resource attribute, resolved when the measurement was made
	FString ServiceName;

	// Other OpenTelemetry resource attributes, from UVerseTelemetrySubsystem when the measurement was made. Shared between records
	// and never modified. May be null.
	TSharedPtr<const TArray<FVerseTelemetryAttribute>> ResourceAttributes;

	// OpenTelemetry instrumentation scope name, resolved when the measurement was made
	FString InstrumentationScopeName;
};
