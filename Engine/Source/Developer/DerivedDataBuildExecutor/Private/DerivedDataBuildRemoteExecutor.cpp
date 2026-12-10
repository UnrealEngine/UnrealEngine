// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DerivedDataBuildRemoteExecutor.h"

#include "Algo/Find.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "Containers/SharedString.h"
#include "DerivedDataBuild.h"
#include "DerivedDataBuildAction.h"
#include "DerivedDataBuildInputs.h"
#include "DerivedDataBuildOutput.h"
#include "DerivedDataBuildTypes.h"
#include "DerivedDataBuildWorker.h"
#include "DerivedDataBuildWorkerFunctionMap.h"
#include "DerivedDataRequest.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValue.h"
#include "Experimental/ZenServerInterface.h"
#include "Features/IModularFeatures.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Serialization/CompactBinaryPackage.h"
#include "Serialization/CompactBinaryValidation.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "Trace/Trace.h"
#include "ZenServerHttp.h"

#include <atomic>

namespace UE::DerivedData
{

DEFINE_LOG_CATEGORY_STATIC(LogDerivedDataBuildRemoteExecutor, Log, All);

// =====================================================================================
// UE Trace channel and event definitions for DDC remote build executor.
//
// Two channels are exposed:
//   * DDCRemoteExecChannel - per-action state machine, worker registration, queue
//     submission, completion polling. Lightweight; safe to enable in long sessions.
//   * DDCRemoteExecPayloadChannel - emits action / worker descriptor bytes and result
//     main-object bytes. Useful for offline analysis. Opt in via
//     -trace=DDCRemoteExecChannel,DDCRemoteExecPayloadChannel.
//
// All events use NoSync since emission sites already serialize per-request state. The
// primary correlation key is RequestId, a sequential uint32 from the executor's
// NextRequestId counter.
// =====================================================================================

UE_TRACE_CHANNEL_DEFINE(DDCRemoteExecChannel,
	"DDC remote build executor: per-action state transitions, worker registration, queue submission, completion polling.")

UE_TRACE_CHANNEL_DEFINE(DDCRemoteExecPayloadChannel,
	"DDC remote build executor: action and worker descriptor bytes, plus result main-object bytes.")

namespace DDCRemoteExecTrace
{
	// Stage values match the natural order of the request state machine. Emitted with
	// RequestCancel so analysts can see which stage a cancellation interrupted.
	enum class EStage : uint8
	{
		HeuristicGate         = 0,
		WorkerCheck           = 1,
		WorkerObjectUpload    = 2,
		WorkerPackageUpload   = 3,
		ActionSubmit          = 4,
		ResultWait            = 5,
	};

	enum class EHeuristicReason : uint8
	{
		PreResolveFailed      = 0,
		InFlightLimitReached  = 1,
	};

	enum class EFinalStatus : uint8
	{
		Ok                    = 0,
		Error                 = 1,
		Cancel                = 2,
	};
}

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, RequestBegin, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(UE::Trace::AnsiString, Function)
	UE_TRACE_EVENT_FIELD(UE::Trace::AnsiString, Name)
	UE_TRACE_EVENT_FIELD(uint32, InputCount)
	UE_TRACE_EVENT_FIELD(uint64, TotalInputBytes)
	UE_TRACE_EVENT_FIELD(uint8, Priority)
	UE_TRACE_EVENT_FIELD(uint8, QueueMode)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, HeuristicRejected, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint8, Reason)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, WorkerCheck, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint8[], WorkerHash)
	UE_TRACE_EVENT_FIELD(int32, HttpStatus)
	UE_TRACE_EVENT_FIELD(uint8, Existed)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, WorkerObjectUpload, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint8[], WorkerHash)
	UE_TRACE_EVENT_FIELD(uint32, ObjectBytes)
	UE_TRACE_EVENT_FIELD(uint32, NeedCount)
	UE_TRACE_EVENT_FIELD(int32, HttpStatus)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, WorkerPackageUpload, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint8[], WorkerHash)
	UE_TRACE_EVENT_FIELD(uint32, FilesUploaded)
	UE_TRACE_EVENT_FIELD(uint64, BytesUploaded)
	UE_TRACE_EVENT_FIELD(int32, HttpStatus)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, ActionSubmit, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint8[], ActionHash)
	UE_TRACE_EVENT_FIELD(uint64, PackageBytes)
	UE_TRACE_EVENT_FIELD(uint32, AttachmentCount)
	UE_TRACE_EVENT_FIELD(int32, HttpStatus)
	UE_TRACE_EVENT_FIELD(int32, Lsn)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, QueuePollCompleted, NoSync)
	UE_TRACE_EVENT_FIELD(uint8[], TokenPrefix)
	UE_TRACE_EVENT_FIELD(uint32, CompletedCount)
	UE_TRACE_EVENT_FIELD(int32, HttpStatus)
	UE_TRACE_EVENT_FIELD(uint64, DurationCycles)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, QueueExpired, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, InFlightCount)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, ResultReceived, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint32, MainObjectBytes)
	UE_TRACE_EVENT_FIELD(uint32, AttachmentCount)
	UE_TRACE_EVENT_FIELD(uint64, AttachmentTotalBytes)
	UE_TRACE_EVENT_FIELD(int32, HttpStatus)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, RequestCancel, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint8, Stage)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, RequestEnd, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint8, FinalStatus)
	UE_TRACE_EVENT_FIELD(uint64, TotalCycles)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, WorkerDescriptorPayload, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint8[], WorkerHash)
	UE_TRACE_EVENT_FIELD(uint8[], Bytes)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, ActionDescriptorPayload, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint8[], ActionHash)
	UE_TRACE_EVENT_FIELD(uint8[], Bytes)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(DDCRemoteExec, ResultPayload, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint8[], Bytes)
	UE_TRACE_EVENT_FIELD(uint32, AttachmentCount)
	UE_TRACE_EVENT_FIELD(uint64, AttachmentTotalBytes)
UE_TRACE_EVENT_END()

class FRemoteBuildWorkerExecutor;

/**
 * This implements a remote execution interface for Derived Data Build
 * using Zen Structured Compute interfaces to get work done. 
 
 * All build actions are typically submitted to the same Zen server which 
 * is responsible for build outputs (Project Store) and local DDC. This Zen 
 * server is responsible for dispatching the work elsewhere but can also 
 * execute it locally when appropriate.
 *
 * Workers are registered with /compute/workers, and actions are submitted
 * to and collected from a queue owned by this process (see FZenQueueClient).
 * These requests go over the server's compute Unix socket when it has one
 * (see FindZenComputeSocketPath), and to its HTTP endpoint otherwise.
 */

/**
 * Thin client for the new queue-oriented Zen Structured Compute API.
 *
 * Endpoints used:
 *   POST   /compute/queues/remote                     (idempotent queue create)
 *   POST   /compute/queues/{token}/jobs?priority=N    (submit one action package)
 *   GET    /compute/queues/{token}/completed          (batched completion poll)
 *   GET    /compute/queues/{token}/jobs/{lsn}         (fetch one result package)
 *   POST   /compute/queues/{token}/drain              (graceful shutdown)
 *
 * The queue token is a 24-char lowercase hex OID returned by the create call. It is
 * idempotency-key-stable: re-creating with the same key returns the same token until the
 * queue is destroyed or expires (server-side ~15 min idle).
 *
 * All operations are blocking; callers run them off the main thread.
 */
class FZenQueueClient
{
public:
	enum class EPollResult
	{
		Ok,				// queue valid, results array populated (possibly empty)
		QueueExpired,	// queue token is no longer recognized; caller must EnsureQueue() and resubmit
		TransportFailure
	};

	/** The endpoint must be the one that the pool sends to, and must outlive this client. */
	FZenQueueClient(const UE::Zen::FZenServiceEndpoint& InEndpoint, UE::Zen::FZenHttpRequestPool& InPool, FString InIdempotencyKey)
		: Endpoint(InEndpoint)
		, Pool(InPool)
		, IdempotencyKey(MoveTemp(InIdempotencyKey))
	{
		const TCHAR* Section = TEXT("DerivedDataBuildRemoteExecutor");
		GConfig->GetInt(Section, TEXT("QueueMaxRetries"), MaxRetries, GEngineIni);
		GConfig->GetString(Section, TEXT("QueueGateway"), Gateway, GEngineIni);
		GConfig->GetString(Section, TEXT("QueueOrchestrator"), Orchestrator, GEngineIni);
		GConfig->GetString(Section, TEXT("QueueLocalExecution"), LocalExecution, GEngineIni);
		Gateway.TrimStartAndEndInline();
		Orchestrator.TrimStartAndEndInline();
		LocalExecution.TrimStartAndEndInline();
		LocalExecution.ToLowerInline();
	}

	bool HasQueue() const
	{
		FScopeLock Lock(&TokenLock);
		return !QueueToken.IsEmpty();
	}

	FString GetQueueTokenForLogging() const
	{
		FScopeLock Lock(&TokenLock);
		return QueueToken;
	}

	// Copies up to 8 bytes of the (hex) queue token into OutPrefix; remaining bytes are zeroed
	// if the token is shorter or unset. Used by trace events as a compact correlation key.
	void CopyQueueTokenPrefix(uint8 OutPrefix[8]) const
	{
		FScopeLock Lock(&TokenLock);
		const int32 Copy = FMath::Min(8, QueueToken.Len());
		for (int32 i = 0; i < Copy; ++i)
		{
			OutPrefix[i] = (uint8)QueueToken[i];
		}
		for (int32 i = Copy; i < 8; ++i)
		{
			OutPrefix[i] = 0;
		}
	}

	// Establish a queue token. Safe to call repeatedly; no-op if a token is already cached
	// unless bForce is set. Returns true on success.
	bool EnsureQueue(bool bForce = false);

	// Submit a single action package. The package's main object is the action descriptor;
	// attachments are the input values. On success populates OutLsn and returns true.
	// On failure (transport, HTTP error, missing queue) returns false.
	bool SubmitAction(const FCbPackage& ActionPackage, EPriority Priority, int32& OutLsn);

	// Poll for completed actions in this queue. On Ok, OutCompletedLsns is populated (may be empty).
	// On QueueExpired the cached token has been invalidated; caller must EnsureQueue and resubmit.
	EPollResult PollCompleted(TArray<int32>& OutCompletedLsns);

	// Fetch the result package for an LSN that PollCompleted reported as completed.
	// Returns true on 200 OK with a populated package; false on any other status.
	bool FetchResult(int32 Lsn, FCbPackage& OutPackage);
	bool FetchResults(TConstArrayView<int32> Lsns, TArray<FCbPackage>& OutPackages);
	bool SupportsBatchResults() const { return bBatchResults; }

	// Best-effort graceful drain. Idempotent. Should be called on shutdown.
	void Drain();

private:
	// Limits on creating a queue, which the executor does on the game thread while it starts up.
	static constexpr uint32 QueueCreateConnectTimeoutMS = 2000;
	static constexpr uint32 QueueCreateTimeoutMS = 10000;

	const UE::Zen::FZenServiceEndpoint& Endpoint;
	UE::Zen::FZenHttpRequestPool& Pool;
	const FString IdempotencyKey;
	bool bBatchResults = false;
	int32 MaxRetries = -1;
	FString Gateway;
	FString Orchestrator;
	FString LocalExecution;
	bool HasRouteOverride() const { return !Gateway.IsEmpty() || !Orchestrator.IsEmpty() || !LocalExecution.IsEmpty(); }
	bool CheckRoute(FCbObjectView Route) const;

	mutable FCriticalSection TokenLock;
	FString QueueToken;	// 24-char lowercase hex; empty if not yet established
	int32 QueueId = -1;

	// Builds the queue-scoped URI prefix "/compute/queues/{token}". Returns false if no token.
	bool BuildQueueUri(TStringBuilder<128>& OutUri) const;
};

/**
 * Role of a request in getting its worker onto the Zen server. Only one request per worker
 * checks for and uploads it at a time; requests that arrive in the meantime wait for it.
 */
enum class EWorkerUploadRole : uint8
{
	/** Not checking for or uploading the worker. */
	None,
	/** The worker is known to exist on the server. */
	Ready,
	/** Another request is checking for or uploading the worker. */
	Waiting,
	/** This request checks for and uploads the worker on behalf of any waiting requests. */
	Leader,
	/** Coordinated attempts kept failing, so this request checks for and uploads the worker on its own. */
	Independent,
};

class FRemoteBuildExecutionRequest final : public FRequestBase
{
public:
	FRemoteBuildExecutionRequest(
		FRemoteBuildWorkerExecutor& InExecutor,
		uint32 InRequestId,
		const FBuildAction& Action,
		const FOptionalBuildInputs& Inputs,
		const FBuildPolicy& Policy,
		const FBuildWorker& Worker,
		IBuild& BuildSystem,
		IRequestOwner& Owner,
		FOnBuildWorkerActionComplete&& OnComplete);

	~FRemoteBuildExecutionRequest() final;

	// IRequest interface
	void SetPriority(EPriority Priority) final
	{
	}

	void Cancel() final
	{
		bCancelPending.store(true, std::memory_order_relaxed);
		Wait();
	}

	void Wait() final
	{
		CompletionEvent->Wait();
	}

private:

	struct FRemoteExecutionState
	{
		const FBuildAction BuildAction;
		const FOptionalBuildInputs BuildInputs;
		const FBuildWorker& BuildWorker;
		IBuild& BuildSystem;
		IRequestOwner& Owner;
		FBuildPolicy BuildPolicy;

		FIoHash WorkerDescriptionId;
		FIoHash ActionId;

		FCbObject WorkerDescriptor;
		FCbObject Action;

		// Step 1: Query if worker exists
		// Step 1a: Post Worker object
		// Step 1b: Post Worker package which contains missing blobs
		// Step 2: Submit the action package with all inputs to the queue
		// Step 3: The executor's polling thread fetches the result package and delivers it

