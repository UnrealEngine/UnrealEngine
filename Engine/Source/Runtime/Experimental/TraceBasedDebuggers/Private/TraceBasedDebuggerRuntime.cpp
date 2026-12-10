// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TraceBasedDebuggerRuntime.h"

#if WITH_TRACE_BASED_DEBUGGERS

#include "Async/RecursiveMutex.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeLock.h"
#include "RelayTraceDataWriter.h"
#include "RemoteSessionsManager.h"
#include "SessionInfo.h"
#include "Math/GuardedInt.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"

#if WITH_EDITOR
#include "Misc/ScopedSlowTask.h"
#include "Misc/MessageDialog.h"
#endif

#define LOCTEXT_NAMESPACE "TraceBasedDebuggerRuntime"

namespace UE::TraceBasedDebuggers
{
static FAutoConsoleVariable CVarMaxTimeToWaitForDisconnect(
	TEXT("tracebaseddebuggers.MaxTimeToWaitForDisconnectSeconds"),
	5.0f,
	TEXT("Max time to wait after attempting to stop an active trace session. After that time has passed if we are still connected, debuggers will continue and eventually error out."));

static FAutoConsoleVariable CVarMaxBytesPerRelayChunk(
	TEXT("tracebaseddebuggers.MaxBytesPerRelayChunk"),
	65536,
	TEXT("How many bytes per relay data message we should send"));

static FAutoConsoleVariable CVarMaxPendingBytesInRelayWriter(
	TEXT("tracebaseddebuggers.MaxPendingBytesInRelayWriter"),
	536870912,
	TEXT("How many bytes the relay writer can hold before overflowing, triggering a close. Defaults to ~512MB"));

// For testing purposes: reproduces a target disallowing Direct (e.g. an FN dedicated server behind NAT) without a real deployment
static bool GDebugDisallowDirectTransport = false;
static FAutoConsoleVariableRef CVarDebugDisallowDirectTransport(
	TEXT("tracebaseddebuggers.Debug.DisallowDirectTransport"),
	GDebugDisallowDirectTransport,
	TEXT("When true, this instance stops advertising and accepting the Direct transport mode, as if SetDisallowedTransportModes had excluded it.")
	TEXT(" Toggling it while a controller has already discovered this instance exercises the stale-capabilities rejection path."),
	ECVF_Cheat);

/** The trace IO thread writes through this state, so the game thread replaces or closes the writer only under Mutex. */
struct FRuntimeModule::FRelayWriterState
{
	/** Recursive because a write can fire NewDataAvailable, whose pump takes the mutex again */
	UE::FRecursiveMutex Mutex;
	TSharedPtr<FRelayTraceDataWriter, ESPMode::ThreadSafe> Writer;
	FRelayTraceDataDelegate Executor;

