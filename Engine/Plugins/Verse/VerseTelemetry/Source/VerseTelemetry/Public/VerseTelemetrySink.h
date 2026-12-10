// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "UObject/Object.h"
#include "VerseTelemetrySink.generated.h"

struct FVerseTelemetryRecord;

/**
 * Destination for Verse telemetry measurements.
 * Subclasses are listed in UVerseTelemetrySettings::Sinks, and UVerseTelemetrySubsystem creates one instance of each when the engine starts.
 */
UCLASS(MinimalAPI, Abstract)
class UVerseTelemetrySink : public UObject
{
	GENERATED_BODY()

public:

	/**
	 * Called when the sink is added to the subsystem, before any measurements are recorded. A sink that is removed and added again is
	 * initialized again, after Deinitialize, and must record as a newly added sink would.
	 */
	virtual void Initialize() {}

	/**
	 * Called when the sink is removed from the subsystem, or the subsystem shuts down. No measurements are recorded afterwards unless the
	 * sink is added again, so anything buffered should be written out.
	 */
	virtual void Deinitialize() {}

	/**
	 * Called on the game thread for each measurement once the Verse transaction that made it has committed.
	 * Measurements made in a transaction that rolls back are never recorded.
	 */
	virtual void RecordTelemetry(const FVerseTelemetryRecord& Record) PURE_VIRTUAL(UVerseTelemetrySink::RecordTelemetry, );

	// Writes out any buffered measurements
	virtual void Flush() {}

	/**
	 * Called when the process starts recording for another game, eg a dedicated server being reused for a new match.
	 * Output from the new session must be kept separate from earlier sessions, which may still be being uploaded.
	 * The first session begins implicitly after Initialize. This may be called without a preceding EndSession, in which case the current
	 * session should be ended first.
	 * @param SessionId	Caller-defined identifier for the session, eg a match ID. May be empty.
	 */
	virtual void BeginSession(FStringView SessionId) {}

	/**
	 * Called when the current session ends. Anything buffered should be written out, as the session's output may be moved or uploaded afterwards.
	 * Measurements recorded before the next BeginSession may be discarded.
	 */
	virtual void EndSession() {}
};