		TSet<FIoHash> NeedHashes;
		FCbPackage ResultPackage;
	};

	FRemoteExecutionState State;
	FOnBuildWorkerActionComplete CompletionCallback;
	FRemoteBuildWorkerExecutor& Executor;
	FEventRef CompletionEvent{EEventMode::ManualReset};
	std::atomic<bool> bCancelPending;
	bool bHeuristicBuildStarted;

	int32 QueueLsn = -1;
	bool bQueueResultReceived = false;

	// Leader or Independent while this request is checking for or uploading its worker,
	// otherwise None. Released by FinishWorkerStage, or by the destructor if the request ends
	// during the worker stage.
	EWorkerUploadRole WorkerUploadRole = EWorkerUploadRole::None;

	// Cycle counter at the moment the action was successfully submitted to the queue. 0 means
	// not yet submitted. Read by the executor's polling thread under InFlightLock to enforce
	// a client-side per-request deadline (catches actions whose LSN is never reported on the
	// /completed endpoint, e.g. server-side worker crashes).
	uint64 SubmissionCycles = 0;

	// UE Trace correlation. RequestId is assigned by the executor at Build()-entry time and
	// is the primary key tying together all DDCRemoteExec* events for this request.
	// BeginCycles is captured in the ctor for RequestEnd's TotalCycles field. LastStage
	// is updated as the request transitions and emitted with RequestCancel; it is atomic
	// because the polling thread's cancellation sweep may observe it from another thread.
	const uint32 RequestId;
	const uint64 BeginCycles;
	std::atomic<uint8> LastStage{(uint8)DDCRemoteExecTrace::EStage::HeuristicGate};
	uint8 FinalStatus = (uint8)DDCRemoteExecTrace::EFinalStatus::Error;

	// General utility methods
	static FCbObject BuildWorkerDescriptor(const FBuildWorker& Worker, const int TimeoutSeconds, const bool bDeclareStreamTransport);
	void PrepareActionForPost();
	FCbPackage BuildActionPackage();

	bool ProcessCancellation();
	bool CheckWorkerResponse(const UE::Zen::FZenHttpRequest& Request, UE::Zen::FZenHttpRequest::Result Result, const TCHAR* Operation, bool bAllowMissing);

	// Async steps (worker stage)
	void DetermineIfWorkerExists_Async();
	void PostWorkerObject_Async();
	void PostWorkerPackage_Async();

	// Ends this request's worker stage if it is the leader or independent, recording whether
	// the worker is now on the server and resuming any requests waiting for it.
	void FinishWorkerStage(bool bReady);

	// Called on a task when the leader that this request was waiting for finishes. Proceeds to
	// action submission if the worker is ready, otherwise checks for the worker again.
	void OnWorkerUploadFinished(bool bReady);

	// Invoked once the worker is confirmed/uploaded.
	void BeginActionSubmission();

	// Async steps (action stage)
	void SubmitActionToQueue_Async();

	// Decode the result FCbPackage and invoke the completion callback with the build output.
	// Called by OnQueueResultReceived on the executor's polling thread.
	void DeliverBuildOutput();

	// Helpers used by the queue-mode polling thread to terminate a request from outside the
	// normal completion path. Both call Owner.End and trigger the completion event.
	void DeliverError(const TCHAR* Reason);
	void DeliverCancel();

	// Called by the executor's polling thread when a fetched result package is available for
	// this request's LSN. Performs cancellation and decode-and-deliver inline (the polling
	// thread has already paid the HTTP cost via FetchResult).
	void OnQueueResultReceived(FCbPackage&& Package);

	friend class FRemoteBuildWorkerExecutor;
};

/**
 * Finds the Unix socket that the Zen server serves compute requests on. A server started with
 * --compute-transport=unix-socket accepts compute requests only on that socket, and one started
 * with --compute-transport=both accepts them there as well as on its HTTP port.
 *
 * The path comes from [DerivedDataBuildRemoteExecutor] ComputeSocketPath if it is set, otherwise
 * from Compute.Socket in the server's /health/info. A server that does not publish Compute is
 * assumed to use its default path, <DataRoot>/sockets/compute.sock, and bOutGuessed is set.
 * Returns an empty string when the server is not local or publishes no compute socket.
 */
static FString FindZenComputeSocketPath(const UE::Zen::FZenServiceInstance& ZenServiceInstance, bool& bOutGuessed)
{
	bOutGuessed = false;
	FString ConfigPath;
	if (GConfig->GetString(TEXT("DerivedDataBuildRemoteExecutor"), TEXT("ComputeSocketPath"), ConfigPath, GEngineIni) && !ConfigPath.IsEmpty())
	{
		return ConfigPath;
	}

	if (!ZenServiceInstance.IsServiceRunningLocally())
	{
		return FString();
	}

	UE::Zen::FZenHttpRequest Request(ZenServiceInstance.GetEndpoint(), /*bLogErrors*/ false, /*ConnectTimeoutMS*/ 2000, /*TimeoutMS*/ 10000);
	if (Request.PerformBlockingDownload(TEXTVIEW("/health/info"), nullptr, UE::Zen::EContentType::CbObject) != UE::Zen::FZenHttpRequest::Result::Success
		|| !UE::Zen::IsSuccessCode(Request.GetResponseCode()))
	{
		return FString();
	}

	const FCbObjectView Info = Request.GetResponseAsObject();
	FCbFieldView Compute = Info[ANSITEXTVIEW("Compute")];
	if (Compute.IsObject())
	{
		return FString(Compute.AsObjectView()[ANSITEXTVIEW("Socket")].AsString());
	}

	const FString DataRoot(Info[ANSITEXTVIEW("DataRoot")].AsString());
	if (DataRoot.IsEmpty())
	{
		return FString();
	}
	bOutGuessed = true;
	return FPaths::Combine(DataRoot, TEXT("sockets"), TEXT("compute.sock"));
}

/** Returns true if the compute service answers on the endpoint. Logs nothing on failure. */
static bool IsZenComputeReachable(const UE::Zen::FZenServiceEndpoint& Endpoint, FString& OutFailure)
{
	UE::Zen::FZenHttpRequest Request(Endpoint, /*bLogErrors*/ false, /*ConnectTimeoutMS*/ 2000, /*TimeoutMS*/ 10000);
	if (Request.PerformBlockingDownload(TEXTVIEW("/compute/workers"), nullptr, UE::Zen::EContentType::CbObject) != UE::Zen::FZenHttpRequest::Result::Success)
	{
		OutFailure = FString::Printf(TEXT("curl error %d (%ls)"), int32(Request.GetErrorCode()), *FString(Request.GetError()));
		return false;
	}
	if (!UE::Zen::IsSuccessCode(Request.GetResponseCode()))
	{
		OutFailure = FString::Printf(TEXT("HTTP %d"), Request.GetResponseCode());
		return false;
	}
	return true;
}

class FRemoteBuildWorkerExecutor final: public IBuildWorkerExecutor, FRunnable
{
public:
	FRemoteBuildWorkerExecutor()
	: GlobalExecutionTimeoutSeconds(-1)
	, bEnabled(false)
	{
		check(IsInGameThread()); // initialization from the main thread is expected to allow config reading for the limiting heuristics
		check(GConfig && GConfig->IsReadyForUse());

		bool bConfigEnabled = false;
		GConfig->GetBool(TEXT("DerivedDataBuildRemoteExecutor"), TEXT("bEnabled"), bConfigEnabled, GEngineIni);
		GConfig->GetInt(TEXT("DerivedDataBuildRemoteExecutor"), TEXT("GlobalExecutionTimeoutSeconds"), GlobalExecutionTimeoutSeconds, GEngineIni);
		GConfig->GetInt(TEXT("DerivedDataBuildRemoteExecutor"), TEXT("QueueRequestTimeoutSeconds"), QueueRequestTimeoutSeconds, GEngineIni);
		GConfig->GetBool(TEXT("DerivedDataBuildRemoteExecutor"), TEXT("bUseComputeSocket"), bUseComputeSocket, GEngineIni);
		GConfig->GetBool(TEXT("DerivedDataBuildRemoteExecutor"), TEXT("bEnableStreamingWorkers"), bEnableStreamingWorkers, GEngineIni);

		if (bConfigEnabled || FParse::Param(FCommandLine::Get(), TEXT("DDC2RemoteExecution")))
		{
			ScopeZenService = MakeUnique<UE::Zen::FScopeZenService>();
			UE::Zen::FZenServiceInstance& ZenServiceInstance = ScopeZenService->GetInstance();
			if (ZenServiceInstance.IsServiceRunning())
			{
				// Every request in RequestPool is a compute request, so the pool uses the server's
				// compute socket when it has one and its HTTP endpoint otherwise.
				ComputeEndpoint = ZenServiceInstance.GetEndpoint();
				if (bUseComputeSocket)
				{
					bool bGuessedSocketPath = false;
					const FString SocketPath = FindZenComputeSocketPath(ZenServiceInstance, bGuessedSocketPath);
					if (SocketPath.IsEmpty())
					{
						// The server has no compute socket, or is not on this machine.
					}
					else if (!SocketPath.EndsWith(TEXT(".sock")))
					{
						UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
							"DDC remote build executor: ignoring compute socket '%ls' because Unix socket paths must end in .sock",
							*SocketPath);
					}
					else
					{
						const UE::Zen::FZenServiceEndpoint SocketEndpoint(SocketPath, 0);
						FString Failure;
						if (IsZenComputeReachable(SocketEndpoint, Failure))
						{
							ComputeEndpoint = SocketEndpoint;
							UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display,
								"DDC remote build executor sending compute requests over the Unix socket '%ls'", *SocketPath);
						}
						else if (bGuessedSocketPath)
						{
							// Most servers that do not publish their compute transport have no socket.
							UE_LOGF(LogDerivedDataBuildRemoteExecutor, Log,
								"DDC remote build executor found no compute socket at '%ls' (%ls); sending compute requests to %ls",
								*SocketPath, *Failure, *ComputeEndpoint.GetURL());
						}
						else
						{
							UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display,
								"DDC remote build executor could not use the compute socket '%ls' (%ls); sending compute requests to %ls",
								*SocketPath, *Failure, *ComputeEndpoint.GetURL());
						}
					}
				}
				RequestPool = MakeUnique<UE::Zen::FZenHttpRequestPool>(ComputeEndpoint);

				// Set up the queue client before starting the processing thread, because Run()
				// reads QueueClient as soon as the thread starts.
				// Idempotency key is per-editor-instance; surviving the same process keeps
				// the same queue (helpful across executor reconstruction). A new editor
				// process gets a fresh queue.
				FString IdempotencyKey = FApp::GetInstanceId().ToString(EGuidFormats::DigitsWithHyphens);
				QueueClient = MakeUnique<FZenQueueClient>(ComputeEndpoint, *RequestPool, MoveTemp(IdempotencyKey));

				if (QueueClient->EnsureQueue())
				{
					const uint64 NewCreates = Stats.TotalQueueCreates.fetch_add(1, std::memory_order_relaxed) + 1;
					TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalQueueCreates"), int64(NewCreates));
					UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display,
						"DDC remote build executor using compute queue (token=%ls)",
						*QueueClient->GetQueueTokenForLogging());