	/** Game thread only; cleared when the recording that created this state ends, so a late overflow cannot stop a newer recording */
	FRuntimeModule* Owner = nullptr;
};

struct FRuntimeModule::FExternalTraceStopState
{
	// Game thread only; cleared before stop hooks can start a new recording.
	FRuntimeModule* Owner = nullptr;
};

// Trace is process-wide. A new recording may take over before an external stop reaches the game thread.
static FRuntimeModule* GActiveRecordingRuntime = nullptr;

/**
 * Newest runtime whose stop hooks are running and whose channel restore has not run yet; each one links to the next older one.
 * Recordings start and stop on the game thread only, so this list needs no lock.
 */
static FRuntimeModule* GNewestPendingChannelRestore = nullptr;

FRuntimeModule::FRuntimeModule(const FLogCategoryAlias& InLogCategory, const FGuid& InDebuggerTypeID)
	: LogCategory(InLogCategory)
	, DebuggerGuid(InDebuggerTypeID)
{
}

FRuntimeModule::~FRuntimeModule()
{
	checkf(!IsRecording(), TEXT("Stop recording before destroying the trace-based debugger runtime."));
	if (GActiveRecordingRuntime == this)
	{
		GActiveRecordingRuntime = nullptr;
	}
	FTraceAuxiliary::OnTraceStopped.Remove(OnTraceStoppedDelegateHandle);
	RemovePendingChannelRestore();
}

bool FRuntimeModule::TryRecordOnStartup()
{
	if (AutoRecordCommand.IsEmpty()
		|| !FParse::Param(FCommandLine::Get(), *AutoRecordCommand))
	{
		return false;
	}

	TArray<FString, TInlineAllocator<1>> Options;
	FString HostAddress;
	if (FParse::Value(FCommandLine::Get(), *HostAddressCommand, HostAddress))
	{
		Options.Emplace(TEXT("Server"));
		Options.Emplace(MoveTemp(HostAddress));
	}

	StartRecording(Options);
	return true;
}

void FRuntimeModule::StartRecording(const TConstArrayView<FString> Args)
{
	using namespace UE::TraceBasedDebuggers;
	FStartRecordingCommandMessage StartRecordingCommand;
	StartRecordingCommand.InstanceId = FApp::GetInstanceId();

	// Default (i.e., no arguments) or "File" trace to file using GenerateRecordingFileName
	if (Args.Num() == 0 || Args[0] == TEXT("File"))
	{
		StartRecordingCommand.RecordingMode = ERecordingMode::File;
		StartRecordingCommand.TransportMode = ETraceTransportMode::FileSystem;
	}
	// "Server [ADDRESS]": trace server using either the optional [ADDRESS] or local host (i.e., "127.0.0.1")
	else if (Args[0] == TEXT("Server"))
	{
		StartRecordingCommand.RecordingMode = ERecordingMode::Live;
		StartRecordingCommand.TransportMode = ETraceTransportMode::TraceServer;
		StartRecordingCommand.Target = Args.IsValidIndex(1) ? Args[1] : TEXT("127.0.0.1");
	}
	// "-tracefile [FILENAME]": trace to file using either the optional [FILENAME] or GenerateRecordingFileName
	// "-tracehost [ADDRESS]": trace server using either the optional [ADDRESS] or local host (i.e., "127.0.0.1")
	else
	{
		FTraceAuxiliary::EConnectionType TraceType = FTraceAuxiliary::EConnectionType::None;
		FString TraceDestination;

		for (const FString& Arg : Args)
		{
			if (Arg.StartsWith(TEXT("-tracefile"), ESearchCase::IgnoreCase))
			{
				ensureMsgf(TraceType == FTraceAuxiliary::EConnectionType::None
					, TEXT("StartRecording: Specifying more than 1 trace destination is not supported. Received: %s")
					, *FString::Join(Args, TEXT(" ")));

				TraceType = FTraceAuxiliary::EConnectionType::File;

				// Try to extract filename.
				if (FParse::Value(*Arg, TEXT("-tracefile="), TraceDestination))
				{
					// Make sure it's a valid filename
					FText FilenameError;
					if (!FFileHelper::IsFilenameValidForSaving(TraceDestination, FilenameError))
					{
						ensureMsgf(false, TEXT("StartRecording: Specified filename is not supported: %s"), *FilenameError.ToString());
						TraceDestination = "";
					}
				}
			}
			else if (Arg.StartsWith(TEXT("-tracehost"), ESearchCase::IgnoreCase))
			{
				ensureMsgf(TraceType == FTraceAuxiliary::EConnectionType::None
					, TEXT("StartRecording: Specifying more than 1 trace destination is not supported. Received: %s")
					, *FString::Join(Args, TEXT(" ")));

				TraceType = FTraceAuxiliary::EConnectionType::Network;

				if (FParse::Value(*Arg, TEXT("-tracehost="), TraceDestination))
				{
					// Should we validate that TraceDestination is valid ip address?
				}
			}
			else
			{
				ensureMsgf(false, TEXT("StartRecording: Received unknown argument: %s"), *Arg);
			}
		}

		switch (TraceType)
		{
		case FTraceAuxiliary::EConnectionType::Network:
			StartRecordingCommand.RecordingMode = ERecordingMode::Live;
			StartRecordingCommand.TransportMode = ETraceTransportMode::TraceServer;
			StartRecordingCommand.Target = TraceDestination;
			break;
		case FTraceAuxiliary::EConnectionType::File:
			StartRecordingCommand.RecordingMode = ERecordingMode::File;
			StartRecordingCommand.TransportMode = ETraceTransportMode::FileSystem;
			StartRecordingCommand.Target = TraceDestination;
			break;
		}
	}

	StartRecording(StartRecordingCommand);
}

void FRuntimeModule::StartRecording(const FStartRecordingCommandMessage& InRecordingStartCommand)
{
	if (!ensureMsgf(IsInGameThread(), TEXT("StartRecording requires the game thread.")))
	{
		return;
	}

	using namespace UE::TraceBasedDebuggers;

	// Reject unsupported transports before touching trace state: a stale controller view is expected, not a bug,
	// so rejecting it must not stop the active trace or trip the ensure below.
	if (!CanHonorTransportMode(InRecordingStartCommand.TransportMode))
	{
		const FText FailureReason = FText::Format(
			LOCTEXT("UnsupportedTransportModeErrorMessage", "The {0} trace transport mode is not supported by the target instance.")
			, UEnum::GetDisplayValueAsText(InRecordingStartCommand.TransportMode));
		ReportRecordingStartFailure(FailureReason);
		return;
	}

	if (GActiveRecordingRuntime == this
		&& FTraceAuxiliary::GetConnectionType() == FTraceAuxiliary::EConnectionType::None
		&& !TryFinishPreviousRecording())
	{
		return;
	}

	// Reset the channels-enabled event so WaitForTraceChannelsEnabled will block
	// until HandleTraceConnectionEstablished completes
	TraceChannelsEnabledEvent->Reset();

	if (!ensureAlwaysMsgf(!IsRecording(), TEXT("Received a recording start command while a recording is already active")))
	{
		UE_LOGF_REF(LogCategory, Log, "[%s] There is an active recording. Attempting to stop it...", __func__)
		StopRecording();
		if (GActiveRecordingRuntime)
		{
			ReportRecordingStartFailure(LOCTEXT("TraceRestartedDuringTakeover",
				"Another recording started while stopping the active trace session."));
			return;
		}
	}

	// Start with a generic Failure reason
	FText FailureReason = LOCTEXT("SeeLogsForErrorDetailsText", "Please see the logs for more details...");

	bool bIsRecording = false;

#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED

	// Other tools could be using trace
	// This is aggressive but until Trace supports multi-sessions, just take over.
	if (FTraceAuxiliary::IsConnected())
	{
		UE_LOGF_REF(LogCategory, Log, "[%s] There is an active trace session. attempting to disconnect...", __func__);

		const TSharedPtr<FExternalTraceStopState, ESPMode::ThreadSafe> PreviousStopState =
			GActiveRecordingRuntime ? GActiveRecordingRuntime->ExternalTraceStopState : nullptr;
		const auto HasReplacementRecording = [&PreviousStopState]()
		{
			return GActiveRecordingRuntime && GActiveRecordingRuntime->ExternalTraceStopState != PreviousStopState;
		};

		//TODO: We should make the wait async like we do whe we attempt to connect to a live session
		const bool bDisconnected = WaitForTraceSessionDisconnect(HasReplacementRecording);
		if (HasReplacementRecording())
		{
			ReportRecordingStartFailure(LOCTEXT("TraceRestartedDuringTakeover",
				"Another recording started while stopping the active trace session."));
			return;
		}

		if (bDisconnected)
		{
			UE_LOGF_REF(LogCategory, Log, "[%s] Successful disconnect attempt!.", __func__);
		}
		else
		{
			// The start cannot succeed while the other trace is connected, so fail before changing channels or running the start hook
			FailureReason = LOCTEXT("FailedToStopActiveRecordingErrorMessage", "Failed to Stop active Trace Session.");
			ReportRecordingStartFailure(FailureReason);
			return;
		}
	}
	else if (FTraceAuxiliary::GetConnectionType() != FTraceAuxiliary::EConnectionType::None)
	{
		// A rejected pending connection leaves its type set while nothing traces
		UE_LOGF_REF(LogCategory, Log, "[%s] Ignoring a stale trace connection type with no active trace session.", __func__);
	}

	if (!TryFinishPreviousRecording())
	{
		return;
	}

	// A stop hook of any runtime can start a new recording before that stop restores the channels, so restore them before the new snapshot
	ApplyPendingChannelRestores();

	// Disable current channels when beginning the "start recording" action, then wait
	// for the connection to be established to enable the required channels (i.e., HandleTraceConnectionEstablished)
	SaveAndDisabledCurrentEnabledTraceChannels();

	// Allow derived classes to perform additional actions before we start the traces
	OnRecordingStartingInternal();

	RecordingTimeSource->ElapsedTime.store(0.f, std::memory_order_release);

	// The trace worker thread promotes the connection and broadcasts OnConnection on its own cadence, so it can fire before Start returns.
	// Everything HandleTraceConnectionEstablished reads must be in place, and the handler bound, before the trace is started.
	// IsRecording() is therefore true from here until the failure rollback below or StopRecording, before the trace exists.
	CurrentTransportMode = InRecordingStartCommand.TransportMode;

	if (ensureMsgf(InRecordingStartCommand.InstanceId.IsValid()
		, TEXT("FStartRecordingCommandMessage sent without a valid InstanceId, using local instance Id as a fallback."
		" Make sure all code paths properly set 'InstanceId'.")))
	{
		ActiveRecordingRequesterId = InRecordingStartCommand.InstanceId;
	}
	else
	{
		ActiveRecordingRequesterId = FApp::GetInstanceId();
	}

	bRecordingActive.store(true, std::memory_order_release);

	if (ensureMsgf(!OnConnectionDelegateHandle.IsValid(), TEXT("Starting a trace while we are waiting for a pending connection")))
	{
		OnConnectionDelegateHandle = FTraceAuxiliary::OnConnection.AddRaw(this, &FRuntimeModule::HandleTraceConnectionEstablished);
	}

	FTraceAuxiliary::FOptions TracingOptions;
	TracingOptions.bExcludeTail = true;

	if (InRecordingStartCommand.RecordingMode == ERecordingMode::File)
	{
		if (InRecordingStartCommand.TransportMode == ETraceTransportMode::FileSystem)
		{
			FString FileTarget = InRecordingStartCommand.Target;
			if (FileTarget.IsEmpty())
			{
				GenerateRecordingFileName(FileTarget);
			}

			UE_LOGF_REF(LogCategory, Log, "[%s] Generated trace file name [%ls]", __func__, *FileTarget);

			bIsRecording = FTraceAuxiliary::Start(FTraceAuxiliary::EConnectionType::File, *FileTarget, nullptr, &TracingOptions, LogCategory);
		}
		else
		{
			UE_LOGF_REF(LogCategory, Error, "[%s] Unsupported Transport mode [%ls]", __func__, *UEnum::GetValueAsString(InRecordingStartCommand.TransportMode))
		}
	}
	else if (InRecordingStartCommand.RecordingMode == ERecordingMode::Live)
	{
		switch (InRecordingStartCommand.TransportMode)
		{
		case ETraceTransportMode::Direct:
		case ETraceTransportMode::TraceServer:
			bIsRecording = FTraceAuxiliary::Start(FTraceAuxiliary::EConnectionType::Network, *InRecordingStartCommand.Target, nullptr, &TracingOptions);
			break;
		case ETraceTransportMode::Relay:
		{
			if (!ensureMsgf(ExternalRelayExecutorDelegate.IsBound(), TEXT("Cannot start a trace in relay mode without a Relay Executor")))
			{
				UE_LOGF_REF(LogCategory, Error, "[%s] Cannot start a trace in relay mode without a Relay Executor", __func__);
				break;
			}

			if (RelayWriterState)
			{
				RelayWriterState->Owner = nullptr;
				UE::TScopeLock WriterLock(RelayWriterState->Mutex);
				if (!RelayWriterState->Writer->IsClosed())
				{
					UE_LOGF_REF(LogCategory, Warning, "[%s] Attempting to relay trace, but there is a relay writer still open", __func__);
					RelayWriterState->Writer->Close();
				}
			}

			RelayWriterState = MakeShared<FRelayWriterState, ESPMode::ThreadSafe>();
			RelayWriterState->Writer = MakeShared<FRelayTraceDataWriter, ESPMode::ThreadSafe>(LogCategory);
			RelayWriterState->Executor = ExternalRelayExecutorDelegate;
			RelayWriterState->Owner = this;

			constexpr int32 MinBunchSize = 4096;
			RelayWriterState->Writer->SetMaxBytesPerBunch(FMath::Clamp(CVarMaxBytesPerRelayChunk->GetInt(), MinBunchSize, std::numeric_limits<int32>::max()));

			constexpr int32 MinBufferSizeLimit = 2097152;
			RelayWriterState->Writer->SetMaxAllowedPendingBytes(FMath::Clamp(CVarMaxPendingBytesInRelayWriter->GetInt(), MinBufferSizeLimit, std::numeric_limits<int32>::max()));

			// The trace worker can write as soon as Relay accepts the handle
			SetupRelayDataPumpDelegates();

			// The trace closes asynchronously, so the IO handle keeps this recording's writer alive until its close callback
			using FRelayHandle = TSharedPtr<FRelayWriterState, ESPMode::ThreadSafe>;
			FRelayHandle* const RelayHandle = new FRelayHandle(RelayWriterState);
			bIsRecording = FTraceAuxiliary::Relay(reinterpret_cast<UPTRINT>(RelayHandle),
				[](UPTRINT Handle, const void* Data, uint32 Size)
				{
					const FRelayHandle& State = *reinterpret_cast<FRelayHandle*>(Handle);
					UE::TScopeLock WriterLock(State->Mutex);
					return FRelayTraceDataWriter::WriteHelper(reinterpret_cast<UPTRINT>(State->Writer.Get()), Data, Size);
				},
				[](UPTRINT Handle)
				{
					const TUniquePtr<FRelayHandle> State(reinterpret_cast<FRelayHandle*>(Handle));
					UE::TScopeLock WriterLock((*State)->Mutex);
					if (!(*State)->Writer->IsClosed())
					{
						(*State)->Writer->Close();
					}
				}, nullptr, &TracingOptions);

			if (!bIsRecording)
			{
				delete RelayHandle;
				ClearRelayDataPumpDelegates();
			}

			break;
		}
		case ETraceTransportMode::Invalid:
		case ETraceTransportMode::FileSystem:
			UE_LOGF_REF(LogCategory, Error, "[%s] Unsupported Transport mode [%ls]", __func__, *UEnum::GetValueAsString(InRecordingStartCommand.TransportMode));
			break;
		}
	}
	else
	{
		FailureReason = LOCTEXT("WrongCommandArgumentsError", "The start recording command was called with invalid arguments");
	}
#endif

	if (ensureMsgf(bIsRecording, TEXT("Failed to start recording | Reason [%s]"), *FailureReason.ToString()))
	{
		GActiveRecordingRuntime = this;
		if (ensureMsgf(!OnTraceStoppedDelegateHandle.IsValid(), TEXT("Starting a trace while we are waiting for a trace session to stop.")))
		{
			ExternalTraceStopState = MakeShared<FExternalTraceStopState, ESPMode::ThreadSafe>();
			ExternalTraceStopState->Owner = this;
			OnTraceStoppedDelegateHandle = FTraceAuxiliary::OnTraceStopped.AddLambda(
				[WeakStopState = ExternalTraceStopState.ToWeakPtr()](FTraceAuxiliary::EConnectionType, const FString&)
				{
					auto Stop = [WeakStopState]()
					{
						if (const TSharedPtr<FExternalTraceStopState, ESPMode::ThreadSafe> State = WeakStopState.Pin(); State && State->Owner)
						{
							State->Owner->HandleTraceStopRequest();
						}
					};

					if (IsInGameThread())
					{
						Stop();
					}
					else
					{
						ExecuteOnGameThread(TEXT("TraceBasedDebuggerExternalStop"), MoveTemp(Stop));
					}
				});
		}
	}
	else
	{
		FTraceAuxiliary::OnConnection.RemoveAll(this);
		OnConnectionDelegateHandle = FDelegateHandle();
		CurrentTransportMode = ETraceTransportMode::Invalid;
		ActiveRecordingRequesterId = FGuid{};
		bRecordingActive.store(false, std::memory_order_release);
		RecordingTimeSource->ElapsedTime.store(-1.f, std::memory_order_release);
		if (RelayWriterState)
		{
			RelayWriterState->Owner = nullptr;
		}

		RelayWriterState.Reset();
		RestoreTraceChannelsToPreRecordingState();
		ReportRecordingStartFailure(FailureReason);
	}
}

void FRuntimeModule::StopRecording()
{
	if (!ensureMsgf(IsInGameThread(), TEXT("StopRecording requires the game thread.")))
	{
		return;
	}

	StopRecordingInternal(ETraceStopMode::StopAndWait);
}

void FRuntimeModule::StopRecordingInternal(const ETraceStopMode StopMode)
{
	check(IsInGameThread());
	// Removal waits for an in-progress broadcast on another thread.
	FTraceAuxiliary::OnConnection.RemoveAll(this);
	OnConnectionDelegateHandle = FDelegateHandle();

	FTraceAuxiliary::OnTraceStopped.Remove(OnTraceStoppedDelegateHandle);
	OnTraceStoppedDelegateHandle.Reset();
	// An external stop already queued for the game thread sees a cleared owner.
	if (ExternalTraceStopState)
	{
		ExternalTraceStopState->Owner = nullptr;
		ExternalTraceStopState.Reset();
	}
	if (GActiveRecordingRuntime == this)
	{
		GActiveRecordingRuntime = nullptr;
	}

	// Reset the channels-enabled event since we are stopping
	TraceChannelsEnabledEvent->Reset();

	CurrentTransportMode = ETraceTransportMode::Invalid;

	if (!bRecordingActive.exchange(false, std::memory_order_acq_rel))
	{
		UE_LOGF_REF(LogCategory, Warning, "[%s] Attempted to stop recording when there is no recording active.", __func__);
		return;
	}

#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	// Stop hooks expect tracing channels to be back in their pre-recording state.
	ApplyPreRecordingTraceChannelState();

	// Waiting for the close lets the relay writer receive the last worker updates before it closes
	if (StopMode == ETraceStopMode::StopAndWait)
	{
		StopTrace();
	}
#endif

	// Close the relay writer before clearing the data pump delegates so the final
	// incomplete bunch flush in Close() can still trigger the relay transport via
	// NewDataAvailableDelegate. Without this ordering, data accumulated in the
	// current bunch that never reached the bunch-size threshold is silently lost.
	if (RelayWriterState)
	{
		RelayWriterState->Owner = nullptr;
		UE::TScopeLock WriterLock(RelayWriterState->Mutex);
		if (!RelayWriterState->Writer->IsClosed())
		{
			RelayWriterState->Writer->Close();
		}
	}

	ClearRelayDataPumpDelegates();

	if (RecordingTimerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(RecordingTimerHandle);
		RecordingTimerHandle.Reset();
	}

	ActiveRecordingRequesterId = FGuid{};
	RecordingTimeSource->ElapsedTime.store(-1.f, std::memory_order_release);

	// Extensions restore their own channel snapshots in the stop hooks, so the pre-recording state is restored after them
	OlderPendingChannelRestore = GNewestPendingChannelRestore;
	GNewestPendingChannelRestore = this;

	// Allow derived classes to perform additional actions
	OnRecordingStoppedInternal();

	// A recording started from a stop hook has already applied this restore
	if (RemovePendingChannelRestore())
	{
		RestoreTraceChannelsToPreRecordingState();
	}
}


int64 FRuntimeModule::GetBufferedDataBytesSize() const
{
	FGuardedInt64 RelaySendBufferSize(0);

	if (RelayWriterState)
	{
		RelaySendBufferSize += RelayWriterState->Writer->GetQueuedBytesNum();
	}

	if (ExternalRelayBufferSizeProviderDelegate.IsBound())
	{
		RelaySendBufferSize += ExternalRelayBufferSizeProviderDelegate.Execute();
	}

	constexpr int64 DefaultValue = std::numeric_limits<int64>::max();
	return RelaySendBufferSize.Get(DefaultValue);
}

FTraceConnectionDetails FRuntimeModule::GetCurrentTraceConnectionDetails() const
{
	FTraceConnectionDetails Details;
	if (ExternalTraceStatusDelegate.IsBound())
	{
		return ExternalTraceStatusDelegate.Execute();
	}

	if (FTraceAuxiliary::IsConnected(Details.SessionGuid, Details.TraceGuid))
	{
		Details.TraceTarget = FTraceAuxiliary::GetTraceDestinationString();
		Details.TransportMode = CurrentTransportMode;
		Details.MarkAsValid();
		return Details;
	}

	return Details;
}

FRelayTraceDataWriter* FRuntimeModule::GetRelayTraceWriterInstance() const
{
	return RelayWriterState ? RelayWriterState->Writer.Get() : nullptr;
}

void FRuntimeModule::StopTrace()
{
	// Stop() is refused while a connection is pending, and IsTracing() is briefly false while the writer promotes it, hence the type check.
	// The deadline bounds the wait when trace has panicked or runs before a fork, when a rejected pending connection
	// leaves a stale type, and when another tool starts a trace during the wait.
	const double Deadline = FPlatformTime::Seconds() + CVarMaxTimeToWaitForDisconnect->GetFloat();
	bool bStopAccepted = false;
	bool bTimedOut = false;
	while (UE::Trace::IsTracing() || FTraceAuxiliary::GetConnectionType() != FTraceAuxiliary::EConnectionType::None)
	{
		if (!bStopAccepted)
		{
			bStopAccepted = FTraceAuxiliary::Stop();
		}

		// With frame-based tracing, the blocked game thread must process the pending connect or stop itself
		UE::Trace::Update();
		if (FPlatformTime::Seconds() >= Deadline)
		{
			bTimedOut = true;
			break;
		}

		FPlatformProcess::SleepNoStats(0.01f);
	}

	if (bTimedOut)
	{
		UE_LOGF_REF(LogCategory, Warning, "[%s] Trace did not disconnect before the stop deadline.", __func__);
	}
}

void FRuntimeModule::GenerateRecordingFileName(FString& OutFileName) const
{
	const FStringFormatOrderedArguments NameArgs
	{
		DebuggerName,
		FString(FApp::GetProjectName())
		, LexToString(GetBuildTargetType())
		, FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S%s"))
	};

	OutFileName = FString::Format(TEXT("{0}-{1}-{2}-{3}.utrace"), NameArgs);
}

ETraceTransportCapabilities FRuntimeModule::GetSupportedTransportModes() const
{
	ETraceTransportCapabilities SupportedModes = ETraceTransportCapabilities::None;

#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	SupportedModes |= ETraceTransportCapabilities::Direct;

	if (ExternalRelayExecutorDelegate.IsBound())
	{
		SupportedModes |= ETraceTransportCapabilities::Relay;
	}
#endif

	ETraceTransportCapabilities EffectiveDisallowedModes = DisallowedTransportModes;
	if (GDebugDisallowDirectTransport)
	{
		EffectiveDisallowedModes |= ETraceTransportCapabilities::Direct;
	}

	return SupportedModes & ~EffectiveDisallowedModes;
}

bool FRuntimeModule::CanHonorTransportMode(const ETraceTransportMode InTransportMode) const
{
	const ETraceTransportCapabilities RequiredCapability = ToTransportCapabilityFlag(InTransportMode);
	return RequiredCapability == ETraceTransportCapabilities::None || EnumHasAnyFlags(GetSupportedTransportModes(), RequiredCapability);
}

FDebuggerTransportCapabilities FRuntimeModule::BuildTransportCapabilitiesAdvertisement() const
{
	FDebuggerTransportCapabilities AdvertisedCapabilities;
	AdvertisedCapabilities.DebuggerId = DebuggerGuid;
	AdvertisedCapabilities.SupportedTransportModes = static_cast<uint8>(GetSupportedTransportModes());
	return AdvertisedCapabilities;
}

void FRuntimeModule::RegisterExternalRelayExecutor(const FRelayTraceDataDelegate& InExternalRelayExecutor)
{
	if (!ensureMsgf(!ExternalRelayExecutorDelegate.IsBound(), TEXT("An external relay executor is already registered!")))
	{
		return;
	}

	ExternalRelayExecutorDelegate = InExternalRelayExecutor;
	if (RelayWriterState)
	{
		UE::TScopeLock WriterLock(RelayWriterState->Mutex);
		RelayWriterState->Executor = InExternalRelayExecutor;
	}
}

void FRuntimeModule::RegisterExternalRelayOverflowHandler(const FSimpleDelegate& InExternalRelayOverflowHandler)
{
	if (!ensureMsgf(!ExternalRelayOverflowHandlerDelegate.IsBound(), TEXT("An external relay overflow handler is already registered!")))
	{
		return;
	}

	ExternalRelayOverflowHandlerDelegate = InExternalRelayOverflowHandler;
}

void FRuntimeModule::UnregisterExternalRelayOverflowHandler()
{
	ExternalRelayOverflowHandlerDelegate.Unbind();
}

void FRuntimeModule::UnregisterCurrentExternalRelayExecutor()
{
	// The lock waits for a relay call in progress on the trace IO thread
	if (RelayWriterState)
	{
		UE::TScopeLock WriterLock(RelayWriterState->Mutex);
		RelayWriterState->Executor.Unbind();
	}

	ExternalRelayExecutorDelegate.Unbind();
}

void FRuntimeModule::RegisterExternalTraceStatusProvider(const FExternalTraceConnectionStatusDelegate& InExternalTraceStatusCallback)
{
	ExternalTraceStatusDelegate = InExternalTraceStatusCallback;
}

void FRuntimeModule::UnregisterExternalTraceStatusProvider()
{
	ExternalTraceStatusDelegate.Unbind();
}

void FRuntimeModule::RegisterExternalRelayBufferSizeProvider(const FExternalRelayBufferQueueSizeDelegate& InExternalRelayBufferSizeCallback)
{
	if (!ensureMsgf(!ExternalRelayBufferSizeProviderDelegate.IsBound(), TEXT("An external relay InExternalRelayBufferSizeCallback is already registered!")))
	{
		return;
	}

	ExternalRelayBufferSizeProviderDelegate = InExternalRelayBufferSizeCallback;
}

void FRuntimeModule::UnregisterExternalRelayBufferSizeProvider()
{
	ExternalRelayBufferSizeProviderDelegate.Unbind();
}

void FRuntimeModule::HandleRelayOverflow()
{
	if (ExternalRelayOverflowHandlerDelegate.IsBound())
	{
		UE_LOGF_REF(LogCategory, Error, "[%s] Relay writer has overflowed. Executing external overflow handler... ", __func__);
		ExternalRelayOverflowHandlerDelegate.Execute();
		return;
	}

	UE_LOGF_REF(LogCategory, Error, "[%s] Relay writer has overflowed. Stopping Recording... ", __func__);
	StopRecording();
}

void FRuntimeModule::SetupRelayDataPumpDelegates()
{
	if (!ensure(RelayWriterState))
	{
		return;
	}

	// The IO handle can keep the writer alive after this module, so the pumps reach it only through the state
	const TWeakPtr<FRelayWriterState, ESPMode::ThreadSafe> WeakWriterState = RelayWriterState;
	RelayWriterState->Writer->OnNewDataAvailable().BindLambda([WeakWriterState]()
		{
			if (const TSharedPtr<FRelayWriterState, ESPMode::ThreadSafe> State = WeakWriterState.Pin())
			{
				UE::TScopeLock WriterLock(State->Mutex);
				State->Executor.ExecuteIfBound(*State->Writer);
			}
		});

	// The writer overflows on the trace worker, which is the thread that has to close the trace, so the stop runs on the game thread
	RelayWriterState->Writer->OnDataOverflow().BindLambda([WeakWriterState]()
		{
			ExecuteOnGameThread(TEXT("TraceBasedDebuggerRelayOverflow"), [WeakWriterState]()
				{
					const TSharedPtr<FRelayWriterState, ESPMode::ThreadSafe> State = WeakWriterState.Pin();
					if (State && State->Owner)
					{
						State->Owner->HandleRelayOverflow();
					}
				});
		});
}

void FRuntimeModule::ClearRelayDataPumpDelegates()
{
	if (RelayWriterState)
	{
		UE::TScopeLock WriterLock(RelayWriterState->Mutex);
		RelayWriterState->Writer->OnNewDataAvailable().Unbind();
		RelayWriterState->Writer->OnDataOverflow().Unbind();
	}
}

bool FRuntimeModule::RecordingTimerTick(float DeltaTime)
{
	const float ElapsedTime = RecordingTimeSource->ElapsedTime.load(std::memory_order_relaxed);
	if (ElapsedTime >= 0.f)
	{
		RecordingTimeSource->ElapsedTime.store(ElapsedTime + DeltaTime, std::memory_order_release);
	}

	return true;
}

void FRuntimeModule::HandleTraceConnectionEstablished()
{
	UE_LOGF_REF(LogCategory, Log, "Trace connection established.");

	if (OnConnectionDelegateHandle.IsValid())
	{
		FTraceAuxiliary::OnConnection.RemoveAll(this);
		OnConnectionDelegateHandle.Reset();
	}

	if (!ensureAlwaysMsgf(IsRecording(), TEXT("Received a trace connection established callback but no trace is active. This should not happen.")))
	{
		return;
	}

	EnableRequiredTraceChannels();

	// Allow derived classes to perform additional actions
	OnRecordingStartedInternal();

	TraceConnectionDetailsUpdatedDelegate.Broadcast();

	// Signal that trace channels are now enabled so any thread waiting
	// in WaitForTraceChannelsEnabled can proceed
	TraceChannelsEnabledEvent->Trigger();

	// Add ticker to keep track of accumulated recording time
	RecordingTimerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FRuntimeModule::RecordingTimerTick));
}

