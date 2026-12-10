// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_TRACE_BASED_DEBUGGERS
#include "Containers/Ticker.h"
#include "HAL/Event.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Templates/SharedPointer.h"
#include "TraceDataRelayTransport.h"
#include <atomic>

#define UE_API TRACEBASEDDEBUGGERS_API

namespace UE::TraceBasedDebuggers
{
struct FDebuggerTransportCapabilities;
struct FRelayTraceDataWriter;
struct FStartRecordingCommandMessage;

DECLARE_MULTICAST_DELEGATE(FRecordingStateChangedDelegate)
DECLARE_MULTICAST_DELEGATE_OneParam(FRecordingStartFailedDelegate, const FText&)
DECLARE_DELEGATE_OneParam(FRelayTraceDataDelegate, FRelayTraceDataWriter&)
DECLARE_DELEGATE_RetVal(FTraceConnectionDetails, FExternalTraceConnectionStatusDelegate)
DECLARE_DELEGATE_RetVal(uint64, FExternalRelayBufferQueueSizeDelegate)

/** Recording elapsed time that any thread can read; only the owning runtime writes it, on the game thread. */
class FRecordingTimeSource
{
public:
	/** @return Seconds since the recording started, or unset outside an active recording. */
	TOptional<float> ReadTime() const
	{
		const float Time = ElapsedTime.load(std::memory_order_acquire);

		return Time >= 0.f ? TOptional<float>(Time) : TOptional<float>();
	}

private:
	friend class FRuntimeModule;
	std::atomic<float> ElapsedTime{-1.f};
};

class FRuntimeModule
{
#if NO_LOGGING
	typedef FNoLoggingCategory FLogCategoryAlias;
#else
	typedef FLogCategoryBase FLogCategoryAlias;
#endif

protected:
	FRuntimeModule() = delete;
	UE_API explicit FRuntimeModule(const FLogCategoryAlias& InLogCategory, const FGuid& InDebuggerTypeID);

	/** The owner must stop recording before destruction, while its stop hooks are still available. */
	UE_API virtual ~FRuntimeModule();

	/**
	 * Parses the command line arguments for <AutoRecordCommand>, if set, then start recording if the command is found.
	 * @return Whether the recording was started.
	 */
	UE_API bool TryRecordOnStartup();

public:
	/**
	 * Starts a recording by starting a Trace session. It will stop any existing trace session.
	 * Game thread only: a call from another thread is ignored.
	 * @param Args : Arguments array usually provided by the commandline. Used to determine if we want to record to file or a local trace server.
	 * Available options are:
	 * - "" (default): trace to file using GenerateRecordingFileName
	 * - "File": trace to file using GenerateRecordingFileName
	 * - "-tracefile [FILENAME]": trace to file using either the optional [FILENAME] or GenerateRecordingFileName
	 * - "Server [ADDRESS]": trace server using either the optional [ADDRESS] or local host (i.e., "127.0.0.1")
	 * - "-tracehost [ADDRESS]": trace server using either the optional [ADDRESS] or local host (i.e., "127.0.0.1")
	 * @see GenerateRecordingFileName
	 */
	UE_API void StartRecording(TConstArrayView<FString> Args);

	/**
	 * Starts a recording by starting a Trace session. It will stop any existing trace session,
	 * except when the command requests a transport mode this instance does not support (see GetSupportedTransportModes),
	 * in which case the command is rejected and any active trace session is left untouched.
	 * Game thread only: a call from another thread is ignored.
	 * @param InRecordingStartCommand : Used to determine if we want to record to file or a local trace server among other settings
	 */
	UE_API void StartRecording(const FStartRecordingCommandMessage& InRecordingStartCommand);

	/** Stops an active recording. Game thread only: a call from another thread is ignored. */
	UE_API void StopRecording();

	/**
	 * Returns true from the moment a start request is accepted until StopRecording or a failed start rolls it back.
	 * The trace may not be connected yet while this is true. Safe to call from any thread.
	 */
	bool IsRecording() const
	{
		return bRecordingActive.load(std::memory_order_acquire);
	}

	/** @return Unique identifier of the application instance that requested the current recording, if active. */
	const FGuid& GetRecordingRequesterId() const
	{
		return ActiveRecordingRequesterId;
	}

	/** @return Unique identifier for the current debugger type */
	const FGuid& GetDebuggerId() const
	{
		return DebuggerGuid;
	}

	/** 
	 * Finds a valid file name for a new file for Trace recording.
	 * The file name is built using the following format:
	 * <DebuggerName>-<ProjectName>-<BuildTargetType>-<DateTime>
	 * where <DebuggerName> is provided by the derived classes.
	 */
	UE_API void GenerateRecordingFileName(FString& OutFileName) const;

	/** Return the current connection details for the underlying trace session */
	UE_API FTraceConnectionDetails GetCurrentTraceConnectionDetails() const;

	/** Returns the accumulated recording time in seconds since the recording started */
	float GetAccumulatedRecordingTime() const
	{
		return RecordingTimeSource->ReadTime().Get(0.f);
	}