					ProcessingThreadEvent = FPlatformProcess::GetSynchEventFromPool(/* bIsManualReset = */ false);
					ProcessingThread = TUniquePtr<FRunnableThread>(FRunnableThread::Create(this, TEXT("FRemoteBuildWorkerExecutor"), 0, TPri_BelowNormal));
					bEnabled = ProcessingThread.IsValid();
				}
				else
				{
					UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
						"DDC remote build executor: failed to create a compute queue on the Zen server; remote execution is disabled for this session");
				}
			}

			if (bEnabled)
			{
				IModularFeatures::Get().RegisterModularFeature(IBuildWorkerExecutor::FeatureName, this);
			}
			else
			{
				// Cleanup: bEnabled is false because ProcessingThread is null/invalid (or was
				// never created because the service wasn't running). Only release what was
				// actually allocated; the queue client, request pool and ProcessingThreadEvent
				// are all null if we never reached the IsServiceRunning() branch.
				bProcessingThreadRunning = false;
				if (QueueClient.IsValid())
				{
					QueueClient->Drain();
					QueueClient.Reset();
				}
				RequestPool.Reset();
				if (ProcessingThreadEvent != nullptr)
				{
					FPlatformProcess::ReturnSynchEventToPool(ProcessingThreadEvent);
					ProcessingThreadEvent = nullptr;
				}
				ScopeZenService.Reset();
			}
		}

	}

	virtual ~FRemoteBuildWorkerExecutor()
	{
		if (bEnabled)
		{
			IModularFeatures::Get().UnregisterModularFeature(IBuildWorkerExecutor::FeatureName, this);
			FunctionWorkers.ShutDown();
			bProcessingThreadRunning = false;
			ProcessingThreadEvent->Trigger();
			ProcessingThread->WaitForCompletion();
			// Destroy the thread before returning the event: the thread's destructor calls Stop() on
			// this runnable, which triggers ProcessingThreadEvent.
			ProcessingThread.Reset();
			FPlatformProcess::ReturnSynchEventToPool(ProcessingThreadEvent);
			ProcessingThreadEvent = nullptr;

			// Fail any requests still waiting for a worker upload so their owners don't hang on Wait().
			TArray<FRemoteBuildExecutionRequest*> WorkerUploadWaiters;
			{
				FScopeLock Lock(&WorkerLock);
				for (TPair<FIoHash, FWorkerUploadState>& Pair : WorkerUploads)
				{
					WorkerUploadWaiters.Append(MoveTemp(Pair.Value.Waiters));
				}
				WorkerUploads.Empty();
			}
			for (FRemoteBuildExecutionRequest* Request : WorkerUploadWaiters)
			{
				Request->DeliverError(TEXT("executor shut down while waiting for a worker upload"));
			}

			// Drain the server-side queue last so the polling thread is guaranteed quiesced
			// before we issue the drain. Drain itself is best-effort and never blocks long.
			if (QueueClient.IsValid())
			{
				QueueClient->Drain();
			}
		}
	}

	void AddWorker(TNotNull<const FBuildWorker*> Worker) final
	{
		if (Algo::Find(GetHostPlatforms(), Worker->GetHostPlatform()))
		{
			FunctionWorkers.AddWorker(Worker);
		}
	}

	void RemoveWorker(TNotNull<const FBuildWorker*> Worker) final
	{
		if (Algo::Find(GetHostPlatforms(), Worker->GetHostPlatform()))
		{
			FunctionWorkers.RemoveWorker(Worker);
		}
	}

	void SetWorkersPending(bool bPending) final
	{
		FunctionWorkers.SetWorkersPending(bPending);
	}

	void Build(
		const FBuildAction& Action,
		const FOptionalBuildInputs& Inputs,
		const FBuildPolicy& Policy,
		IBuild& BuildSystem,
		IRequestOwner& Owner,
		FOnBuildWorkerActionComplete&& OnComplete) final
	{
		FunctionWorkers.FindWorker(Action, Owner,
			[this, Action, Inputs, Policy, &BuildSystem, &Owner, OnComplete = MoveTemp(OnComplete)](const FBuildWorker* Worker, EStatus Status) mutable
			{
				if (!Worker)
				{
					OnComplete({Action.GetKey(), {}, {}, Status});
					return;
				}
				BuildWithWorker(*Worker, Action, Inputs, Policy, BuildSystem, Owner, MoveTemp(OnComplete));
			});
	}

	void BuildWithWorker(
		const FBuildWorker& Worker,
		const FBuildAction& Action,
		const FOptionalBuildInputs& Inputs,
		const FBuildPolicy& Policy,
		IBuild& BuildSystem,
		IRequestOwner& Owner,
		FOnBuildWorkerActionComplete&& OnComplete)
	{
		// Allocate a request id up front so HeuristicRejected events can correlate with
		// any later RequestEnd (in the rare case Build is called more than once for the
		// same logical action). Successful builds pass this id into the request ctor.
		const uint32 NewRequestId = NextRequestId.fetch_add(1, std::memory_order_relaxed);

		{
			TArray<FUtf8StringView> MissingInputs;
			uint64 TotalInputSize = 0;
			uint64 TotalMissingInputSize = 0;

			Action.IterateInputs([&MissingInputs, &Inputs, &TotalInputSize, &TotalMissingInputSize] (FUtf8StringView Key, const FIoHash& RawHash, uint64 RawSize)
				{
					if (Inputs.IsNull() || Inputs.Get().FindInput(Key).IsNull())
					{
						MissingInputs.Emplace(Key);
						TotalMissingInputSize += RawSize;
					}
					TotalInputSize += RawSize;
				});

			if (!LimitingHeuristics.PassesPreResolveRequirements(TotalInputSize, TotalMissingInputSize))
			{
				UE_TRACE_LOG(DDCRemoteExec, HeuristicRejected, DDCRemoteExecChannel)
					<< HeuristicRejected.RequestId(NewRequestId)
					<< HeuristicRejected.Reason((uint8)DDCRemoteExecTrace::EHeuristicReason::PreResolveFailed);
				OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
				return;
			}

			if (!MissingInputs.IsEmpty())
			{
				OnComplete({Action.GetKey(), {}, MissingInputs, EStatus::Ok});
				return;
			}
		}

		new FRemoteBuildExecutionRequest(*this, NewRequestId, Action, Inputs, Policy, Worker, BuildSystem, Owner, MoveTemp(OnComplete));
	}

	TConstArrayView<FUtf8StringView> GetHostPlatforms() const final
	{
		static constexpr FUtf8StringView HostPlatforms[]{UTF8TEXTVIEW("Win64"), UTF8TEXTVIEW("Linux"), UTF8TEXTVIEW("Mac")};
		return HostPlatforms;
	}

	void DumpStats()
	{
		if (Stats.TotalRemoteBuilds.load() == 0)
		{
			return;
		}

		Stats.Dump();
	}

	uint32 Run() final
	{
		bProcessingThreadRunning = true;
		while (bProcessingThreadRunning)
		{
			// Tick the polling loop. Submission is handled by request threads via
			// SubmitActionToQueue_Async; this thread only polls for and delivers results.
			TickQueueMode();
			if (bProcessingThreadRunning)
			{
				// Adaptive: 250ms when in-flight work exists, 2s when idle. Bounded so the
				// queue stays under the server's 15-min idle expiry. Stop() triggers the event
				// to end the wait early.
				bool bHasInFlight;
				{
					FScopeLock Lock(&InFlightLock);
					bHasInFlight = InFlightByLsn.Num() > 0;
				}
				ProcessingThreadEvent->Wait(bHasInFlight ? 250 : 2000);
			}
		}
		return 0;
	}

	void Stop() final
	{
		bProcessingThreadRunning = false;
		// Wake the polling loop out of its wait so that it observes bProcessingThreadRunning and exits.
		if (ProcessingThreadEvent != nullptr)
		{
			ProcessingThreadEvent->Trigger();
		}
	}

	void Exit() final
	{
		// Cancel any in-flight requests so their owners don't hang on Wait().
		TArray<FRemoteBuildExecutionRequest*> ToCancel;
		{
			FScopeLock Lock(&InFlightLock);
			InFlightByLsn.GenerateValueArray(ToCancel);
			InFlightByLsn.Empty();
		}
		for (FRemoteBuildExecutionRequest* Request : ToCancel)
		{
			Request->DeliverCancel();
		}
	}

private:
	struct FStats
	{
		std::atomic<uint64> TotalRemoteBuilds{0};
		std::atomic<uint32> InFlightRemoteBuilds{0};

		std::atomic<uint64> TotalSuccessfulRemoteBuilds{0};
		std::atomic<uint64> TotalErroredRemoteBuilds{0};
		std::atomic<uint64> TotalCancelledRemoteBuilds{0};

		struct FBlobStat
		{
			std::atomic<uint64> Quantity{0};
			std::atomic<uint64> Bytes{0};

			void AddBlob(uint64 InBytes)
			{
				Quantity.fetch_add(1, std::memory_order_relaxed);
				Bytes.fetch_add(InBytes, std::memory_order_relaxed);
			}
		};
		FBlobStat TotalWorkerObjectsUploaded;
		FBlobStat TotalWorkerPackagesUploaded;
		FBlobStat TotalActionPackagesUploaded;

		FBlobStat TotalObjectsDownloaded;
		FBlobStat TotalPackagesDownloaded;

		// Requests that skipped the worker check because the worker was known to be on the
		// server, and requests that waited for another request to check for or upload it.
		std::atomic<uint64> TotalWorkerChecksSkipped{0};
		std::atomic<uint64> TotalWorkerUploadWaits{0};

		// Compute queue counters.
		std::atomic<uint64> TotalQueueCreates{0};
		std::atomic<uint64> TotalQueueExpiries{0};
		std::atomic<uint64> TotalCompletedPolls{0};
		std::atomic<uint64> TotalLsnsCompleted{0};
		std::atomic<uint64> ResultBatches{0};
		std::atomic<uint64> BatchedResults{0};
		std::atomic<uint64> TotalSubmitFailures{0};
		std::atomic<uint64> TotalQueueTimeouts{0};

		void Dump()
		{
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "");
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "DDC Remote Execution Stats");
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "==========================");
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Total remote builds", TotalRemoteBuilds.load());
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Successful remote builds", TotalSuccessfulRemoteBuilds.load());
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Errored remote builds", TotalErroredRemoteBuilds.load());
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Cancelled remote builds", TotalCancelledRemoteBuilds.load());

			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Uploaded worker objects (quantity)", TotalWorkerObjectsUploaded.Quantity.load());
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Uploaded worker objects (KB)", TotalWorkerObjectsUploaded.Bytes.load()/1024);
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Uploaded worker packages (quantity)", TotalWorkerPackagesUploaded.Quantity.load());
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Uploaded worker packages (KB)", TotalWorkerPackagesUploaded.Bytes.load() / 1024);
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Worker checks skipped (cached)", TotalWorkerChecksSkipped.load());
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Waited for worker upload", TotalWorkerUploadWaits.load());

			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Uploaded action packages (quantity)", TotalActionPackagesUploaded.Quantity.load());
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Uploaded action packages (KB)", TotalActionPackagesUploaded.Bytes.load() / 1024);

			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Downloaded packages (quantity)", TotalPackagesDownloaded.Quantity.load());
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Downloaded packages (KB)", TotalPackagesDownloaded.Bytes.load() / 1024);

			if (TotalQueueCreates.load() > 0)
			{
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Queue creates", TotalQueueCreates.load());
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Queue expiries observed", TotalQueueExpiries.load());
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Completed polls", TotalCompletedPolls.load());
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "LSNs completed", TotalLsnsCompleted.load());
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Result batch downloads", ResultBatches.load());
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Results in batches", BatchedResults.load());
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Submit failures", TotalSubmitFailures.load());
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Queue timeouts", TotalQueueTimeouts.load());
			}
		}
	};

	// Temporary heuristics until a scheduler makes higher level decisions about how to limit remote execution of builds
	class FLimitingHeuristics
	{
	public:
		FLimitingHeuristics()
		{
			check(IsInGameThread()); // initialization from the main thread is expected to allow config reading for the limiting heuristics
			check(GConfig && GConfig->IsReadyForUse());
			const TCHAR* Section = TEXT("DerivedDataBuildRemoteExecutor.LimitingHeuristics");
			GConfig->GetBool(Section, TEXT("bEnableLimits"), bEnableLimits, GEngineIni);

			int32 SignedMaxTotalRemoteBuilds{MAX_int32};
			GConfig->GetInt(Section, TEXT("MaxTotalRemoteBuilds"), SignedMaxTotalRemoteBuilds, GEngineIni);
			if ((SignedMaxTotalRemoteBuilds >= 0) && (SignedMaxTotalRemoteBuilds < MAX_int32))
			{
				MaxTotalRemoteBuilds = (uint64)SignedMaxTotalRemoteBuilds;
			}

			int32 SignedMaxInFlightRemoteBuilds{MAX_int32};
			GConfig->GetInt(Section, TEXT("MaxInFlightRemoteBuilds"), SignedMaxInFlightRemoteBuilds, GEngineIni);
			if ((SignedMaxInFlightRemoteBuilds >= 0) && (SignedMaxInFlightRemoteBuilds < MAX_int32))
			{
				MaxInFlightRemoteBuilds = (uint32)SignedMaxInFlightRemoteBuilds;
			}

			int32 SignedMinInputSizeForRemoteBuilds{0};
			GConfig->GetInt(Section, TEXT("MinInputSizeForRemoteBuilds"), SignedMinInputSizeForRemoteBuilds, GEngineIni);
			if ((SignedMinInputSizeForRemoteBuilds >= 0) && (SignedMinInputSizeForRemoteBuilds < MAX_int32))
			{
				MinInputSizeForRemoteBuilds = (uint64)SignedMinInputSizeForRemoteBuilds;
			}

			int32 SignedMaxInputSizeForRemoteBuilds{MAX_int32};
			GConfig->GetInt(Section, TEXT("MaxInputSizeForRemoteBuilds"), SignedMaxInputSizeForRemoteBuilds, GEngineIni);
			if ((SignedMaxInputSizeForRemoteBuilds >= 0) && (SignedMaxInputSizeForRemoteBuilds < MAX_int32))
			{
				MaxInputSizeForRemoteBuilds = (uint64)SignedMaxInputSizeForRemoteBuilds;
			}

			int32 SignedMaxMissingInputSizeForRemoteBuilds{MAX_int32};
			GConfig->GetInt(Section, TEXT("MaxMissingInputSizeForRemoteBuilds"), SignedMaxMissingInputSizeForRemoteBuilds, GEngineIni);
			if ((SignedMaxMissingInputSizeForRemoteBuilds >= 0) && (SignedMaxMissingInputSizeForRemoteBuilds < MAX_int32))
			{
				MaxMissingInputSizeForRemoteBuilds = (uint64)SignedMaxMissingInputSizeForRemoteBuilds;
			}
		}

		bool PassesPreResolveRequirements(uint64 InputSize, uint64 MissingInputSize)
		{
			if (!bEnableLimits)
			{
				return true;
			}

			if (InputSize < MinInputSizeForRemoteBuilds)
			{
				return false;
			}

			if (InputSize > MaxInputSizeForRemoteBuilds)
			{
				return false;
			}

			if (MissingInputSize > MaxMissingInputSizeForRemoteBuilds)
			{
				return false;
			}

			return true;
		}

		bool TryStartNewBuild(FStats& InStats)
		{
			// Increment unconditionally so the stats dump shows traffic even when limits are
			// disabled. The pre-add value returned by fetch_add is unique per-thread, which is
			// what the limit check below relies on; rejected builds decrement back to net-zero.
			const uint64 PrevTotal = InStats.TotalRemoteBuilds.fetch_add(1, std::memory_order_relaxed);

			if (!bEnableLimits)
			{
				return true;
			}

			if (PrevTotal >= MaxTotalRemoteBuilds)
			{
				InStats.TotalRemoteBuilds.fetch_sub(1, std::memory_order_relaxed);
				return false;
			}

			if ((InStats.InFlightRemoteBuilds.fetch_add(1, std::memory_order_relaxed) >= MaxInFlightRemoteBuilds))
			{
				InStats.TotalRemoteBuilds.fetch_sub(1, std::memory_order_relaxed);
				InStats.InFlightRemoteBuilds.fetch_sub(1, std::memory_order_relaxed);
				return false;
			}

			return true;
		}

		void FinishBuild(FStats& InStats)
		{
			InStats.InFlightRemoteBuilds.fetch_sub(1, std::memory_order_relaxed);
		}

	private:
		uint64 MaxTotalRemoteBuilds{MAX_uint64};
		uint32 MaxInFlightRemoteBuilds{MAX_uint32};
		uint64 MinInputSizeForRemoteBuilds{0};
		uint64 MaxInputSizeForRemoteBuilds{MAX_uint64};
		uint64 MaxMissingInputSizeForRemoteBuilds{MAX_uint64};
		bool bEnableLimits{false};
	};

	friend class FRemoteBuildExecutionRequest;

	// Queue-mode helpers, called from the request and from the polling thread.
	void RegisterInFlight(int32 Lsn, FRemoteBuildExecutionRequest* Request);
	void UnregisterInFlight(int32 Lsn, const FRemoteBuildExecutionRequest* Request);

	// One iteration of the queue-mode polling thread body. Sweeps cancelled requests, polls
	// for completed LSNs, and dispatches result fetches.
	void TickQueueMode();

	// Worker upload coordination, called from requests.
	//
	// GetWorkerDescriptor returns the cached descriptor and hash for the worker, building it on
	// first use. JoinWorkerUpload decides the request's role for the worker with this descriptor
	// hash; if it returns Waiting, the request has been added to the waiters and may be resumed
	// on another thread before JoinWorkerUpload returns, so the caller must not touch it again.
	// FinishWorkerUpload ends a Leader or Independent role and resumes any waiters.
	void GetWorkerDescriptor(const FBuildWorker& Worker, FCbObject& OutDescriptor, FIoHash& OutHash);
	EWorkerUploadRole JoinWorkerUpload(const FIoHash& WorkerHash, FRemoteBuildExecutionRequest* Request);
	void FinishWorkerUpload(const FIoHash& WorkerHash, EWorkerUploadRole Role, bool bReady);

	struct FWorkerDescriptor
	{
		FCbObject Object;
		FIoHash Hash;
	};

	struct FWorkerUploadState
	{
		TArray<FRemoteBuildExecutionRequest*> Waiters;
		int32 FailedAttempts = 0;
		bool bReady = false;
		bool bHasLeader = false;
	};

	// After this many failed leader attempts in a row for a worker, requests stop waiting on a
	// leader and check for or upload the worker independently, so that a server that keeps
	// failing slowly is not hit by one request at a time.
	static constexpr int32 MaxCoordinatedWorkerUploadAttempts = 3;

	FStats Stats;
	FLimitingHeuristics LimitingHeuristics;
	TUniquePtr<FRunnableThread> ProcessingThread;
	FEvent* ProcessingThreadEvent = nullptr;
	int GlobalExecutionTimeoutSeconds;
	int QueueRequestTimeoutSeconds = 1800; // client-side per-request deadline; -1 disables. Default 30 min.
	TUniquePtr<UE::Zen::FScopeZenService> ScopeZenService;
	// Sends every request to the compute service, over its Unix socket when it has one.
	UE::Zen::FZenServiceEndpoint ComputeEndpoint;
	TUniquePtr<UE::Zen::FZenHttpRequestPool> RequestPool;
	bool bEnabled;
	// Send compute requests over the server's compute Unix socket when it has one. See FindZenComputeSocketPath.
	bool bUseComputeSocket = true;
	// Declare the stream transport for workers that report it, so the compute service can keep them
	// running and serve them actions over a stream.
	bool bEnableStreamingWorkers = false;
	std::atomic<bool> bProcessingThreadRunning;

	TUniquePtr<FZenQueueClient> QueueClient;
	FCriticalSection InFlightLock;
	TMap<int32, FRemoteBuildExecutionRequest*> InFlightByLsn;

	// Worker descriptors by worker key, and the upload state of each worker on the server by
	// descriptor hash. The descriptor depends only on the worker and GlobalExecutionTimeoutSeconds.
	FCriticalSection WorkerLock;
	TMap<FBuildWorkerKey, FWorkerDescriptor> WorkerDescriptors;
	TMap<FIoHash, FWorkerUploadState> WorkerUploads;

	// Sequential id source for trace event correlation. 0 is reserved for "unset"; first
	// request gets 1. uint32 wraps around at 4 billion, which we will never see.
	std::atomic<uint32> NextRequestId{1};

	// Live count of requests that have passed all heuristic gates and not yet been
	// destroyed. Tracked here (rather than via FStats.InFlightRemoteBuilds) because the
	// FStats counter is only updated when LimitingHeuristics.bEnableLimits is true, which
	// makes it unreliable as a trace gauge. Emitted as the DDCRemoteExec::InFlight counter.
	std::atomic<int32> InFlightCount{0};

	FBuildWorkerFunctionMap FunctionWorkers{UTF8TEXTVIEW("remote")};
};