#if WITH_EDITOR
// Recording commands run inside a MessageBus dispatch task on the game thread, under the task graph's ProcessUntilTasksComplete.
// A modal opened there pumps the same task queue and trips its recursion guard, so the dialog waits for the next core ticker tick.
static void OpenErrorDialogDeferred(const FText& InMessage)
{
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Message = InMessage](float DeltaTime)
		{
			FMessageDialog::Open(EAppMsgType::Ok, Message);
			return false;
		}));
}
#endif

void FRuntimeModule::HandleTraceStopRequest()
{
	if (!IsRecording())
	{
		return;
	}

	// Other tools can stop trace on purpose, for example when another debugger takes over.
	UE_LOGF_REF(LogCategory, Warning, "Trace Recording has been stopped unexpectedly");

#if WITH_EDITOR
	OpenErrorDialogDeferred(LOCTEXT("UnexpectedStopMessage",
		"Trace recording has been stopped unexpectedly. Debugger cannot continue with the recording session... "));
#endif

	StopRecordingInternal(ETraceStopMode::AlreadyStopping);
}

bool FRuntimeModule::TryFinishPreviousRecording()
{
	if (!GActiveRecordingRuntime)
	{
		return true;
	}

	GActiveRecordingRuntime->HandleTraceStopRequest();
	if (!GActiveRecordingRuntime)
	{
		return true;
	}

	// A stop hook can start a recording before the takeover resumes.
	ReportRecordingStartFailure(LOCTEXT("TraceRestartedDuringTakeover",
		"Another recording started while stopping the active trace session."));

	return false;
}