	/** Returns the recording clock, which any thread can read and which outlives this module. */
	TSharedRef<const FRecordingTimeSource, ESPMode::ThreadSafe> GetRecordingTimeSource() const
	{
		return RecordingTimeSource;
	}

	/** Returns the accumulated current send buffer size used by the relay transport system - This should be used for logging or UI feedback only */
	UE_API int64 GetBufferedDataBytesSize() const;

	/**
	 * Blocks the calling thread until trace channels have been enabled after a recording has started, or until the timeout expires.
	 * Intended for use on the game thread to synchronize PIE startup with asynchronous trace channel enablement.
	 * @param MaxWaitTimeSeconds Maximum time to wait in seconds before giving up.
	 * @return true if channels were enabled within the timeout, false otherwise.
	 */
	UE_API bool WaitForTraceChannelsEnabled(float MaxWaitTimeSeconds);

	FSimpleMulticastDelegate& OnTraceConnectionDetailsUpdated()
	{
		return TraceConnectionDetailsUpdatedDelegate;
	}

	/**
	 * Registers an external handler that will be in charge of relaying the traced data to a remote instance if the relay transport mode is selected
	 * @param InExternalRelayExecutor Delegate that will be executed to relay data to a remote debugger instance, periodically
	 */
	UE_API void RegisterExternalRelayExecutor(const FRelayTraceDataDelegate& InExternalRelayExecutor);

	/**
	 * Registers an external handler that will be in charge handling what happens when the Relay writer overflows
	 * @param InExternalRelayOverflowHandler Delegate that will be executed when the Relay writer overflows
	 */
	UE_API void RegisterExternalRelayOverflowHandler(const FSimpleDelegate& InExternalRelayOverflowHandler);

	/**
	 * Unbinds the delegate to an external relay overflow handler
	 */
	UE_API void UnregisterExternalRelayOverflowHandler();

	/**
	 * Unbinds the delegate to an external relay executor
	 */
	UE_API void UnregisterCurrentExternalRelayExecutor();

	/**
	 * Registers an external handler that will be in charge of providing the trace status if the recording mode is set to Relay
	 * @param InExternalTraceStatusCallback Delegate that will be executed to get the trace status, periodically
	 */
	UE_API void RegisterExternalTraceStatusProvider(const FExternalTraceConnectionStatusDelegate& InExternalTraceStatusCallback);

	/**
	 * Unbinds the delegate to the current external trace status provider
	 */
	UE_API void UnregisterExternalTraceStatusProvider();

	/**
	 *  Registers an external handler that will provide information about any external send buffer the current relay transport implementation might be using, if any.
	 *  This is used for UI metrics. To handle buffer overflows, use RegisterExternalRelayOverflowHandler
	 * @param InExternalRelayBufferSizeCallback
	 */
	UE_API void RegisterExternalRelayBufferSizeProvider(const FExternalRelayBufferQueueSizeDelegate& InExternalRelayBufferSizeCallback);

	/**
	 * Unbinds the delegate to the current external Relay buffer size provider
	 */
	UE_API void UnregisterExternalRelayBufferSizeProvider();

	/**
	 * Returns the live trace transport modes this instance can currently honor in a start recording command.
	 * Direct requires trace support to be compiled in; Relay additionally requires a registered external relay executor.
	 * Modes excluded via SetDisallowedTransportModes are removed from the result.
	 */
	UE_API ETraceTransportCapabilities GetSupportedTransportModes() const;

	/**
	 * Returns whether a start recording command requesting the provided transport mode would be accepted by this instance.
	 * Modes outside capability advertisement (file, trace server) are always accepted.
	 * Lets handlers skip command side effects for a command StartRecording will reject.
	 */
	UE_API bool CanHonorTransportMode(ETraceTransportMode InTransportMode) const;

	/** Builds the capabilities entry this debugger type contributes to a full session info response */
	UE_API FDebuggerTransportCapabilities BuildTransportCapabilitiesAdvertisement() const;

	/**
	 * Excludes transport modes from the set this instance advertises and accepts.
	 * Intended for game-specific modules when a mode cannot work in their deployment environment,
	 * e.g. Direct on cloud-hosted dedicated servers that controller machines cannot reach.
	 */
	void SetDisallowedTransportModes(const ETraceTransportCapabilities InDisallowedModes)
	{
		DisallowedTransportModes = InDisallowedModes;
	}

	UE_API FRelayTraceDataWriter* GetRelayTraceWriterInstance() const;

protected:
	UE_API virtual void OnRecordingStartingInternal();
	UE_API virtual void OnRecordingStartedInternal();
	UE_API virtual void OnRecordingStartFailedInternal(const FText& FailureReason);
	UE_API virtual void OnRecordingStoppedInternal();

	UE_API virtual void OnEnableRequiredTraceChannelsInternal();