FRemoteBuildExecutionRequest::FRemoteBuildExecutionRequest(
	FRemoteBuildWorkerExecutor& InExecutor,
	uint32 InRequestId,
	const FBuildAction& Action,
	const FOptionalBuildInputs& Inputs,
	const FBuildPolicy& Policy,
	const FBuildWorker& Worker,
	IBuild& BuildSystem,
	IRequestOwner& Owner,
	FOnBuildWorkerActionComplete&& OnComplete)
: State{Action, Inputs, Worker, BuildSystem, Owner, Policy}
, CompletionCallback(MoveTemp(OnComplete))
, Executor(InExecutor)
, bCancelPending(false)
, bHeuristicBuildStarted(false)
, RequestId(InRequestId)
, BeginCycles(FPlatformTime::Cycles64())
{
	Owner.Begin(this);

	// Emit RequestBegin. Recompute input count/bytes inside the channel-enabled gate so
	// the iteration cost is paid only when tracing is active.
	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(DDCRemoteExecChannel))
	{
		uint32 InputCount = 0;
		uint64 InputBytes = 0;
		Action.IterateInputs([&InputCount, &InputBytes](FUtf8StringView, const FIoHash&, uint64 RawSize)
			{
				++InputCount;
				InputBytes += RawSize;
			});

		const FUtf8StringView FunctionView = Action.GetFunction();
		const FSharedString& Name = Action.GetName();
		auto NameUtf8 = StringCast<UTF8CHAR>(*Name, Name.Len());
		UE_TRACE_LOG(DDCRemoteExec, RequestBegin, DDCRemoteExecChannel)
			<< RequestBegin.RequestId(RequestId)
			<< RequestBegin.Function(reinterpret_cast<const ANSICHAR*>(FunctionView.GetData()), uint32(FunctionView.Len()))
			<< RequestBegin.Name(reinterpret_cast<const ANSICHAR*>(NameUtf8.Get()), uint32(NameUtf8.Length()))
			<< RequestBegin.InputCount(InputCount)
			<< RequestBegin.TotalInputBytes(InputBytes)
			<< RequestBegin.Priority((uint8)Owner.GetPriority())
			<< RequestBegin.QueueMode(1);
	}

	if (!Executor.LimitingHeuristics.TryStartNewBuild(Executor.Stats))
	{
		UE_TRACE_LOG(DDCRemoteExec, HeuristicRejected, DDCRemoteExecChannel)
			<< HeuristicRejected.RequestId(RequestId)
			<< HeuristicRejected.Reason((uint8)DDCRemoteExecTrace::EHeuristicReason::InFlightLimitReached);

		State.Owner.End(this, [this]
			{
				CompletionCallback({ State.BuildAction.GetKey(), {}, {}, EStatus::Error });
				CompletionEvent->Trigger();
			});
		return;
	}

	bHeuristicBuildStarted = true;

	const int32 NewInFlight = Executor.InFlightCount.fetch_add(1, std::memory_order_relaxed) + 1;
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::InFlight"), NewInFlight);
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalRemoteBuilds"), int64(Executor.Stats.TotalRemoteBuilds.load(std::memory_order_relaxed)));

	DetermineIfWorkerExists_Async();
}

FRemoteBuildExecutionRequest::~FRemoteBuildExecutionRequest()
{
	// Defensive: the request must be removed from the executor's LSN map before destruction.
	// The completion / cancellation paths handle this; this is a safety net for any flow that
	// drops the request without going through those paths.
	if (QueueLsn != -1 && !bQueueResultReceived)
	{
		Executor.UnregisterInFlight(QueueLsn, this);
	}

	// A request that ends during its worker stage (error or cancellation) is destroyed as soon
	// as it calls Owner.End, so this is where a failed leader hands off to its waiters.
	FinishWorkerStage(/*bReady*/ false);

	UE_TRACE_LOG(DDCRemoteExec, RequestEnd, DDCRemoteExecChannel)
		<< RequestEnd.RequestId(RequestId)
		<< RequestEnd.FinalStatus(FinalStatus)
		<< RequestEnd.TotalCycles(FPlatformTime::Cycles64() - BeginCycles);

	if (bHeuristicBuildStarted)
	{
		Executor.LimitingHeuristics.FinishBuild(Executor.Stats);
		const int32 NewInFlight = Executor.InFlightCount.fetch_sub(1, std::memory_order_relaxed) - 1;
		TRACE_INT_VALUE(TEXT("DDCRemoteExec::InFlight"), NewInFlight);
	}
}

FCbObject FRemoteBuildExecutionRequest::BuildWorkerDescriptor(const FBuildWorker& Worker, const int TimeoutSeconds, const bool bDeclareStreamTransport)
{
	FCbWriter WorkerDescriptor;
	WorkerDescriptor.BeginObject();

	WorkerDescriptor.AddString(ANSITEXTVIEW("name"), Worker.GetName());
	WorkerDescriptor.AddString(ANSITEXTVIEW("path"), Worker.GetPath());
	WorkerDescriptor.AddString(ANSITEXTVIEW("host"), Worker.GetHostPlatform());
	WorkerDescriptor.AddUuid(ANSITEXTVIEW("buildsystem_version"), Worker.GetBuildSystemVersion());
	WorkerDescriptor.AddInteger(ANSITEXTVIEW("timeout"), TimeoutSeconds);
	WorkerDescriptor.AddInteger(ANSITEXTVIEW("cores"), 1);
	//WorkerDescriptor.AddInteger(ANSITEXTVIEW("memory"), 1 * 1024 * 1024 * 1024);

	WorkerDescriptor.BeginArray(ANSITEXTVIEW("environment"));
	Worker.IterateEnvironment([&WorkerDescriptor](FUtf8StringView Name, FUtf8StringView Value)
		{
			WorkerDescriptor.AddString(WriteToUtf8String<256>(Name, "=", Value));
		});
	WorkerDescriptor.EndArray();

	WorkerDescriptor.BeginArray(ANSITEXTVIEW("executables"));
	Worker.IterateExecutables([&WorkerDescriptor](FUtf8StringView Key, const FIoHash& RawHash, uint64 RawSize)
		{
			WorkerDescriptor.BeginObject();
			WorkerDescriptor.AddString(ANSITEXTVIEW("name"), Key);
			WorkerDescriptor.AddBinaryAttachment(ANSITEXTVIEW("hash"), RawHash);
			WorkerDescriptor.AddInteger(ANSITEXTVIEW("size"), RawSize);
			WorkerDescriptor.EndObject();
		});
	WorkerDescriptor.EndArray();

	WorkerDescriptor.BeginArray("files");
	Worker.IterateFiles([&WorkerDescriptor](FUtf8StringView Key, const FIoHash& RawHash, uint64 RawSize)
		{
			WorkerDescriptor.BeginObject();
			WorkerDescriptor.AddString(ANSITEXTVIEW("name"), Key);
			WorkerDescriptor.AddBinaryAttachment(ANSITEXTVIEW("hash"), RawHash);
			WorkerDescriptor.AddInteger(ANSITEXTVIEW("size"), RawSize);
			WorkerDescriptor.EndObject();
		});
	WorkerDescriptor.EndArray();

	WorkerDescriptor.BeginArray(ANSITEXTVIEW("dirs"));
	WorkerDescriptor.AddString(WriteToString<256>("Engine/Binaries/", Worker.GetHostPlatform()));
	WorkerDescriptor.EndArray();

	WorkerDescriptor.BeginArray(ANSITEXTVIEW("functions"));
	Worker.IterateFunctions([&WorkerDescriptor](FUtf8StringView Name, const FGuid& Version)
		{
			WorkerDescriptor.BeginObject();
			WorkerDescriptor.AddString(ANSITEXTVIEW("name"), Name);
			WorkerDescriptor.AddUuid(ANSITEXTVIEW("version"), Version);
			WorkerDescriptor.EndObject();
		});
	WorkerDescriptor.EndArray();

	// A worker that reports the stream transport can be kept running by the compute service, which
	// plants its client library next to the worker executable and feeds it actions over a stream.
	if (bDeclareStreamTransport)
	{
		uint32 StreamApiVersion = 0;
		Worker.IterateTransports([&StreamApiVersion](FUtf8StringView Kind, uint32 ApiVersion)
			{
				if (Kind == UTF8TEXTVIEW("stream"))
				{
					StreamApiVersion = ApiVersion;
				}
			});

		if (StreamApiVersion != 0)
		{
			WorkerDescriptor.BeginArray(ANSITEXTVIEW("transports"));
			WorkerDescriptor.BeginObject();
			WorkerDescriptor.AddString(ANSITEXTVIEW("kind"), ANSITEXTVIEW("stream"));
			WorkerDescriptor.AddInteger(ANSITEXTVIEW("api"), StreamApiVersion);
			WorkerDescriptor.EndObject();
			WorkerDescriptor.EndArray();
		}
	}

	WorkerDescriptor.EndObject();

	return WorkerDescriptor.Save().AsObject();
}

bool FRemoteBuildExecutionRequest::ProcessCancellation()
{
	if (bCancelPending.load(std::memory_order_relaxed))
	{
		UE_TRACE_LOG(DDCRemoteExec, RequestCancel, DDCRemoteExecChannel)
			<< RequestCancel.RequestId(RequestId)
			<< RequestCancel.Stage(LastStage.load(std::memory_order_relaxed));

		const uint64 NewCancelled = Executor.Stats.TotalCancelledRemoteBuilds.fetch_add(1, std::memory_order_relaxed) + 1;
		TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalCancelled"), int64(NewCancelled));

		FinalStatus = (uint8)DDCRemoteExecTrace::EFinalStatus::Cancel;
		State.Owner.End(this, [this]
		{
			CompletionCallback({State.BuildAction.GetKey(), {}, {}, EStatus::Canceled});
			CompletionEvent->Trigger();
		});
		return true;
	}
	return false;
}