void FRuntimeModule::ReportRecordingStartFailure(const FText& InFailureReason)
{
	UE_LOGF_REF(LogCategory, Error, "[%s] Failed to start recording | Reason: [%ls]", __func__, *InFailureReason.ToString());

#if WITH_EDITOR
	OpenErrorDialogDeferred(FText::FormatOrdered(LOCTEXT("StartRecordingFailedMessage", "Failed to start recording. \n\n{0}"), InFailureReason));
#endif

	// Allow derived classes to perform additional actions on failure
	OnRecordingStartFailedInternal(InFailureReason);
}

bool FRuntimeModule::WaitForTraceSessionDisconnect(TFunctionRef<bool()> HasReplacementRecording)
{
	// Stop() is refused while the other session's connection is still pending, so it is retried while waiting
	bool bStopAccepted = FTraceAuxiliary::Stop();
	if (HasReplacementRecording())
	{
		return false;
	}
	const float MaxWaitTime = CVarMaxTimeToWaitForDisconnect->GetFloat();

	// Counting whole intervals keeps the slow task's completed work exactly at its total, which FSlowTask's overflow ensure requires
	constexpr float WaitIntervalSeconds = 0.1f;
	const int32 NumWaitIntervals = FMath::CeilToInt32(MaxWaitTime / WaitIntervalSeconds);

#if WITH_EDITOR
	constexpr float WorkPerWaitInterval = 1.0f;
	FScopedSlowTask DisconnectAttemptSlowTask(static_cast<float>(NumWaitIntervals) * WorkPerWaitInterval, LOCTEXT("DisconnectAttemptMessage", " Active Trace Session detected, attempting to disconnect ..."));

	constexpr bool bShowCancelButton = false;
	constexpr bool bAllowInPIE = true;
	DisconnectAttemptSlowTask.MakeDialog(bShowCancelButton, bAllowInPIE);
#endif

	for (int32 IntervalIndex = 0; IntervalIndex < NumWaitIntervals; ++IntervalIndex)
	{
		// With frame-based tracing, the blocked game thread must process the pending connect or stop itself
		UE::Trace::Update();
		if (HasReplacementRecording())
		{
			return false;
		}
		if (!bStopAccepted)
		{
			bStopAccepted = FTraceAuxiliary::Stop();
			if (HasReplacementRecording())
			{
				return false;
			}
		}

		FPlatformProcess::Sleep(WaitIntervalSeconds);

		if (!FTraceAuxiliary::IsConnected())
		{
			return true;
		}

#if WITH_EDITOR
		DisconnectAttemptSlowTask.EnterProgressFrame(WorkPerWaitInterval);
#endif
	}

	return !FTraceAuxiliary::IsConnected();
}

