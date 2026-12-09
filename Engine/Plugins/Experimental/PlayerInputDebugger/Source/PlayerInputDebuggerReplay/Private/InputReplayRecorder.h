// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "InputReplayRecordingMessageHandler.h"
#include "InputReplayTypes.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class FArchive;

/**
 * Records every platform input event reaching the application into a JSON
 * Lines file, streaming and flushing as it goes so the recording survives a
 * crash mid-session.
 *
 * The event source is input-thread aware and re-armed on the fly:
 *
 *  - Input thread RUNNING ("pipeline" source): two FAsyncInputConsumer
 *    instances are registered with FGenericPlatformInputPump (one per
 *    channel - the pump dedups registrations by consumer object, so one
 *    object cannot serve both). Events arrive with producer-side timestamps
 *    captured at enqueue, giving sub-frame arrival accuracy with zero
 *    involvement in the message-handler chain.
 *
 *  - Input thread STOPPED ("direct" source): the pump has no producer, so an
 *    FInputReplayRecordingMessageHandler wrapper is installed around the
 *    current handler. It stamps the same event records at call time.
 *
 * Tick() polls FInputThread::IsRunning() and switches sources when the state
 * changes (the CVar's OnChanged callback is single-slot and owned by
 * FInputThread - it must not be hooked).
 *
 * Threading contract: everything here runs on the game thread. Both sources
 * deliver on it - the pipeline consumers because Tick() drains them there,
 * the wrapper because platform message pumping and (thread-off) device
 * polling are game-thread activities. The pending-event lock is deliberate
 * redundancy for that assumption, not a license to call the sink off-thread:
 * it turns a violated assumption into an ordering oddity instead of memory
 * corruption.
 */
class FInputReplayRecorder final : public IInputReplayRawEventSink
{
public:
	FInputReplayRecorder() = default;
	virtual ~FInputReplayRecorder() override;

	FInputReplayRecorder(const FInputReplayRecorder&) = delete;
	FInputReplayRecorder& operator=(const FInputReplayRecorder&) = delete;

	/**
	 * Begins recording. With bWriteToFile the events are serialized to FilePath
	 * on this machine's disk; without it (streaming mode) no file is opened -
	 * FilePath is only a display label and the events reach a consumer via
	 * OnEventCaptured, to be written elsewhere (e.g. streamed to a desktop tool).
	 * Returns false (with OutError set) when the file or input source cannot be set up.
	 */
	bool Start(const FString& FilePath, bool bWriteToFile, FString& OutError);

	/** The recording's header (build/platform/display/input-thread state), captured at Start. */
	const FInputReplayFileHeader& GetHeader() const
	{
		return RecordingHeader;
	}

	/** Stops recording, drains any queued events, and closes the file. Safe to call when idle. */
	void Stop();

	bool IsRecording() const
	{
		return bRecording;
	}

	/** Game-thread per-frame pump: watches the input-thread mode, drains pipeline consumers, serializes and flushes. */
	void Tick();

	int32 GetEventCount() const
	{
		return EventCount;
	}

	double GetElapsedSeconds() const;

	bool IsPipelineSourceActive() const
	{
		return bPipelineSourceActive;
	}

	const FString& GetFilePath() const
	{
		return FilePath;
	}

	/** The direct-mode wrapper when installed; the service uses it to toggle consume-real-input during exclusive playback. */
	TSharedPtr<FInputReplayRecordingMessageHandler> GetDirectWrapper() const
	{
		return WrapperHandler;
	}

	/** Fired (game thread) for every captured event; the service forwards these to the live event feed. */
	FOnInputReplayEvent OnEventCaptured;

	// IInputReplayRawEventSink
	virtual void RecordRawInputEvent(const FGenericPlatformInputEvent& Event, const TOptional<FVector2D>& CursorSnapshot) override;

private:
	class FPipelineConsumer;

	void ArmSource();
	void DisarmSource();
	void ArmPipelineSource();
	void DisarmPipelineSource();
	void ArmDirectSource();
	void DisarmDirectSource();

	/** Serialize pending events to the archive and flush. */
	void WritePendingEvents();

	uint64 StartCycles = 0;

	FString FilePath;

	TUniquePtr<FArchive> FileWriter;

	int32 EventCount = 0;

	/** FPlatformTime::Seconds of the last file flush; throttles console-storage flushes. */
	double LastFlushSeconds = 0.0;

	/** True while serialized bytes have been written but not yet flushed; drives the periodic flush even on idle frames. */
	bool bHasUnflushedBytes = false;

	FInputReplayFileHeader RecordingHeader;

	bool bWriteToFile = true;

	bool bRecording = false;

	bool bPipelineSourceActive = false;

	/** False when the last ArmSource attempt failed (e.g. platform application briefly unavailable); Tick retries. */
	bool bSourceArmed = false;

	TSharedPtr<FPipelineConsumer> PlatformConsumer;
	TSharedPtr<FPipelineConsumer> GameConsumer;

	/**
	 * Consumers retired by DisarmPipelineSource. A producer that pinned one
	 * before UnregisterConsumer can still be mid-enqueue, and dropping our
	 * reference then would let the input thread destroy a queue holding
	 * window-carrying events off the game thread (the FGenericWindow
	 * thread-affinity invariant in GenericPlatformInputEvent.h). Tick drains
	 * each parked consumer and releases it once no other reference remains.
	 */
	TArray<TSharedPtr<FPipelineConsumer>> PendingConsumerRelease;

	/** True only while Tick drains PendingConsumerRelease; RecordRawInputEvent uses it to discard stragglers that predate the current recording. */
	bool bDrainingRetiredConsumers = false;

	TSharedPtr<FInputReplayRecordingMessageHandler> WrapperHandler;

	FCriticalSection PendingEventsLock;
	TArray<FInputReplayEvent> PendingEvents;
};