bool FRemoteBuildExecutionRequest::CheckWorkerResponse(const UE::Zen::FZenHttpRequest& Request,
	UE::Zen::FZenHttpRequest::Result Result, const TCHAR* Operation, bool bAllowMissing)
{
	if (ProcessCancellation())
	{
		return false;
	}
	if (Result == Zen::FZenHttpRequest::Result::Failed)
	{
		DeliverError(*FString::Printf(TEXT("%s: curl %d (%s), HTTP %d"), Operation,
			Request.GetErrorCode(), *FString(Request.GetError()), Request.GetResponseCode()));
		return false;
	}
	const int32 Status = Request.GetResponseCode();
	if (!UE::Zen::IsSuccessCode(Status) && !(bAllowMissing && Status == 404))
	{
		DeliverError(*FString::Printf(TEXT("%s: HTTP %d"), Operation, Status));
		return false;
	}
	return true;
}

void FRemoteBuildExecutionRequest::DetermineIfWorkerExists_Async()
{
	LastStage.store((uint8)DDCRemoteExecTrace::EStage::WorkerCheck, std::memory_order_relaxed);

	UE::Tasks::Launch(TEXT("FRemoteBuildExecutionRequest::GetWorkerExists"), [this]
		{
			Executor.GetWorkerDescriptor(State.BuildWorker, State.WorkerDescriptor, State.WorkerDescriptionId);

			// Optional payload-channel emission: the worker descriptor bytes. Useful for
			// offline analysis to inspect what worker config produced a given hash.
			if (UE_TRACE_CHANNELEXPR_IS_ENABLED(DDCRemoteExecPayloadChannel))
			{
				FMemoryView View;
				State.WorkerDescriptor.TryGetView(View);
				UE_TRACE_LOG(DDCRemoteExec, WorkerDescriptorPayload, DDCRemoteExecPayloadChannel)
					<< WorkerDescriptorPayload.RequestId(RequestId)
					<< WorkerDescriptorPayload.WorkerHash(reinterpret_cast<const uint8*>(State.WorkerDescriptionId.GetBytes()), uint32(sizeof(FIoHash::ByteArray)))
					<< WorkerDescriptorPayload.Bytes(reinterpret_cast<const uint8*>(View.GetData()), uint32(View.GetSize()));
			}

			const EWorkerUploadRole Role = Executor.JoinWorkerUpload(State.WorkerDescriptionId, this);
			if (Role == EWorkerUploadRole::Waiting)
			{
				// Resumed by OnWorkerUploadFinished, possibly already on another thread.
				return;
			}
			if (Role == EWorkerUploadRole::Ready)
			{
				if (!ProcessCancellation())
				{
					BeginActionSubmission();
				}
				return;
			}
			WorkerUploadRole = Role;

			TStringBuilder<128> WorkerUri;
			WorkerUri.Append("/compute/workers/");
			WorkerUri << State.WorkerDescriptionId;

			UE::Zen::FZenScopedRequestPtr Request(Executor.RequestPool.Get(), false);
			const auto Result = Request->PerformBlockingDownload(WorkerUri, nullptr, Zen::EContentType::CbObject);

			UE_TRACE_LOG(DDCRemoteExec, WorkerCheck, DDCRemoteExecChannel)
				<< WorkerCheck.RequestId(RequestId)
				<< WorkerCheck.WorkerHash(reinterpret_cast<const uint8*>(State.WorkerDescriptionId.GetBytes()), uint32(sizeof(FIoHash::ByteArray)))
				<< WorkerCheck.HttpStatus(Request->GetResponseCode())
				<< WorkerCheck.Existed(UE::Zen::IsSuccessCode(Request->GetResponseCode()) ? 1 : 0);

			if (!CheckWorkerResponse(*Request, Result, TEXT("GetWorkerExists"), true))
			{
				return;
			}
			if (Request->GetResponseCode() == 404)
			{
				PostWorkerObject_Async();
				return;
			}
			FinishWorkerStage(true);
			BeginActionSubmission();
		}
	);
}

void FRemoteBuildExecutionRequest::PostWorkerObject_Async()
{
	LastStage.store((uint8)DDCRemoteExecTrace::EStage::WorkerObjectUpload, std::memory_order_relaxed);

	UE::Tasks::Launch(TEXT("FRemoteBuildExecutionRequest::PostWorkerObject"), [this]
		{
			TStringBuilder<128> WorkerUri;
			WorkerUri.Append("/compute/workers/");
			WorkerUri << State.WorkerDescriptionId;

			Executor.Stats.TotalWorkerObjectsUploaded.AddBlob(State.WorkerDescriptor.GetSize());

			State.NeedHashes.Empty();

			UE::Zen::FZenScopedRequestPtr Request(Executor.RequestPool.Get(), false);
			const auto Result = Request->PerformBlockingPost(WorkerUri, State.WorkerDescriptor);

			if (Request->GetResponseCode() == 404)
			{
				FCbObjectView Response = Request->GetResponseAsObject();
				FCbArrayView NeedArray = Response["need"].AsArrayView();

				for (auto& It : NeedArray)
				{
					State.NeedHashes.Add(It.AsHash());
				}
			}

			UE_TRACE_LOG(DDCRemoteExec, WorkerObjectUpload, DDCRemoteExecChannel)
				<< WorkerObjectUpload.RequestId(RequestId)
				<< WorkerObjectUpload.WorkerHash(reinterpret_cast<const uint8*>(State.WorkerDescriptionId.GetBytes()), uint32(sizeof(FIoHash::ByteArray)))
				<< WorkerObjectUpload.ObjectBytes(uint32(State.WorkerDescriptor.GetSize()))
				<< WorkerObjectUpload.NeedCount(uint32(State.NeedHashes.Num()))
				<< WorkerObjectUpload.HttpStatus(Request->GetResponseCode());

			if (!CheckWorkerResponse(*Request, Result, TEXT("PostWorkerObject"), true))
			{
				return;
			}
			if (Request->GetResponseCode() == 404)
			{
				PostWorkerPackage_Async();
				return;
			}
			FinishWorkerStage(true);
			BeginActionSubmission();
		}
	);
}

void FRemoteBuildExecutionRequest::PostWorkerPackage_Async()
{
	LastStage.store((uint8)DDCRemoteExecTrace::EStage::WorkerPackageUpload, std::memory_order_relaxed);

	UE::Tasks::Launch(TEXT("FRemoteBuildExecutionRequest::PostWorkerPackage"), [this]
		{
			TStringBuilder<128> WorkerUri;
			WorkerUri.Append("/compute/workers/");
			WorkerUri << State.WorkerDescriptionId;

			uint64 AttachmentBytes{};
			FCbPackage Package;

			{
				TSet<FIoHash> WorkerFileHashes;
				const TSet<FIoHash>& NeedHashes = State.NeedHashes;
				State.BuildWorker.IterateExecutables([&NeedHashes, &WorkerFileHashes](FUtf8StringView Path, const FIoHash& RawHash, uint64 RawSize)
					{
						if (NeedHashes.Contains(RawHash))
						{
							WorkerFileHashes.Emplace(RawHash);
						}
					});

				State.BuildWorker.IterateFiles([&NeedHashes, &WorkerFileHashes](FUtf8StringView Path, const FIoHash& RawHash, uint64 RawSize)
					{
						if (NeedHashes.Contains(RawHash))
						{
							WorkerFileHashes.Emplace(RawHash);
						}
					});

				if (State.NeedHashes.Num() != WorkerFileHashes.Num())
				{
					if (!ProcessCancellation())
					{
						DeliverError(TEXT("PostWorkerPackage: requested worker file missing"));
					}
					return;
				}

				FRequestOwner BlockingOwner(EPriority::Blocking);
				State.BuildWorker.Resolve(WorkerFileHashes.Array(), BlockingOwner, [&Package, &AttachmentBytes](FBuildWorkerResolvedParams&& Params)
					{
						for (const FCompressedBuffer& Buffer : Params.Files)
						{
							Package.AddAttachment(FCbAttachment{ Buffer });
							AttachmentBytes += Buffer.GetCompressedSize();
						}
					});
				BlockingOwner.Wait();
			}

			Package.SetObject(State.WorkerDescriptor);

			Executor.Stats.TotalWorkerPackagesUploaded.AddBlob(AttachmentBytes + State.WorkerDescriptor.GetSize());

			UE::Zen::FZenScopedRequestPtr Request(Executor.RequestPool.Get(), false);
			const auto Result = Request->PerformBlockingPostPackage(WorkerUri, Package);

			UE_TRACE_LOG(DDCRemoteExec, WorkerPackageUpload, DDCRemoteExecChannel)
				<< WorkerPackageUpload.RequestId(RequestId)
				<< WorkerPackageUpload.WorkerHash(reinterpret_cast<const uint8*>(State.WorkerDescriptionId.GetBytes()), uint32(sizeof(FIoHash::ByteArray)))
				<< WorkerPackageUpload.FilesUploaded(uint32(Package.GetAttachments().Num()))
				<< WorkerPackageUpload.BytesUploaded(uint64(AttachmentBytes))
				<< WorkerPackageUpload.HttpStatus(Request->GetResponseCode());

			if (!CheckWorkerResponse(*Request, Result, TEXT("PostWorkerPackage"), false))
			{
				return;
			}
			FinishWorkerStage(true);
			BeginActionSubmission();
		}
	);
}

void FRemoteBuildExecutionRequest::PrepareActionForPost()
{
	if (!State.Action)
	{
		FCbWriter BuildActionWriter;
		State.BuildAction.Save(BuildActionWriter);
		State.Action = BuildActionWriter.Save().AsObject();
		State.ActionId = State.Action.GetHash();

		// Emit the action descriptor bytes once, when first constructed. The payload channel
		// is off by default; opt in via -trace=DDCRemoteExecPayloadChannel to capture this.
		if (UE_TRACE_CHANNELEXPR_IS_ENABLED(DDCRemoteExecPayloadChannel))
		{
			FMemoryView View;
			State.Action.TryGetView(View);
			UE_TRACE_LOG(DDCRemoteExec, ActionDescriptorPayload, DDCRemoteExecPayloadChannel)
				<< ActionDescriptorPayload.RequestId(RequestId)
				<< ActionDescriptorPayload.ActionHash(reinterpret_cast<const uint8*>(State.ActionId.GetBytes()), uint32(sizeof(FIoHash::ByteArray)))
				<< ActionDescriptorPayload.Bytes(reinterpret_cast<const uint8*>(View.GetData()), uint32(View.GetSize()));
		}
	}
}

void FRemoteBuildExecutionRequest::FinishWorkerStage(bool bReady)
{
	if (WorkerUploadRole != EWorkerUploadRole::None)
	{
		const EWorkerUploadRole Role = WorkerUploadRole;
		WorkerUploadRole = EWorkerUploadRole::None;
		Executor.FinishWorkerUpload(State.WorkerDescriptionId, Role, bReady);
	}
}

void FRemoteBuildExecutionRequest::OnWorkerUploadFinished(bool bReady)
{
	if (ProcessCancellation())
	{
		return;
	}

	if (bReady)
	{
		BeginActionSubmission();
	}
	else
	{
		// The leader failed. Check again, which makes one waiter the new leader.
		DetermineIfWorkerExists_Async();
	}
}

// Name of the streaming output that carries the build output object. A streaming worker writes each
// value's raw bytes as an output named by its value id, and the build output object, saved as a
// compact binary field like the file mode Build.output, under this name, which is not a value id.
static constexpr FUtf8StringView StreamingBuildOutputName = UTF8TEXTVIEW("BuildOutput");

// Finds the build output object in a remote execution result package. Zen returns one of:
// - file mode: the worker's Build.output object (Values, Messages, Logs) with the values as attachments;
// - streaming: {ExitCode, Message, Outputs: [{Name, RawHash, RawSize}]}, with the build output object
//   in the output named StreamingBuildOutputName and every output as an attachment keyed by raw hash;
// - a failed, abandoned or cancelled action: FailureReason and an optional Cancelled flag.
// Anything else, including an empty object, is an error rather than an empty build output.
static bool TryFindRemoteBuildOutput(const FCbPackage& Package, FCbObject& OutObject, FStringBuilderBase& OutError)
{
	const FCbObject& Object = Package.GetObject();

	if (FCbFieldView FailureReason = Object.FindView(ANSITEXTVIEW("FailureReason")); FailureReason.HasValue())
	{
		OutError << TEXT("action failed on the server: ") << FailureReason.AsString();
		return false;
	}

	if (FCbFieldView Outputs = Object.FindView(ANSITEXTVIEW("Outputs")); Outputs.IsArray())
	{
		if (const int32 ExitCode = Object.FindView(ANSITEXTVIEW("ExitCode")).AsInt32(); ExitCode != 0)
		{
			OutError << TEXT("streaming worker completed with exit code ") << ExitCode << TEXT(": ")
				<< Object.FindView(ANSITEXTVIEW("Message")).AsString();
			return false;
		}

		for (FCbFieldView Output : Outputs.AsArrayView())
		{
			if (Output[ANSITEXTVIEW("Name")].AsString() != StreamingBuildOutputName)
			{
				continue;
			}

			const FIoHash RawHash = Output[ANSITEXTVIEW("RawHash")].AsAttachment();
			const FCbAttachment* Attachment = Package.FindAttachment(RawHash);
			FSharedBuffer Buffer = Attachment ? Attachment->AsCompressedBinary().Decompress() : FSharedBuffer();
			if (Buffer.IsNull())
			{
				OutError << TEXT("streaming result is missing the data for its ") << StreamingBuildOutputName << TEXT(" output");
				return false;
			}
			if (ValidateCompactBinary(Buffer.GetView(), ECbValidateMode::Default) != ECbValidateError::None ||
				!FCbFieldView(Buffer.GetData()).IsObject())
			{
				OutError << TEXT("streaming result's ") << StreamingBuildOutputName << TEXT(" output is not a valid compact binary object");
				return false;
			}
			OutObject = FCbObject(MoveTemp(Buffer));
			return true;
		}

		OutError << TEXT("streaming result has no ") << StreamingBuildOutputName << TEXT(" output");
		return false;
	}

	if (Object.FindView(ANSITEXTVIEW("Values")).HasValue() ||
		Object.FindView(ANSITEXTVIEW("Messages")).HasValue() ||
		Object.FindView(ANSITEXTVIEW("Logs")).HasValue())
	{
		OutObject = Object;
		return true;
	}

	OutError << TEXT("result package has no build output");
	return false;
}