	/**
	 * Prefix provided by the derived classes used by GenerateRecordingFileName 
	 * using the following format "<DebuggerName>-<ProjectName>-<BuildTargetName>-<DateTime>.utrace"
	 */
	FString DebuggerName;

	/**
	 * Command line provided by the derived classes used during initialization to start recording or not.
	 */
	FString AutoRecordCommand;

	/**
	 * Command line that derived classes can override and used during initialization to specify the address of the host.
	 * e.g., -<HostAddressCommand>=x.x.x.x where 'HostAddressCommand' is set to 'DebuggerHost' by default.
	 */
	FString HostAddressCommand = TEXT("DebuggerHost");

	const FLogCategoryAlias& LogCategory;

private:

	void HandleRelayOverflow();

	void SetupRelayDataPumpDelegates();
	void ClearRelayDataPumpDelegates();

	/** Stops the current Trace session */
	void StopTrace();

	enum class ETraceStopMode : uint8
	{
		/** Stops the trace and waits for it to close */
		StopAndWait,
		/** The trace is already closing, as inside an OnTraceStopped broadcast */
		AlreadyStopping
	};

	void StopRecordingInternal(ETraceStopMode StopMode);

	/** Advances the recording clock while a recording is active. */
	bool RecordingTimerTick(float DeltaTime);

	void HandleTraceConnectionEstablished();

	/**
	 * Used to handle stop requests to the active trace session that were not done by us
	 * That is a possible scenario because Trace is shared by other In-Editor tools
	 */
	void HandleTraceStopRequest();

	/** Completes the previous stop before a replacement recording saves the channels. */
	bool TryFinishPreviousRecording();

	bool WaitForTraceSessionDisconnect(TFunctionRef<bool()> HasReplacementRecording);

	/**
	 * Logs the failure, shows the editor dialog when available and notifies derived classes.
	 * Reports operational StartRecording failures.
	 */
	void ReportRecordingStartFailure(const FText& InFailureReason);

	void EnableRequiredTraceChannels();
	void SaveAndDisabledCurrentEnabledTraceChannels();
	void ApplyPreRecordingTraceChannelState() const;
	void RestoreTraceChannelsToPreRecordingState();

	/** Runs the pending channel restore of every runtime whose stop hooks are running, newest stop first */
	static void ApplyPendingChannelRestores();

	/** Removes this runtime from the pending channel restores without restoring; returns whether it was pending */
	bool RemovePendingChannelRestore();

	FTSTicker::FDelegateHandle RecordingTimerHandle;
	FTSTicker::FDelegateHandle RelayExecutorTickerHandle;

	FDelegateHandle OnConnectionDelegateHandle;
	FDelegateHandle OnTraceStoppedDelegateHandle;

	/** Identifies the recording that an external stop was broadcast for. */
	struct FExternalTraceStopState;
	TSharedPtr<FExternalTraceStopState, ESPMode::ThreadSafe> ExternalTraceStopState;

	/** Relay writer of the latest relay recording, shared with the trace IO handle until the trace closes */
	struct FRelayWriterState;
	TSharedPtr<FRelayWriterState, ESPMode::ThreadSafe> RelayWriterState;

	FSimpleMulticastDelegate TraceConnectionDetailsUpdatedDelegate;
	FSimpleDelegate ExternalRelayOverflowHandlerDelegate;
	FRelayTraceDataDelegate ExternalRelayExecutorDelegate;
	FExternalRelayBufferQueueSizeDelegate ExternalRelayBufferSizeProviderDelegate;
	FExternalTraceConnectionStatusDelegate ExternalTraceStatusDelegate;

	TMap<FString, bool> OriginalTraceChannelsState;

	/** Unique identifier of the debugger type associated to this instance */
	FGuid DebuggerGuid;

	/** Id of the application instance that requested the current active recording; invalid if not currently recording */
	FGuid ActiveRecordingRequesterId = FGuid{};

	/** Backs IsRecording, which the trace worker and other threads read */
	std::atomic<bool> bRecordingActive{false};

	TSharedRef<FRecordingTimeSource, ESPMode::ThreadSafe> RecordingTimeSource =
		MakeShared<FRecordingTimeSource, ESPMode::ThreadSafe>();

	ETraceTransportMode CurrentTransportMode = ETraceTransportMode::Invalid;

	/** Transport modes this instance must neither advertise nor accept, set by game-specific modules */
	ETraceTransportCapabilities DisallowedTransportModes = ETraceTransportCapabilities::None;

	/**
	 * Next older runtime with a pending channel restore, while this runtime's stop hooks run.
	 * Trace channels are global, so a recording that any runtime starts from a stop hook first applies every pending restore.
	 */
	FRuntimeModule* OlderPendingChannelRestore = nullptr;

	/** Event signaled when HandleTraceConnectionEstablished completes and trace channels are enabled */
	FEventRef TraceChannelsEnabledEvent{EEventMode::ManualReset};
};

} // UE::TraceBasedDebuggers

#undef UE_API
#endif //WITH_TRACE_BASED_DEBUGGERS
