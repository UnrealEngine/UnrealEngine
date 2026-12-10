// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"
#include "CoreTypes.h"

struct FVerseTelemetryRecord;

// Utilities for building OTLP/JSON payloads (https://opentelemetry.io/docs/specs/otlp/#json-protobuf-encoding) from Verse telemetry records.
// Each payload is a complete Export*ServiceRequest, so every record can be ingested independently.
namespace UE::OpenTelemetry
{
	// Resource attribute key for the record's ServiceName
	inline constexpr const TCHAR* ServiceNameAttributeKey = TEXT("service.name");

	/**
	 * Serializes a record to a condensed, single-line OTLP/JSON export request, without any state from earlier records.
	 * Counters and up/down counters become delta sums, gauges become gauges, histograms become single-sample exponential histograms,
	 * and events become log records identified by an event name. Points have no start time.
	 * A caller attribute with a key the serializer writes itself (see IsReservedAttributeKey) is dropped, and a repeated key takes the
	 * last value given.
	 * Use FOtlpSessionSerializer for output that records are aggregated from, such as a file.
	 * @return The request, or an empty string if the record can't be represented in OTLP, such as a histogram sample that isn't finite
	 */
	VERSETELEMETRY_API FUtf8String ToOtlpJson(const FVerseTelemetryRecord& Record);

	// Whether a measurement attribute has a key the serializer writes itself (telemetry_scope.kind, telemetry_scope.id or
	// log.record.uid), so the attribute is left out of the output
	[[nodiscard]] VERSETELEMETRY_API bool IsReservedAttributeKey(FStringView Key);

	/**
	 * Converts an instrument's Verse path to a valid OpenTelemetry instrument name: a letter, then up to 254 of [A-Za-z0-9_.-/].
	 * The leading slash is dropped, '@' becomes "_at_", any other invalid character becomes '_', and a 'v' is prepended if the name
	 * would not start with a letter. A hash of the full path is appended, so that distinct Verse paths keep distinct names, when a 'v'
	 * was prepended, when the domain already contains "_at_", or when the name is truncated to the length limit.
	 * eg "/creator@example.com/Module/kills_channel" becomes "creator_at_example.com/Module/kills_channel", and
	 * "/123gamer@example.com/Module/kills_channel" becomes "v123gamer_at_example.com/Module/kills_channel_" followed by 8 hex digits.
	 */
	[[nodiscard]] VERSETELEMETRY_API FString MakeInstrumentName(FStringView VersePath);

	/**
	 * Serializes the records of one session to OTLP/JSON, tracking each series (an instrument and its attributes) across records:
	 * - Delta points start where the series' previous point ended, or at the session start for its first point.
	 * - Up/down counters are written as cumulative sums: a running total since the session start. Totals that go down are poorly
	 *   supported as deltas.
	 * - A point's time is moved 1ns past the series' previous point if needed, so no two points in a series share a timestamp,
	 *   which consumers would treat as duplicates.
	 * - Each instrument has a cardinality limit, as in the OTel SDK: once it has that many series in the session, a measurement with
	 *   an attribute set it hasn't seen yet is added to the instrument's overflow series instead, whose only attribute is
	 *   otel.metric.overflow = true. Its existing series carry on. This bounds the memory and the series an instrument with
	 *   unbounded attribute values, such as unique IDs, would take.
	 * Gauges and events need no state, and are written as by ToOtlpJson.
	 * Not thread safe.
	 */
	class FOtlpSessionSerializer
	{
	public:

		// The OTel SDK's default cardinality limit
		static constexpr int32 DefaultMaxSeriesPerInstrument = 2000;

		explicit FOtlpSessionSerializer(int32 InMaxSeriesPerInstrument = DefaultMaxSeriesPerInstrument)
			: MaxSeriesPerInstrument(InMaxSeriesPerInstrument)
		{
		}

		/**
		 * Forgets every series, starting a new session.
		 * @param InSessionStartUnixNano	Time the session started, as a Unix timestamp in nanoseconds. Each series' first point starts here.
		 */
		VERSETELEMETRY_API void BeginSession(int64 InSessionStartUnixNano);

		/**
		 * Serializes a record from the current session to a condensed, single-line OTLP/JSON export request.
		 * @return The request, or an empty string if the record can't be represented in OTLP, as with ToOtlpJson
		 */
		VERSETELEMETRY_API FUtf8String ToOtlpJson(const FVerseTelemetryRecord& Record);

	private:

		struct FSeriesState
		{
			// Start time of every point in a cumulative series
			int64 StartTimeUnixNano = 0;

			// Time of the series' latest point, where its next delta point starts
			int64 LastTimeUnixNano = 0;

			// Running total of a cumulative sum
			int64 Total = 0;
		};

		int64 SessionStartUnixNano = 0;

		int32 MaxSeriesPerInstrument = DefaultMaxSeriesPerInstrument;

		// Keyed by a canonical encoding of the instrument and its attributes
		TMap<FString, FSeriesState> SeriesStates;

		// Number of series each instrument has, not counting its overflow series, keyed by the instrument's part of the series key
		TMap<FString, int32> InstrumentSeriesCounts;
	};

	// Gets the service name for new records: the UVerseTelemetrySubsystem override, then the project setting, then the project name.
	VERSETELEMETRY_API FString ResolveServiceName();

	// Gets the instrumentation scope name for new records: the UVerseTelemetrySubsystem override, then the project setting, then the module's Verse path.
	VERSETELEMETRY_API FString ResolveInstrumentationScopeName();
}