void FRemoteBuildExecutionRequest::DeliverBuildOutput()
{
	const FCbObject& Result = State.ResultPackage.GetObject();
	FCbFieldView Cancelled = Result.FindView(ANSITEXTVIEW("Cancelled"));
	const FUtf8StringView Reason = Result.FindView(ANSITEXTVIEW("FailureReason")).AsString();
	if (Cancelled.HasValue() ? Cancelled.AsBool() :
		(Reason == UTF8TEXTVIEW("action cancelled") || Reason == UTF8TEXTVIEW("queue cancelled") || Reason == UTF8TEXTVIEW("cancelled")))
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display,
			"Remote build canceled: request=%u worker=%ls action=%ls lsn=%d function=%ls: %ls",
			RequestId, *WriteToString<48>(State.WorkerDescriptionId), *WriteToString<48>(State.BuildAction.GetKey()),
			QueueLsn, *FString(State.BuildAction.GetFunction()), *FString(Reason));
		DeliverCancel();
		return;
	}

	FCbObject BuildOutputObject;
	TStringBuilder<256> Error;
	if (!TryFindRemoteBuildOutput(State.ResultPackage, BuildOutputObject, Error))
	{
		DeliverError(*Error);
		return;
	}

	FOptionalBuildOutput RemoteBuildOutput = FBuildOutput::Load(State.BuildAction.GetName(), State.BuildAction.GetFunction(), BuildOutputObject);

	if (RemoteBuildOutput.IsNull())
	{
		DeliverError(TEXT("build output object is not valid"));
		return;
	}

	FBuildOutputBuilder OutputBuilder = State.BuildSystem.CreateOutput(State.BuildAction.GetName(), State.BuildAction.GetFunction());

	for (const FBuildOutputMessage& Message : RemoteBuildOutput.Get().GetMessages())
	{
		OutputBuilder.AddMessage(Message);
	}

	for (const FBuildOutputLog& Log : RemoteBuildOutput.Get().GetLogs())
	{
		OutputBuilder.AddLog(Log);
	}

	for (const FValueWithId& Value : RemoteBuildOutput.Get().GetValues())
	{
		FCompressedBuffer BufferForValue;

		if (const FCbAttachment* Attachment = State.ResultPackage.FindAttachment(Value.GetRawHash()))
		{
			BufferForValue = Attachment->AsCompressedBinary();
		}

		if (BufferForValue.IsNull())
		{
			DeliverError(*WriteToString<128>(TEXT("data missing for value "), Value.GetId()));
			return;
		}

		if (BufferForValue.GetRawSize() != Value.GetRawSize())
		{
			DeliverError(*WriteToString<128>(TEXT("data for value "), Value.GetId(), TEXT(" has raw size "),
				BufferForValue.GetRawSize(), TEXT(", expected "), Value.GetRawSize()));
			return;
		}

		OutputBuilder.AddValue(Value.GetId(), FValue(MoveTemp(BufferForValue)));
	}

	FBuildOutput BuildOutput = OutputBuilder.Build();

	const uint64 NewSuccessful = Executor.Stats.TotalSuccessfulRemoteBuilds.fetch_add(1, std::memory_order_relaxed) + 1;
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalSuccessful"), int64(NewSuccessful));

	FinalStatus = (uint8)DDCRemoteExecTrace::EFinalStatus::Ok;
	State.Owner.End(this, [this, &BuildOutput]() mutable
		{
			CompletionCallback({ State.BuildAction.GetKey(), MoveTemp(BuildOutput), {}, EStatus::Ok });
			CompletionEvent->Trigger();
		});
}

void FRemoteBuildExecutionRequest::DeliverError(const TCHAR* Reason)
{
	UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
		"Remote build failed: request=%u worker=%ls action=%ls lsn=%d function=%ls: %ls",
		RequestId, *WriteToString<48>(State.WorkerDescriptionId), *WriteToString<48>(State.BuildAction.GetKey()),
		QueueLsn, *FString(State.BuildAction.GetFunction()), Reason);

	const uint64 NewErrored = Executor.Stats.TotalErroredRemoteBuilds.fetch_add(1, std::memory_order_relaxed) + 1;
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalErrored"), int64(NewErrored));

	State.Owner.End(this, [this]
		{
			CompletionCallback({ State.BuildAction.GetKey(), {}, {}, EStatus::Error });
			CompletionEvent->Trigger();
		});
}

void FRemoteBuildExecutionRequest::DeliverCancel()
{
	UE_TRACE_LOG(DDCRemoteExec, RequestCancel, DDCRemoteExecChannel)
		<< RequestCancel.RequestId(RequestId)
		<< RequestCancel.Stage(LastStage.load(std::memory_order_relaxed));

	const uint64 NewCancelled = Executor.Stats.TotalCancelledRemoteBuilds.fetch_add(1, std::memory_order_relaxed) + 1;
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalCancelled"), int64(NewCancelled));

	FinalStatus = (uint8)DDCRemoteExecTrace::EFinalStatus::Cancel;
	State.Owner.End(this, [this]
		{
			CompletionCallback({ State.BuildAction.GetKey(), {}, {}, EStatus::Canceled });
			CompletionEvent->Trigger();
		});
}

void FRemoteBuildExecutionRequest::OnQueueResultReceived(FCbPackage&& Package)
{
	// Polling thread context. The LSN map entry has already been removed by the caller.
	bQueueResultReceived = true;

	if (bCancelPending.load(std::memory_order_relaxed))
	{
		DeliverCancel();
		return;
	}

	State.ResultPackage = MoveTemp(Package);

	uint32 AttachmentCount = 0;
	uint64 AttachmentTotalBytes = 0;
	for (const FCbAttachment& Att : State.ResultPackage.GetAttachments())
	{
		++AttachmentCount;
		AttachmentTotalBytes += Att.AsCompressedBinary().GetCompressedSize();
	}

	UE_TRACE_LOG(DDCRemoteExec, ResultReceived, DDCRemoteExecChannel)
		<< ResultReceived.RequestId(RequestId)
		<< ResultReceived.MainObjectBytes(uint32(State.ResultPackage.GetObject().GetSize()))
		<< ResultReceived.AttachmentCount(AttachmentCount)
		<< ResultReceived.AttachmentTotalBytes(AttachmentTotalBytes)
		<< ResultReceived.HttpStatus(200);

	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(DDCRemoteExecPayloadChannel))
	{
		FMemoryView View;
		State.ResultPackage.GetObject().TryGetView(View);
		UE_TRACE_LOG(DDCRemoteExec, ResultPayload, DDCRemoteExecPayloadChannel)
			<< ResultPayload.RequestId(RequestId)
			<< ResultPayload.Bytes(reinterpret_cast<const uint8*>(View.GetData()), uint32(View.GetSize()))
			<< ResultPayload.AttachmentCount(AttachmentCount)
			<< ResultPayload.AttachmentTotalBytes(AttachmentTotalBytes);
	}

	DeliverBuildOutput();
}

// Invoked from the three "worker upload finished" paths.
void FRemoteBuildExecutionRequest::BeginActionSubmission()
{
	LastStage.store((uint8)DDCRemoteExecTrace::EStage::ActionSubmit, std::memory_order_relaxed);
	SubmitActionToQueue_Async();
}

// Build the action package with all input attachments. The queue submission always sends the
// full package (no content-negotiation round-trip).
FCbPackage FRemoteBuildExecutionRequest::BuildActionPackage()
{
	PrepareActionForPost();

	FCbPackage Package;
	uint64 AttachmentBytes{};

	if (!State.BuildInputs.IsNull())
	{
		State.BuildInputs.Get().IterateInputs([&Package, &AttachmentBytes](FUtf8StringView Key, const FCompressedBuffer& Buffer)
			{
				Package.AddAttachment(FCbAttachment{ Buffer });
				AttachmentBytes += Buffer.GetCompressedSize();
			});
	}

	Package.SetObject(State.Action);

	Executor.Stats.TotalActionPackagesUploaded.AddBlob(AttachmentBytes + State.Action.GetSize());

	return Package;
}

void FRemoteBuildExecutionRequest::SubmitActionToQueue_Async()
{
	UE::Tasks::Launch(TEXT("FRemoteBuildExecutionRequest::SubmitActionToQueue"), [this]
		{
			if (ProcessCancellation())
			{
				return;
			}

			FCbPackage ActionPackage = BuildActionPackage();
			const uint64 PackageBytes = ActionPackage.GetObject().GetSize();
			const int32 AttachmentCount = ActionPackage.GetAttachments().Num();
			uint64 AttachmentBytesTotal = 0;
			for (const FCbAttachment& Att : ActionPackage.GetAttachments())
			{
				AttachmentBytesTotal += Att.AsCompressedBinary().GetCompressedSize();
			}

			int32 Lsn = -1;
			const bool bOk = Executor.QueueClient->SubmitAction(ActionPackage, State.Owner.GetPriority(), Lsn);

			UE_TRACE_LOG(DDCRemoteExec, ActionSubmit, DDCRemoteExecChannel)
				<< ActionSubmit.RequestId(RequestId)
				<< ActionSubmit.ActionHash(reinterpret_cast<const uint8*>(State.ActionId.GetBytes()), uint32(sizeof(FIoHash::ByteArray)))
				<< ActionSubmit.PackageBytes(PackageBytes + AttachmentBytesTotal)
				<< ActionSubmit.AttachmentCount(uint32(AttachmentCount))
				<< ActionSubmit.HttpStatus(bOk ? 200 : 0)
				<< ActionSubmit.Lsn(Lsn);

			if (!bOk)
			{
				const uint64 NewSubmitFailures = Executor.Stats.TotalSubmitFailures.fetch_add(1, std::memory_order_relaxed) + 1;
				TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalSubmitFailures"), int64(NewSubmitFailures));
				DeliverError(TEXT("queue submit failed"));
				return;
			}

			// Order matters: write all per-request state BEFORE publishing `this` to the
			// in-flight map. Once RegisterInFlight returns, the polling thread can find this
			// request, observe bCancelPending or expiry, and destroy it via DeliverCancel /
			// DeliverError. Any access to members after RegisterInFlight is a UAF.
			QueueLsn = Lsn;
			SubmissionCycles = FPlatformTime::Cycles64();
			LastStage.store((uint8)DDCRemoteExecTrace::EStage::ResultWait, std::memory_order_relaxed);
			Executor.RegisterInFlight(Lsn, this);

			// From here, the executor's polling thread owns delivery of the result. If we are
			// cancelled before completion, the polling thread's cancellation sweep observes
			// bCancelPending, removes us from the map, and calls DeliverCancel. If the request
			// exceeds the per-request deadline, the timeout sweep does the same with DeliverError.
		}
	);
}

// =====================================================================================
// FZenQueueClient
// =====================================================================================

bool FZenQueueClient::BuildQueueUri(TStringBuilder<128>& OutUri) const
{
	FScopeLock Lock(&TokenLock);
	if (QueueToken.IsEmpty())
	{
		return false;
	}
	OutUri.Reset();
	OutUri.Append(TEXT("/compute/queues/"));
	OutUri.Append(*QueueToken);
	return true;
}

static FString NormalizeQueueTarget(FString Url)
{
	const int32 HostStart = Url.Find(TEXT("://")) + 3;
	while (Url.Len() > HostStart && Url.EndsWith(TEXT("/")))
	{
		Url.LeftChopInline(1, EAllowShrinking::No);
	}
	const int32 PathStart = Url.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, HostStart);
	if (PathStart == INDEX_NONE)
	{
		return Url.ToLower();
	}
	FString Path = Url.Mid(PathStart);
	if (!Path.RemoveFromEnd(TEXT("/compute"), ESearchCase::CaseSensitive))
	{
		Path.RemoveFromEnd(TEXT("/orch"), ESearchCase::CaseSensitive);
	}
	return Url.Left(PathStart).ToLower() + Path;
}

bool FZenQueueClient::CheckRoute(FCbObjectView Route) const
{
	const FString Mode(Route["local_execution"].AsString());
	const FString Target(Route["target"].AsString());
	const FString Url(Route["url"].AsString());
	const FString Source(Route["source"].AsString());
	const FString Reason(Route["reason"].AsString());
	if (!Mode.IsEmpty())
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display,
			"Zen queue route: target=%ls url=%ls local_execution=%ls source=%ls reason=%ls",
			*Target, *Url, *Mode, *Source, *Reason);
	}
	if (!HasRouteOverride())
	{
		return true;
	}
	const FString& RequestedUrl = Gateway.IsEmpty() ? Orchestrator : Gateway;
	const TCHAR* RequestedTarget = Gateway.IsEmpty() ? TEXT("orchestrator") : TEXT("gateway");
	if (Mode.IsEmpty() || Target.IsEmpty() || (!LocalExecution.IsEmpty() && Mode != LocalExecution) ||
		(Mode == TEXT("never") && Target == TEXT("none")) ||
		(!RequestedUrl.IsEmpty() && (Target != RequestedTarget || !NormalizeQueueTarget(RequestedUrl).Equals(Url, ESearchCase::CaseSensitive))))
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Error,
			"Zen did not confirm the requested queue route (QueueGateway=%ls QueueOrchestrator=%ls QueueLocalExecution=%ls). Check Zen version, routing policy and allowlist. Refusing to submit.",
			*Gateway, *Orchestrator, *LocalExecution);
		return false;
	}
	return true;
}

