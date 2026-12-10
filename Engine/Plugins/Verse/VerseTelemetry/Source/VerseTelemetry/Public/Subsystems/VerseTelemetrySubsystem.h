// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/NotNull.h"
#include "Subsystems/EngineSubsystem.h"
#include "Templates/SharedPointer.h"
#include "VerseTelemetryRecord.h"
#include "VerseTelemetrySink.h"
#include "VerseTelemetrySubsystem.generated.h"

#define UE_API VERSETELEMETRY_API

/**
 * Owns the telemetry sinks listed in UVerseTelemetrySettings and routes each Verse telemetry measurement to them.
 */
UCLASS(MinimalAPI)
class UVerseTelemetrySubsystem : public UEngineSubsystem
{
	GENERATED_BODY()

public:

	//~ Begin USubsystem
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~ End USubsystem

	// Sends a record to every sink. If there are no sinks, the record is discarded and a warning is logged the first time.
	UE_API void RecordTelemetry(const FVerseTelemetryRecord& Record);

	/**
	 * Adds a sink alongside those from UVerseTelemetrySettings, and initializes it. Does nothing if the sink was already added.
	 * The sink starts in its own implicit first session, and joins the subsystem's sessions from the next BeginSession.
	 * The subsystem keeps the sink alive until RemoveSink, or until the subsystem shuts down and deinitializes it.
	 */
	UE_API void AddSink(TNotNull<UVerseTelemetrySink*> Sink);

	// Deinitializes and removes a sink added by AddSink or created from the settings. Does nothing if the sink isn't in use.
	UE_API void RemoveSink(TNotNull<UVerseTelemetrySink*> Sink);

	/**
	 * Sets an OpenTelemetry resource attribute, describing the entity producing telemetry, on every record made from now on.
	 * Replaces any attribute with the same key. Records already made keep the attributes they were made with.
	 * service.name can't be set here: use SetOverrideServiceName. session.environment is kept up to date by the subsystem.
	 */
	UE_API void SetResourceAttribute(const FString& Key, const FVerseTelemetryAttributeValue& Value);

	/**
	 * Sets the session.environment resource attribute to the Verse session's environment (edit, private or live), as Verse's
	 * session.Environment() returns it. Called as each record is made, since the game may only set the environment after the
	 * session begins. The attribute is left out until the environment is set, eg in the editor.
	 */
	void UpdateSessionEnvironmentAttribute();

	// Removes every attribute set by SetResourceAttribute, for records made from now on
	UE_API void ClearResourceAttributes();

	// The resource attributes for new records. Shared with the records themselves, so it is replaced rather than modified.
	TSharedRef<const TArray<FVerseTelemetryAttribute>> GetResourceAttributes() const { return ResourceAttributes; }

	// Writes out measurements buffered by every sink
	UE_API void Flush();

	/**
	 * Starts a new session on every sink, ending the current one if EndSession has not been called.
	 * Call this when the process is reused for another game, eg a recycled dedicated server, so that each game's telemetry is kept separate.
	 * The first session begins when the subsystem is initialized.
	 * @param SessionId	Optional identifier for the session, eg a match ID, that sinks may use to name its output. Sinks keep each session
	 *					separate whether or not one is given.
	 */
	UE_API void BeginSession(FStringView SessionId = {});

	/**
	 * Ends the current session on every sink, writing out anything buffered so that the session's output can be moved or uploaded.
	 * Measurements recorded before the next BeginSession may be discarded.
	 */
	UE_API void EndSession();

	// Gets the first sink of the given class, or nullptr if it is not in use
	template <typename SinkType>
	SinkType* FindSink() const
	{
		for (UVerseTelemetrySink* Sink : Sinks)
		{
			if (SinkType* TypedSink = Cast<SinkType>(Sink))
			{
				return TypedSink;
			}
		}

		return nullptr;
	}

	/* Set the runtime override for the service name outputted to telemetry logs. This being set to an empty string will clear the override. */
	void SetOverrideServiceName(const FString& InServiceName) { OverrideServiceName = InServiceName; }

	/* Runtime override for the service name outputted to telemetry logs. */
	FString GetOverrideServiceName() const { return OverrideServiceName; }

	/* Set the runtime override for the instrumentation scope name outputted to telemetry logs. This being set to an empty string will clear the override. */
	void SetOverrideScopeName(const FString& InInstrumentationScopeName) { OverrideInstrumentationScopeName = InInstrumentationScopeName; }

	/* Runtime override for the instrumentation scope name outputted to telemetry logs. */
	FString GetOverrideScopeName() const { return OverrideInstrumentationScopeName; }

private:

	UPROPERTY(Transient)
	TArray<TObjectPtr<UVerseTelemetrySink>> Sinks;

	FString OverrideServiceName;
	FString OverrideInstrumentationScopeName;

	TSharedRef<const TArray<FVerseTelemetryAttribute>> ResourceAttributes = MakeShared<TArray<FVerseTelemetryAttribute>>();

	bool bHasWarnedNoSinks = false;

};

#undef UE_API