bool FRuntimeModule::WaitForTraceChannelsEnabled(float MaxWaitTimeSeconds)
{
	// Fast path: channels already enabled
	if (TraceChannelsEnabledEvent->Wait(0))
	{
		return true;
	}

	UE_LOGF_REF(LogCategory, Log, "[%s] Waiting for trace channels to be enabled...", __func__);

	// Counting whole intervals keeps the slow task's completed work exactly at its total, which FSlowTask's overflow ensure requires
	constexpr float WaitIntervalSeconds = 0.1f;
	constexpr uint32 WaitIntervalMs = 100;
	const int32 NumWaitIntervals = FMath::CeilToInt32(MaxWaitTimeSeconds / WaitIntervalSeconds);

#if WITH_EDITOR
	constexpr float WorkPerWaitInterval = 1.0f;
	FScopedSlowTask WaitForChannelsSlowTask(static_cast<float>(NumWaitIntervals) * WorkPerWaitInterval,
		LOCTEXT("WaitForTraceChannelsMessage", "Waiting for trace channels to be enabled..."));
	WaitForChannelsSlowTask.MakeDialog(/*bShowCancelButton*/true, /*bAllowInPIE*/true);
#endif

	for (int32 IntervalIndex = 0; IntervalIndex < NumWaitIntervals; ++IntervalIndex)
	{
		if (TraceChannelsEnabledEvent->Wait(WaitIntervalMs))
		{
			UE_LOGF_REF(LogCategory, Log, "[%s] Trace channels enabled after %.1f seconds", __func__, static_cast<float>(IntervalIndex) * WaitIntervalSeconds);
			return true;
		}

#if WITH_EDITOR
		WaitForChannelsSlowTask.EnterProgressFrame(WorkPerWaitInterval);
		if (WaitForChannelsSlowTask.ShouldCancel())
		{
			UE_LOGF_REF(LogCategory, Log, "[%s] Cancelled waiting for trace channels to be enabled per user request after %.1f seconds", __func__, static_cast<float>(IntervalIndex + 1) * WaitIntervalSeconds);
			return false;
		}
#endif
	}

	// There's a small race window where the event could have been triggered between the last Wait(WaitIntervalMs) timing out and the loop condition re-evaluating.
	// Let's do one last instantaneous check in case the event fired just after our last poll.
	// Without it, we could get a false negative where the channels ARE enabled but the function returns false because the timing of the last poll just barely missed the trigger.
	const bool bResult = TraceChannelsEnabledEvent->Wait(0);
	if (!bResult)
	{
		UE_LOGF_REF(LogCategory, Warning, "[%s] Timed out waiting for trace channels to be enabled after %.1f seconds", __func__, MaxWaitTimeSeconds);
	}

	return bResult;
}