bool FZenQueueClient::EnsureQueue(bool bForce)
{
	{
		FScopeLock Lock(&TokenLock);
		if (!bForce && !QueueToken.IsEmpty())
		{
			return true;
		}
	}

	FCbWriter Body;
	Body.BeginObject();
	if (MaxRetries >= 0 || HasRouteOverride())
	{
		if ((!Gateway.IsEmpty() && !Orchestrator.IsEmpty()) ||
			(LocalExecution == TEXT("only") && (!Gateway.IsEmpty() || !Orchestrator.IsEmpty())))
		{
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Error, "Specify at most one of QueueGateway and QueueOrchestrator, and neither with QueueLocalExecution=only.");
			return false;
		}
		if (!LocalExecution.IsEmpty() && LocalExecution != TEXT("prefer") && LocalExecution != TEXT("allow") &&
			LocalExecution != TEXT("never") && LocalExecution != TEXT("only"))
		{
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Error, "QueueLocalExecution must be prefer, allow, never, or only.");
			return false;
		}
		Body.BeginObject(ANSITEXTVIEW("config"));
		if (MaxRetries >= 0)
		{
			Body << ANSITEXTVIEW("max_retries") << MaxRetries;
		}
		if (!Gateway.IsEmpty())
		{
			Body.AddString("gateway", *Gateway);
		}
		if (!Orchestrator.IsEmpty())
		{
			Body.AddString("orchestrator", *Orchestrator);
		}
		if (!LocalExecution.IsEmpty())
		{
			Body.AddString("local_execution", *LocalExecution);
		}
		Body.EndObject();
	}
	if (!IdempotencyKey.IsEmpty())
	{
		Body.AddString(ANSITEXTVIEW("idempotency_key"), *IdempotencyKey);
	}
	{
		FString Hostname = FPlatformProcess::ComputerName();
		if (!Hostname.IsEmpty())
		{
			Body.AddString(ANSITEXTVIEW("hostname"), *Hostname);
		}
	}
	Body.EndObject();
	FCbObject BodyObject = Body.Save().AsObject();

	// Not a request from the pool, because those have no limit on the time that a server takes to respond, and a server
	// that accepts this request without answering it would otherwise block the game thread forever.
	UE::Zen::FZenHttpRequest Request(Endpoint, /*bLogErrors*/ false, QueueCreateConnectTimeoutMS, QueueCreateTimeoutMS);
	UE::Zen::FZenHttpRequest::Result Result = Request.PerformBlockingPost(
		TEXTVIEW("/compute/queues/remote"), BodyObject, UE::Zen::EContentType::CbObject);

	if (Result != UE::Zen::FZenHttpRequest::Result::Success)
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"Queue create failed: curl error %d (%ls)", Request.GetErrorCode(), *FString(Request.GetError()));
		return false;
	}

	const int ResponseCode = Request.GetResponseCode();
	if (!UE::Zen::IsSuccessCode(ResponseCode))
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"Queue create failed: HTTP %d", ResponseCode);
		return false;
	}

	FCbObjectView Response = Request.GetResponseAsObject();
	FString NewToken(Response[ANSITEXTVIEW("queue_token")].AsString());
	if (!CheckRoute(Response["route"].AsObjectView()))
	{
		return false;
	}
	int32 NewQueueId = (int32)Response[ANSITEXTVIEW("queue_id")].AsInt32();

	if (NewToken.IsEmpty())
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"Queue create returned empty queue_token");
		return false;
	}

	{
		FScopeLock Lock(&TokenLock);
		QueueToken = MoveTemp(NewToken);
		QueueId = NewQueueId;
	}
	return true;
}

bool FZenQueueClient::SubmitAction(const FCbPackage& ActionPackage, EPriority Priority, int32& OutLsn)
{
	OutLsn = -1;

	TStringBuilder<128> Uri;
	if (!BuildQueueUri(Uri))
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"SubmitAction called without an established queue token");
		return false;
	}
	Uri.Append(TEXT("/jobs?priority="));
	Uri.Appendf(TEXT("%u"), (uint8)Priority);

	UE::Zen::FZenScopedRequestPtr Request(&Pool, false);
	UE::Zen::FZenHttpRequest::Result Result = Request->PerformBlockingPostPackage(
		Uri.ToView(), ActionPackage, UE::Zen::EContentType::CbObject);

	if (Result != UE::Zen::FZenHttpRequest::Result::Success)
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"SubmitAction transport failure (curl=%d)", Request->GetErrorCode());
		return false;
	}

	const int ResponseCode = Request->GetResponseCode();
	if (ResponseCode == 404)
	{
		const TArray64<uint8>& Buffer = Request->GetResponseBuffer();
		if (!Buffer.IsEmpty() && ValidateCompactBinary(MakeMemoryView(Buffer), ECbValidateMode::Default) == ECbValidateError::None)
		{
			const FCbArrayView Need = Request->GetResponseAsObject()["need"].AsArrayView();
			if (Need)
			{
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
					"SubmitAction HTTP 404: Zen requested %llu missing attachment(s) for action %ls",
					Need.Num(), *LexToString(ActionPackage.GetObject().GetHash()));
				return false;
			}
		}
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"SubmitAction HTTP 404; leaving queue expiry detection to /completed");
		return false;
	}

	if (!UE::Zen::IsSuccessCode(ResponseCode))
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"SubmitAction HTTP %d", ResponseCode);
		return false;
	}

	FCbObjectView Response = Request->GetResponseAsObject();
	FCbFieldView LsnField = Response[ANSITEXTVIEW("lsn")];
	if (!LsnField.IsInteger())
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"SubmitAction response missing 'lsn' field");
		return false;
	}
	OutLsn = (int32)LsnField.AsInt32();
	return true;
}

FZenQueueClient::EPollResult FZenQueueClient::PollCompleted(TArray<int32>& OutCompletedLsns)
{
	OutCompletedLsns.Reset();

	TStringBuilder<128> Uri;
	if (!BuildQueueUri(Uri))
	{
		return EPollResult::QueueExpired;
	}
	Uri.Append(TEXT("/completed"));

	UE::Zen::FZenScopedRequestPtr Request(&Pool, false);
	UE::Zen::FZenHttpRequest::Result Result = Request->PerformBlockingDownload(
		Uri.ToView(), nullptr, UE::Zen::EContentType::CbObject);

	if (Result != UE::Zen::FZenHttpRequest::Result::Success)
	{
		return EPollResult::TransportFailure;
	}

	const int ResponseCode = Request->GetResponseCode();
	if (ResponseCode == 404)
	{
		FScopeLock Lock(&TokenLock);
		QueueToken.Reset();
		QueueId = -1;
		return EPollResult::QueueExpired;
	}
	if (!UE::Zen::IsSuccessCode(ResponseCode))
	{
		return EPollResult::TransportFailure;
	}

	FCbObjectView Response = Request->GetResponseAsObject();
	FCbArrayView CompletedArray = Response[ANSITEXTVIEW("completed")].AsArrayView();
	bBatchResults = Response[ANSITEXTVIEW("batch_results")].AsBool();
	for (FCbFieldView Field : CompletedArray)
	{
		if (Field.IsInteger())
		{
			OutCompletedLsns.Add((int32)Field.AsInt32());
		}
	}
	return EPollResult::Ok;
}

bool FZenQueueClient::FetchResults(TConstArrayView<int32> Lsns, TArray<FCbPackage>& OutPackages)
{
	TStringBuilder<128> Uri;
	if (!BuildQueueUri(Uri))
	{
		return false;
	}
	Uri.Append(TEXT("/results"));
	FCbWriter Body;
	Body.BeginObject();
	Body.BeginArray("lsns");
	for (int32 Lsn : Lsns)
	{
		Body << Lsn;
	}
	Body.EndArray();
	Body.EndObject();

	UE::Zen::FZenScopedRequestPtr Request(&Pool, false);
	if (Request->PerformBlockingPost(Uri.ToView(), Body.Save().AsObject(), UE::Zen::EContentType::CbObject)
		!= UE::Zen::FZenHttpRequest::Result::Success || Request->GetResponseCode() != 200)
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning, "FetchResults HTTP %d (curl=%d)",
			Request->GetResponseCode(), Request->GetErrorCode());
		return false;
	}
	const auto& Buffer = Request->GetResponseBuffer();
	if (ValidateCompactBinary(MakeMemoryView(Buffer), ECbValidateMode::Default) != ECbValidateError::None)
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"FetchResults response of %" UINT64_FMT " bytes is not valid compact binary", uint64(Buffer.Num()));
		return false;
	}
	const FCbArrayView Results = FCbFieldView(Buffer.GetData()).AsObjectView()["results"].AsArrayView();
	if (Results.Num() == 0 || Results.Num() > uint64(Lsns.Num()))
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"FetchResults response has %" UINT64_FMT " results for %d requested", Results.Num(), Lsns.Num());
		return false;
	}
	for (FCbFieldView Item : Results)
	{
		const FCbObjectView Entry = Item.AsObjectView();
		const int32 Lsn = Lsns[OutPackages.Num()];
		const int32 EntryLsn = Entry["lsn"].AsInt32(-1);
		if (EntryLsn != Lsn)
		{
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
				"FetchResults response has lsn=%d at index %d where lsn=%d was requested", EntryLsn, OutPackages.Num(), Lsn);
			return false;
		}
		FCbPackage& Package = OutPackages.AddDefaulted_GetRef();
		const int32 Status = Entry["status"].AsInt32();
		if (Status != 200)
		{
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning, "FetchResults status %d for lsn=%d", Status, Lsn);
			continue;
		}
		FCbFieldIterator Fields = FCbArray::Clone(Entry["package"].AsArrayView()).CreateIterator();
		if (!Package.TryLoad(Fields) || Fields || !Package.GetObject())
		{
			Package = FCbPackage();
		}
	}
	return true;
}

bool FZenQueueClient::FetchResult(int32 Lsn, FCbPackage& OutPackage)
{
	TStringBuilder<128> Uri;
	if (!BuildQueueUri(Uri))
	{
		return false;
	}
	Uri.Append(TEXT("/jobs/"));
	Uri.Appendf(TEXT("%d"), Lsn);

	UE::Zen::FZenScopedRequestPtr Request(&Pool, false);
	UE::Zen::FZenHttpRequest::Result Result = Request->PerformBlockingDownload(
		Uri.ToView(), nullptr, UE::Zen::EContentType::CbPackage);

	if (Result != UE::Zen::FZenHttpRequest::Result::Success)
	{
		return false;
	}

	const int ResponseCode = Request->GetResponseCode();
	if (!UE::Zen::IsSuccessCode(ResponseCode))
	{
		// 404 here means the LSN was retired or never existed - completed-poll already told
		// us it was done, so 404 indicates a server-side state desync. Treat as failure.
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"FetchResult HTTP %d for lsn=%d", ResponseCode, Lsn);
		return false;
	}

	OutPackage = Request->GetResponseAsPackage();
	return true;
}

void FZenQueueClient::Drain()
{
	TStringBuilder<128> Uri;
	if (!BuildQueueUri(Uri))
	{
		return;
	}
	Uri.Append(TEXT("/drain"));

	// Best-effort. We deliberately do not check the response; the engine is shutting down and
	// any error here is just orphaned server-side work that the queue's idle expiry will reap.
	UE::Zen::FZenScopedRequestPtr Request(&Pool, false);
	(void)Request->PerformBlockingPost(Uri.ToView(), FMemoryView());
}

// =====================================================================================
// FRemoteBuildWorkerExecutor - worker upload coordination
// =====================================================================================

void FRemoteBuildWorkerExecutor::GetWorkerDescriptor(const FBuildWorker& Worker, FCbObject& OutDescriptor, FIoHash& OutHash)
{
	const FBuildWorkerKey Key = Worker.GetKey();
	{
		FScopeLock Lock(&WorkerLock);
		if (const FWorkerDescriptor* Descriptor = WorkerDescriptors.Find(Key))
		{
			OutDescriptor = Descriptor->Object;
			OutHash = Descriptor->Hash;
			return;
		}
	}

	// Build outside the lock. Concurrent first uses of a worker may build it more than once,
	// but they produce the same descriptor, and the first one added is kept.
	FWorkerDescriptor NewDescriptor;
	NewDescriptor.Object = FRemoteBuildExecutionRequest::BuildWorkerDescriptor(Worker, GlobalExecutionTimeoutSeconds,
		bEnableStreamingWorkers);
	NewDescriptor.Hash = NewDescriptor.Object.GetHash();

	FScopeLock Lock(&WorkerLock);
	const FWorkerDescriptor& Descriptor = WorkerDescriptors.FindOrAdd(Key, MoveTemp(NewDescriptor));
	OutDescriptor = Descriptor.Object;
	OutHash = Descriptor.Hash;
}

EWorkerUploadRole FRemoteBuildWorkerExecutor::JoinWorkerUpload(const FIoHash& WorkerHash, FRemoteBuildExecutionRequest* Request)
{
	FScopeLock Lock(&WorkerLock);
	FWorkerUploadState& Upload = WorkerUploads.FindOrAdd(WorkerHash);
	if (Upload.bReady)
	{
		Stats.TotalWorkerChecksSkipped.fetch_add(1, std::memory_order_relaxed);
		return EWorkerUploadRole::Ready;
	}
	if (Upload.FailedAttempts >= MaxCoordinatedWorkerUploadAttempts)
	{
		return EWorkerUploadRole::Independent;
	}
	if (Upload.bHasLeader)
	{
		Stats.TotalWorkerUploadWaits.fetch_add(1, std::memory_order_relaxed);
		Upload.Waiters.Add(Request);
		return EWorkerUploadRole::Waiting;
	}
	Upload.bHasLeader = true;
	return EWorkerUploadRole::Leader;
}