void FRuntimeModule::SaveAndDisabledCurrentEnabledTraceChannels()
{
	// Until we support allowing other channels, indicate in the logs that we are disabling everything else
	UE_LOGF_REF(LogCategory, Log, "[%s] Disabling additional trace channels...", __func__);

#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	OriginalTraceChannelsState.Reset();

	// Disable any enabled additional channel
	Trace::EnumerateChannels([](const ANSICHAR* ChannelName, bool bEnabled, void* SavedTraceChannelsPtr)
		{
			TMap<FString, bool>* SavedTraceChannels = static_cast<TMap<FString, bool>*>(SavedTraceChannelsPtr);
			FString ChannelNameFString(ChannelName);
			SavedTraceChannels->Add(ChannelNameFString, bEnabled);
			if (bEnabled)
			{
				Trace::ToggleChannel(*ChannelNameFString, false);
			}
		}, &OriginalTraceChannelsState);
#endif
}

void FRuntimeModule::ApplyPreRecordingTraceChannelState() const
{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	for (const TPair<FString, bool>& ChannelWithState : OriginalTraceChannelsState)
	{
		Trace::ToggleChannel(GetData(ChannelWithState.Key), ChannelWithState.Value);
	}

#endif
}

void FRuntimeModule::RestoreTraceChannelsToPreRecordingState()
{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	UE_LOGF_REF(LogCategory, Log, "[%s] Restoring trace channels state...", __func__);
	ApplyPreRecordingTraceChannelState();
	OriginalTraceChannelsState.Reset();
#endif
}