void FRemoteBuildWorkerExecutor::FinishWorkerUpload(const FIoHash& WorkerHash, EWorkerUploadRole Role, bool bReady)
{
	check(Role == EWorkerUploadRole::Leader || Role == EWorkerUploadRole::Independent);

	TArray<FRemoteBuildExecutionRequest*> Waiters;
	{
		FScopeLock Lock(&WorkerLock);
		FWorkerUploadState* Upload = WorkerUploads.Find(WorkerHash);
		if (!Upload)
		{
			// The executor is shutting down and has already failed the waiters.
			return;
		}

		if (Role == EWorkerUploadRole::Leader)
		{
			Upload->bHasLeader = false;
			if (!bReady)
			{
				++Upload->FailedAttempts;
			}
		}
		if (bReady)
		{
			Upload->bReady = true;
			Upload->FailedAttempts = 0;
		}
		Waiters = MoveTemp(Upload->Waiters);
	}

	// Resume each waiter on its own task, so that this thread (possibly a request destructor)
	// does not run their action submissions or retries inline.
	for (FRemoteBuildExecutionRequest* Waiter : Waiters)
	{
		UE::Tasks::Launch(TEXT("FRemoteBuildExecutionRequest::OnWorkerUploadFinished"), [Waiter, bReady]
			{
				Waiter->OnWorkerUploadFinished(bReady);
			});
	}
}

// =====================================================================================
// FRemoteBuildWorkerExecutor - queue-mode helpers
// =====================================================================================

void FRemoteBuildWorkerExecutor::RegisterInFlight(int32 Lsn, FRemoteBuildExecutionRequest* Request)
{
	int32 NewDepth;
	{
		FScopeLock Lock(&InFlightLock);
		InFlightByLsn.Add(Lsn, Request);
		NewDepth = InFlightByLsn.Num();
	}
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::QueueDepth"), NewDepth);
}

void FRemoteBuildWorkerExecutor::UnregisterInFlight(int32 Lsn, const FRemoteBuildExecutionRequest* Request)
{
	int32 NewDepth;
	{
		FScopeLock Lock(&InFlightLock);
		if (InFlightByLsn.FindRef(Lsn) != Request)
		{
			return;
		}
		InFlightByLsn.Remove(Lsn);
		NewDepth = InFlightByLsn.Num();
	}
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::QueueDepth"), NewDepth);
}

// One iteration of the queue-mode polling thread body.
//
// Order of operations:
//   1) Cancellation sweep: any in-flight request whose Cancel() has been called gets removed
//      from the map and delivered a cancel callback. We do this BEFORE the completion poll
//      so a request that was cancelled mid-flight doesn't race with a fetched result.
//   1b) Timeout sweep: any request that has been in-flight longer than QueueRequestTimeoutSeconds
//      is failed with DeliverError. This is the safety net for server-side failures that never
//      report an LSN on /completed (worker crashes, build errors), which would otherwise hang
//      forever and keep the queue alive past its idle expiry.
//   2) Poll /completed for the queue. On 404, attempt to recreate the queue and fail all
//      currently in-flight requests (MVP: no automatic resubmit). On transport failure, skip
//      this tick and try again next time.
//   3) For each completed LSN, atomically remove the request from the map, fetch the result
//      package, and invoke OnQueueResultReceived.
void FRemoteBuildWorkerExecutor::TickQueueMode()
{
	check(QueueClient.IsValid());

	// 1) Cancellation sweep.
	{
		TArray<TPair<int32, FRemoteBuildExecutionRequest*>> ToCancel;
		int32 DepthAfterSweep = 0;
		{
			FScopeLock Lock(&InFlightLock);
			for (auto It = InFlightByLsn.CreateIterator(); It; ++It)
			{
				if (It.Value()->bCancelPending.load(std::memory_order_relaxed))
				{
					ToCancel.Emplace(It.Key(), It.Value());
					It.RemoveCurrent();
				}
			}
			DepthAfterSweep = InFlightByLsn.Num();
		}
		if (!ToCancel.IsEmpty())
		{
			TRACE_INT_VALUE(TEXT("DDCRemoteExec::QueueDepth"), DepthAfterSweep);
		}
		for (TPair<int32, FRemoteBuildExecutionRequest*>& Entry : ToCancel)
		{
			Entry.Value->DeliverCancel();
		}
	}

	// 1b) Timeout sweep. Skipped when the deadline is disabled (-1 or 0).
	if (QueueRequestTimeoutSeconds > 0)
	{
		TArray<FRemoteBuildExecutionRequest*> ToTimeout;
		int32 DepthAfterSweep = 0;
		const uint64 NowCycles = FPlatformTime::Cycles64();
		const double TimeoutSecs = (double)QueueRequestTimeoutSeconds;
		{
			FScopeLock Lock(&InFlightLock);
			for (auto It = InFlightByLsn.CreateIterator(); It; ++It)
			{
				const uint64 SubmittedAt = It.Value()->SubmissionCycles;
				if (SubmittedAt != 0 && FPlatformTime::ToSeconds64(NowCycles - SubmittedAt) > TimeoutSecs)
				{
					ToTimeout.Add(It.Value());
					It.RemoveCurrent();
				}
			}
			DepthAfterSweep = InFlightByLsn.Num();
		}
		if (!ToTimeout.IsEmpty())
		{
			const uint64 NewTimeouts = Stats.TotalQueueTimeouts.fetch_add(uint64(ToTimeout.Num()), std::memory_order_relaxed) + ToTimeout.Num();
			TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalQueueTimeouts"), int64(NewTimeouts));
			TRACE_INT_VALUE(TEXT("DDCRemoteExec::QueueDepth"), DepthAfterSweep);
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
				"Queue timeout sweep failed %d in-flight request(s) past %ds deadline",
				ToTimeout.Num(), QueueRequestTimeoutSeconds);
			for (FRemoteBuildExecutionRequest* Request : ToTimeout)
			{
				Request->DeliverError(TEXT("queue request exceeded client-side deadline"));
			}
		}
	}

	// 2) Poll for completed LSNs.
	TArray<int32> CompletedLsns;
	const uint64 PollStartCycles = FPlatformTime::Cycles64();
	const FZenQueueClient::EPollResult PollResult = QueueClient->PollCompleted(CompletedLsns);
	const uint64 PollDurationCycles = FPlatformTime::Cycles64() - PollStartCycles;
	const uint64 NewPolls = Stats.TotalCompletedPolls.fetch_add(1, std::memory_order_relaxed) + 1;
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalCompletedPolls"), int64(NewPolls));
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::LastBatchSize"), int64(CompletedLsns.Num()));
	TRACE_FLOAT_VALUE(TEXT("DDCRemoteExec::LastPollLatencyMs"), float(FPlatformTime::ToMilliseconds64(PollDurationCycles)));

	// Emit QueuePollCompleted regardless of result. HttpStatus uses 0 for "transport failed",
	// 404 for "queue expired", and 200 for "ok". The token prefix lets analysts visually
	// group polls of the same queue across queue-expiry recreations.
	{
		uint8 TokenPrefix[8];
		QueueClient->CopyQueueTokenPrefix(TokenPrefix);
		const int32 EventHttpStatus =
			(PollResult == FZenQueueClient::EPollResult::QueueExpired) ? 404 :
			(PollResult == FZenQueueClient::EPollResult::TransportFailure) ? 0 : 200;
		UE_TRACE_LOG(DDCRemoteExec, QueuePollCompleted, DDCRemoteExecChannel)
			<< QueuePollCompleted.TokenPrefix(TokenPrefix, 8)
			<< QueuePollCompleted.CompletedCount(uint32(CompletedLsns.Num()))
			<< QueuePollCompleted.HttpStatus(EventHttpStatus)
			<< QueuePollCompleted.DurationCycles(PollDurationCycles);
	}

	if (PollResult == FZenQueueClient::EPollResult::QueueExpired)
	{
		const uint64 NewExpiries = Stats.TotalQueueExpiries.fetch_add(1, std::memory_order_relaxed) + 1;
		TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalQueueExpiries"), int64(NewExpiries));
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"Zen queue expired; failing in-flight requests and recreating queue");

		// Fail all currently in-flight requests. MVP: no automatic resubmission.
		TArray<FRemoteBuildExecutionRequest*> ToFail;
		{
			FScopeLock Lock(&InFlightLock);
			InFlightByLsn.GenerateValueArray(ToFail);
			InFlightByLsn.Empty();
		}
		TRACE_INT_VALUE(TEXT("DDCRemoteExec::QueueDepth"), 0);

		UE_TRACE_LOG(DDCRemoteExec, QueueExpired, DDCRemoteExecChannel)
			<< QueueExpired.InFlightCount(uint32(ToFail.Num()));

		for (FRemoteBuildExecutionRequest* Request : ToFail)
		{
			Request->DeliverError(TEXT("Zen queue expired before result was delivered"));
		}

		// Best-effort recreate so subsequent submissions can proceed. If this fails, the next
		// tick will try again; meanwhile new submissions will fail their SubmitAction calls.
		if (QueueClient->EnsureQueue(/*bForce=*/true))
		{
			const uint64 NewCreates = Stats.TotalQueueCreates.fetch_add(1, std::memory_order_relaxed) + 1;
			TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalQueueCreates"), int64(NewCreates));
		}
		return;
	}

	if (PollResult == FZenQueueClient::EPollResult::TransportFailure)
	{
		// Transient. Skip this tick; next sleep + retry.
		return;
	}

	if (CompletedLsns.IsEmpty())
	{
		return;
	}

	// 3) Drain completed LSNs.
	int32 LastDepth = -1;
	{
		FScopeLock Lock(&InFlightLock);
		CompletedLsns.RemoveAll([this](int32 Lsn) { return !InFlightByLsn.Contains(Lsn); });
	}
	TArray<FCbPackage> Batch;
	int32 BatchStart = 0;
	bool bBatchFailed = false;
	for (int32 Index = 0; Index < CompletedLsns.Num(); ++Index)
	{
		const int32 Lsn = CompletedLsns[Index];
		const int32 Count = FMath::Min(64, CompletedLsns.Num() - Index);
		if (Index >= BatchStart + Batch.Num() && Count > 1 && QueueClient->SupportsBatchResults())
		{
			BatchStart = Index;
			Batch.Reset();
			bBatchFailed = !QueueClient->FetchResults(MakeArrayView(CompletedLsns.GetData() + Index, Count), Batch);
			if (!bBatchFailed)
			{
				++Stats.ResultBatches;
				Stats.BatchedResults += Batch.Num();
			}
			else
			{
				// Every request of a failed batch is failed, by leaving its package null, without trying FetchResult for it.
				// The server drains a result when it is fetched, in a batch or individually, and most failures occur after
				// the server has drained the batch: a lost or invalid response, or an expired queue. Fetching those results
				// individually would only add a failed request for each. The remaining failures are those of a server that
				// cannot be reached, which an individual fetch would most likely not reach either.
				Batch.Reset();
				Batch.SetNum(Count);
			}
		}
		FRemoteBuildExecutionRequest* Request = nullptr;
		{
			FScopeLock Lock(&InFlightLock);
			if (FRemoteBuildExecutionRequest** Found = InFlightByLsn.Find(Lsn))
			{
				Request = *Found;
				InFlightByLsn.Remove(Lsn);
			}
			LastDepth = InFlightByLsn.Num();
		}

		if (Request == nullptr)
		{
			// Server reported an LSN we don't track. Possible causes: the request was already
			// cancelled and removed by the sweep above (and the server-side completion arrived
			// after); or LSN belongs to a previous queue lifetime. Safe to skip.
			continue;
		}

		FCbPackage ResultPackage;
		if (Batch.IsValidIndex(Index - BatchStart))
		{
			ResultPackage = MoveTemp(Batch[Index - BatchStart]);
			if (!ResultPackage)
			{
				Request->DeliverError(bBatchFailed
					? TEXT("queue FetchResults failed after completion")
					: TEXT("queue batch result missing or invalid after completion"));
				continue;
			}
		}
		else if (!QueueClient->FetchResult(Lsn, ResultPackage))
		{
			Request->DeliverError(TEXT("queue FetchResult failed after completion"));
			continue;
		}

		const uint64 NewLsnsCompleted = Stats.TotalLsnsCompleted.fetch_add(1, std::memory_order_relaxed) + 1;
		TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalLsnsCompleted"), int64(NewLsnsCompleted));
		Stats.TotalPackagesDownloaded.AddBlob(ResultPackage.GetObject().GetSize());
		Request->OnQueueResultReceived(MoveTemp(ResultPackage));
	}

	// Emit a single QueueDepth value at the end of the drain - cheaper than emitting once
	// per LSN, and the per-event QueuePollCompleted already carries the batch size.
	if (LastDepth >= 0)
	{
		TRACE_INT_VALUE(TEXT("DDCRemoteExec::QueueDepth"), LastDepth);
	}
}

} // namespace UE::DerivedData

TOptional<UE::DerivedData::FRemoteBuildWorkerExecutor> GRemoteBuildWorkerExecutor;

void InitDerivedDataBuildRemoteExecutor()
{
	if (!GRemoteBuildWorkerExecutor.IsSet())
	{
		GRemoteBuildWorkerExecutor.Emplace();
	}
}

void ShutdownDerivedDataBuildRemoteExecutor()
{
	GRemoteBuildWorkerExecutor.Reset();
}

void DumpDerivedDataBuildRemoteExecutorStats()
{
	static bool bHasRun = false;
	if (GRemoteBuildWorkerExecutor.IsSet() && !bHasRun)
	{
		bHasRun = true;
		GRemoteBuildWorkerExecutor->DumpStats();
	}
}