void FRuntimeModule::ApplyPendingChannelRestores()
{
	while (FRuntimeModule* const Runtime = GNewestPendingChannelRestore)
	{
		GNewestPendingChannelRestore = Runtime->OlderPendingChannelRestore;
		Runtime->OlderPendingChannelRestore = nullptr;
		Runtime->RestoreTraceChannelsToPreRecordingState();
	}
}

bool FRuntimeModule::RemovePendingChannelRestore()
{
	for (FRuntimeModule** Link = &GNewestPendingChannelRestore; *Link; Link = &(*Link)->OlderPendingChannelRestore)
	{
		if (*Link == this)
		{
			*Link = OlderPendingChannelRestore;
			OlderPendingChannelRestore = nullptr;
			return true;
		}
	}

	return false;
}

void FRuntimeModule::EnableRequiredTraceChannels()
{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	Trace::ToggleChannel(TEXT("Frame"), true);
#endif

	// Allow derived classes to enable their specific channels
	OnEnableRequiredTraceChannelsInternal();
}

void FRuntimeModule::OnRecordingStartingInternal()
{
}

void FRuntimeModule::OnRecordingStartedInternal()
{
}

void FRuntimeModule::OnRecordingStartFailedInternal(const FText& FailureReason)
{
}

void FRuntimeModule::OnRecordingStoppedInternal()
{
}

void FRuntimeModule::OnEnableRequiredTraceChannelsInternal()
{
}

} // UE::TraceBasedDebuggers

#undef LOCTEXT_NAMESPACE
#endif // WITH_TRACE_BASED_DEBUGGERS
