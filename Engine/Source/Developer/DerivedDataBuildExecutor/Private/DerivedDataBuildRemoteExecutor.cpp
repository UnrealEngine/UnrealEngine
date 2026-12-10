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
#include "Misc/EngineVersion.h"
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
		QueueUnavailable      = 2,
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

// The request did not submit its action: it waits for the result of an identical action that the
// request PrimaryRequestId has on its way to the server or running there.
UE_TRACE_EVENT_BEGIN(DDCRemoteExec, ActionJoined, NoSync)
	UE_TRACE_EVENT_FIELD(uint32, RequestId)
	UE_TRACE_EVENT_FIELD(uint32, PrimaryRequestId)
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
 *   POST   /compute/queues/remote                              (idempotent queue create)
 *   POST   /compute/queues/{token}/jobs/{worker}?priority=N    (submit one action package to a worker)
 *   GET    /compute/queues/{token}/completed                   (batched completion poll)
 *   GET    /compute/queues/{token}/jobs/{lsn}                  (fetch one result package)
 *   POST   /compute/queues/{token}/results                     (fetch a batch of result packages)
 *   DELETE /compute/queues/{token}/jobs/{lsn}                  (cancel one action)
 *   DELETE /compute/queues/{token}                             (cancel the queue and its actions)
 *
 * The queue token is a 24-char lowercase hex OID returned by the create call. It is
 * idempotency-key-stable: re-creating with the same key returns the same token until the
 * queue is destroyed or expires (server-side ~15 min idle).
 *
 * An action is submitted to the worker that the request registered, by its descriptor hash, so
 * the server does not pick a worker by the action's function. That route answers 404 without a
 * body when the server does not have the worker, which is the case after the server restarts.
 * A 404 with a `need` list names attachments that the action lacks.
 *
 * The result of an action stays listed by the completion poll until it is fetched, and that
 * includes an action that was cancelled.
 *
 * The server answers 410 on every token route once the queue behind the token is gone. On the
 * routes that fetch, that is the only meaning of 410, and 404 means that the queue has no such
 * result. The submit route also answers 410 for a queue that still exists and no longer takes
 * work, because it was cancelled or is draining. Such a queue keeps answering the completion
 * poll, and creating a queue with its idempotency key returns a replacement. Servers that
 * predate 410 answered 404 to the completion poll for a queue that is gone.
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

	enum class ECreateResult : uint8
	{
		Created,		// a token is established
		Unavailable,	// the server gave no answer, or one that may differ later; worth trying again
		Refused			// the configuration or the server rules the queue out; trying again will not help
	};

	enum class ESubmitResult : uint8
	{
		Ok,
		WorkerMissing,	// the server does not have the worker; register it and submit again
		Failed
	};

	/** A result package and the status that the server answered for it. The package is null unless the status is 200. */
	struct FResult
	{
		FCbPackage Package;
		int32 HttpStatus = 0;
	};

	/**
	 * The endpoint must be the one that the pool sends to, and must outlive this client.
	 *
	 * OnQueueGone is called, from the thread that made the request, when a route other than the completion poll answers
	 * that the queue is gone or takes no more work. The owner should then poll and call InvalidateClosedQueue soon,
	 * because those are what report that the queue has to be recreated.
	 */
	FZenQueueClient(const UE::Zen::FZenServiceEndpoint& InEndpoint, UE::Zen::FZenHttpRequestPool& InPool, FString InIdempotencyKey,
		TUniqueFunction<void ()>&& InOnQueueGone)
		: Endpoint(InEndpoint)
		, Pool(InPool)
		, IdempotencyKey(MoveTemp(InIdempotencyKey))
		, OnQueueGone(MoveTemp(InOnQueueGone))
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

		// Tags tell the queues of different clients apart in what the server reports.
		if (FApp::HasProjectName())
		{
			AddTag(TEXTVIEW("project"), FApp::GetProjectName());
		}
		AddTag(TEXTVIEW("branch"), FApp::GetBranchName());
		if (const uint32 Changelist = FEngineVersion::Current().GetChangelist())
		{
			AddTag(TEXTVIEW("cl"), WriteToString<16>(Changelist).ToView());
		}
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
	// unless bForce is set. bQuiet logs a failure that is worth trying again at Verbose, for
	// a caller that has already reported one.
	ECreateResult EnsureQueue(bool bForce = false, bool bQuiet = false);

	// Submit a single action package to the worker with the given descriptor hash. The package's
	// main object is the action descriptor; attachments are the input values. On Ok, OutLsn is
	// populated. OutHttpStatus is the status that the server answered, or 0 when it gave no
	// answer or when there was no token to submit with. A 410 fails the submission, marks the
	// queue as closed and calls OnQueueGone. It keeps the token, so that results which are ready
	// can still be fetched. OutQueueToken is the token of the queue that the action was submitted
	// to, which is the queue that OutLsn belongs to: see IsQueueToken.
	ESubmitResult SubmitAction(const FCbPackage& ActionPackage, const FIoHash& WorkerId, EPriority Priority,
		int32& OutLsn, int32& OutHttpStatus, FString& OutQueueToken);

	// Returns whether Token is the token of the current queue. An LSN means something only in the
	// queue that issued it, and a queue can be replaced between a submission and what follows it.
	bool IsQueueToken(const FString& Token) const
	{
		FScopeLock Lock(&TokenLock);
		return !Token.IsEmpty() && QueueToken == Token;
	}

	// Forgets the token of the current queue if it refused a submission with a 410, and returns
	// whether it did. The queue is cancelled on the server, because nothing collects what is left
	// in it. The caller must then fail what is in flight and call EnsureQueue with bForce.
	// Called by the thread that polls, after a poll that the queue answered.
	bool InvalidateClosedQueue();

	// Poll for completed actions in this queue. On Ok, OutCompletedLsns is populated (may be empty).
	// On QueueExpired the cached token has been invalidated; caller must EnsureQueue and resubmit.
	// OutHttpStatus is the status that the server answered, or 0 when it gave no answer or when
	// there was no token to poll with.
	EPollResult PollCompleted(TArray<int32>& OutCompletedLsns, int32& OutHttpStatus);

	// Fetch the result package for an LSN that PollCompleted reported as completed.
	// Returns true on 200 OK with a populated package; false on any other status.
	// OutHttpStatus is the status that the server answered, or 0 when it gave no answer.
	// A 410 invalidates the cached token and calls OnQueueGone.
	bool FetchResult(int32 Lsn, FCbPackage& OutPackage, int32& OutHttpStatus);
	// Fetches the results of several LSNs in one request. Returns false, with OutHttpStatus as
	// for FetchResult, when the response as a whole is no use. Otherwise OutResults has the
	// results of a prefix of Lsns, each with the status that the server gave it.
	bool FetchResults(TConstArrayView<int32> Lsns, TArray<FResult>& OutResults, int32& OutHttpStatus);
	bool SupportsBatchResults() const { return bBatchResults; }

	// Asks the server to cancel an action, and returns the status that it answered: 204 when the
	// action was cancelled, 202 when the cancel was recorded and is applied later, and 404 when
	// the queue has no active action with this LSN, because it finished or never existed. Returns
	// 0 when the server gave no answer or when there is no token. A 410 invalidates the cached
	// token. Called by the thread that polls.
	int32 CancelAction(int32 Lsn);

	// Fetches the result of an action only to make the server stop listing it, and returns the
	// status that the server answered: 200 when it had the result, which it has now dropped, 202
	// when the action has not ended or has ended and its result is not listed yet, and 404 when it
	// has no result and no action with this LSN. Returns 0 when the server gave no answer, in which
	// case it may or may not have dropped the result, or when there is no token. A 410 invalidates
	// the cached token. Called by the thread that polls.
	int32 DiscardResult(int32 Lsn);

	// Cancels the queue and every action in it, and forgets its token. Best-effort and idempotent.
	// Called on shutdown, after the thread that polls has stopped.
	void CancelQueue();

private:
	// Limits on creating and cancelling a queue, which the executor does on the game thread while it starts up and shuts
	// down, and on the small requests about one action that the polling thread makes besides the poll and the fetches.
	static constexpr uint32 QueueLifetimeConnectTimeoutMS = 2000;
	static constexpr uint32 QueueLifetimeTimeoutMS = 10000;

	// Limits that the server sets on the tags of a queue.
	static constexpr int32 MaxTags = 16;
	static constexpr int32 MaxTagLen = 64;

	const UE::Zen::FZenServiceEndpoint& Endpoint;
	UE::Zen::FZenHttpRequestPool& Pool;
	const FString IdempotencyKey;
	const TUniqueFunction<void ()> OnQueueGone;
	TArray<FString> Tags;
	bool bBatchResults = false;
	int32 MaxRetries = -1;
	FString Gateway;
	FString Orchestrator;
	FString LocalExecution;
	bool HasRouteOverride() const { return !Gateway.IsEmpty() || !Orchestrator.IsEmpty() || !LocalExecution.IsEmpty(); }
	bool CheckRoute(FCbObjectView Route) const;

	mutable FCriticalSection TokenLock;
	FString QueueToken;	// 24-char lowercase hex; empty if not yet established
	FString ClosedToken;	// token of a queue that refused a submission with a 410; empty if none did
	int32 QueueId = -1;

	// Builds the queue-scoped URI prefix "/compute/queues/{token}". Returns false if no token.
	bool BuildQueueUri(TStringBuilder<128>& OutUri, FString* OutToken = nullptr) const;

	// Status that the server answers on a token route once the queue behind the token is gone.
	static constexpr int32 QueueGoneStatus = 410;

	// Forgets the token of a queue that the server reported as gone. Only the thread that polls calls this and
	// EnsureQueue, so the token that is forgotten is the one that the failed request used.
	void InvalidateQueue();

	// Asks the server to cancel the queue with this token and every action in it. Best-effort.
	void DeleteQueue(const FString& Token);

	// Adds the tag "Name=Value" in the form that the server accepts: 1 to 64 of the ASCII letters and digits and
	// . _ - : = + @, with any other character replaced. The server refuses to create a queue with a tag that is not
	// valid, with one that repeats another, or with more than 16 of them.
	void AddTag(FStringView Name, FStringView Value);
};


/** Returns the `error` text of a response that is a compact binary object with one, and an empty string otherwise. */
static FString ReadZenErrorText(const UE::Zen::FZenHttpRequest& Request)
{
	const TArray64<uint8>& Buffer = Request.GetResponseBuffer();
	if (Buffer.IsEmpty() || ValidateCompactBinary(MakeMemoryView(Buffer), ECbValidateMode::Default) != ECbValidateError::None)
	{
		return FString();
	}
	return FString(FCbFieldView(Buffer.GetData()).AsObjectView()[ANSITEXTVIEW("error")].AsString());
}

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
	/** The server refused to register the worker, and will refuse it again. */
	Rejected,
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

	void Cancel() final;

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

	// Set once the server has answered a submission that it does not have the worker, and this
	// request has gone back to register it. A second such answer fails the request.
	bool bWorkerRegisteredAgain = false;

	// Joining of identical actions. A request for an action that another request already has on its
	// way to the server, or running there, does not submit it again: it joins that request, the
	// primary for the action, and is given the same result. bJoinPrimary is set while this request
	// is the primary for its action, and JoinFollowers are then the requests that joined it.
	// JoinPrimary is the request that this one has joined, and is reset when that request takes
	// this one off its list to give it the result. All three are guarded by the executor's JoinLock.
	// A request on a list stays alive: it ends only when the primary delivers to it, or when its
	// own Cancel takes it off the list.
	bool bJoinPrimary = false;
	FRemoteBuildExecutionRequest* JoinPrimary = nullptr;
	TArray<FRemoteBuildExecutionRequest*> JoinFollowers;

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
	// Returns whether the request goes on after a response to a worker request. bRegistration is set for a request
	// that registers the worker, which the server answers with a 400 when it cannot serve the worker.
	bool CheckWorkerResponse(const UE::Zen::FZenHttpRequest& Request, UE::Zen::FZenHttpRequest::Result Result, const TCHAR* Operation,
		bool bAllowMissing, bool bRegistration);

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
	// bExpected logs the failure at Verbose, for one whose cause has already been reported.
	void DeliverError(const TCHAR* Reason, bool bExpected = false);
	void DeliverCancel();

	// Called by the executor's polling thread when a fetched result package is available for
	// this request's LSN. Performs cancellation and decode-and-deliver inline (the polling
	// thread has already paid the HTTP cost via FetchResult). HttpStatus is the status that
	// the server answered for the result.
	void OnQueueResultReceived(FCbPackage&& Package, int32 HttpStatus);

	// Called by the executor's polling thread when the result for this request's LSN could not
	// be fetched. HttpStatus is the status that the server answered, or 0 when it gave no answer.
	void OnQueueResultFailed(int32 HttpStatus, const TCHAR* Reason);

	// Called on a request that joined another one when that request failed for Reason.
	void OnJoinedActionFailed(const TCHAR* Reason);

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
		GConfig->GetBool(TEXT("DerivedDataBuildRemoteExecutor"), TEXT("bJoinIdenticalActions"), bJoinIdenticalActions, GEngineIni);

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
				QueueClient = MakeUnique<FZenQueueClient>(ComputeEndpoint, *RequestPool, MoveTemp(IdempotencyKey),
					[this]
					{
						// Poll now instead of after the wait, so that a queue that is gone is recreated without delay.
						if (ProcessingThreadEvent != nullptr)
						{
							ProcessingThreadEvent->Trigger();
						}
					});

				const FZenQueueClient::ECreateResult QueueCreated = QueueClient->EnsureQueue();
				if (QueueCreated == FZenQueueClient::ECreateResult::Created)
				{
					const uint64 NewCreates = Stats.TotalQueueCreates.fetch_add(1, std::memory_order_relaxed) + 1;
					TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalQueueCreates"), int64(NewCreates));
					UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display,
						"DDC remote build executor using compute queue (token=%ls)",
						*QueueClient->GetQueueTokenForLogging());
				}
				else if (QueueCreated == FZenQueueClient::ECreateResult::Unavailable)
				{
					// The server may only be busy or starting. The polling thread keeps trying, and Build turns
					// work away without a request to the server until there is a queue.
					bAwaitingQueue = true;
					NextQueueCreateSeconds = FPlatformTime::Seconds() + QueueCreateRetrySeconds;
					UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
						"DDC remote build executor: could not create a compute queue on the Zen server; "
						"it will be tried again, and no build runs remotely until it succeeds");
				}
				else
				{
					UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
						"DDC remote build executor: failed to create a compute queue on the Zen server; remote execution is disabled for this session");
				}

				if (QueueCreated != FZenQueueClient::ECreateResult::Refused)
				{
					ProcessingThreadEvent = FPlatformProcess::GetSynchEventFromPool(/* bIsManualReset = */ false);
					ProcessingThread = TUniquePtr<FRunnableThread>(FRunnableThread::Create(this, TEXT("FRemoteBuildWorkerExecutor"), 0, TPri_BelowNormal));
					bEnabled = ProcessingThread.IsValid();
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
					QueueClient->CancelQueue();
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

			// Cancel the server-side queue, so that the server stops the actions that are left in it:
			// nothing collects their results. A drain would let them run to completion. This comes
			// last so the polling thread is guaranteed quiesced. It is best-effort and has a time limit.
			if (QueueClient.IsValid())
			{
				QueueClient->CancelQueue();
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

		// Without a queue there is nowhere to submit to. That lasts for as long as the server refuses or fails to
		// create one, so the build is turned away here, without a request to the server or a warning for each build.
		if (!QueueClient->HasQueue())
		{
			UE_TRACE_LOG(DDCRemoteExec, HeuristicRejected, DDCRemoteExecChannel)
				<< HeuristicRejected.RequestId(NewRequestId)
				<< HeuristicRejected.Reason((uint8)DDCRemoteExecTrace::EHeuristicReason::QueueUnavailable);
			OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
			return;
		}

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
				// Adaptive: 250ms when in-flight work exists or results are still to be discarded,
				// 2s when idle. A result whose fetch failed is fetched again after a wait of a
				// second or more, which the idle rate serves. Polling does not keep the queue alive:
				// the server expires a queue 15 minutes after its last action finished, and the poll
				// that finds it gone recreates it. Stop() triggers the event to end the wait early,
				// and so does a request that finds the queue gone.
				bool bHasInFlight = false;
				for (const TPair<int32, FAbandonedAction>& Pair : AbandonedLsns)
				{
					if (Pair.Value.bCancelPending || Pair.Value.FailedFetches == 0)
					{
						bHasInFlight = true;
						break;
					}
				}
				if (!bHasInFlight)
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
		// Cancel any in-flight requests so their owners don't hang on Wait(). A submission that the
		// server answers after this point is turned away by RegisterInFlight, because nothing would
		// deliver its result.
		TArray<FRemoteBuildExecutionRequest*> ToCancel;
		{
			FScopeLock Lock(&InFlightLock);
			bInFlightClosed = true;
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
		// Times that a worker which was on the server was found missing by a submission.
		std::atomic<uint64> TotalWorkersLost{0};
		// Requests that did not submit their action because an identical one was already in flight.
		std::atomic<uint64> TotalJoinedBuilds{0};

		// Compute queue counters.
		std::atomic<uint64> TotalQueueCreates{0};
		std::atomic<uint64> TotalQueueExpiries{0};
		std::atomic<uint64> TotalCompletedPolls{0};
		std::atomic<uint64> TotalLsnsCompleted{0};
		std::atomic<uint64> ResultBatches{0};
		std::atomic<uint64> BatchedResults{0};
		std::atomic<uint64> TotalSubmitFailures{0};
		std::atomic<uint64> TotalQueueTimeouts{0};
		// Actions that the server was asked to cancel, and results that were fetched only to retire them.
		std::atomic<uint64> TotalActionCancels{0};
		std::atomic<uint64> TotalResultsDiscarded{0};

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
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Workers lost by the server", TotalWorkersLost.load());

			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Joined an action in flight", TotalJoinedBuilds.load());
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
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Action cancels sent", TotalActionCancels.load());
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display, "%-36s=%10" UINT64_FMT, "Results discarded", TotalResultsDiscarded.load());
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
	//
	// RegisterInFlight makes the polling thread deliver the result of the action with this LSN to the
	// request. QueueToken is the token of the queue that the action was submitted to. It returns
	// false, and registers nothing, if that is no longer the current queue or if the executor has shut
	// down: the requests that were in flight have been failed by then, and an LSN of the old queue
	// can be the LSN of another action in the new one. The check and the registration are one step
	// with respect to RecreateQueue, which runs after the old token has been forgotten.
	// ReplaceInFlight is for the polling thread, to register a request for an LSN of the current
	// queue in place of the request that it has just removed.
	bool RegisterInFlight(int32 Lsn, FRemoteBuildExecutionRequest* Request, const FString& QueueToken);
	void ReplaceInFlight(int32 Lsn, FRemoteBuildExecutionRequest* Request);
	void UnregisterInFlight(int32 Lsn, const FRemoteBuildExecutionRequest* Request);

	// One iteration of the queue-mode polling thread body. Sweeps cancelled requests, polls
	// for completed LSNs, and dispatches result fetches.
	void TickQueueMode();
	void RecreateQueue(bool bClosed);

	// Creates a queue when there is none. Returns whether there is one now. After a failure it waits
	// longer before each further attempt, and reports only the first failure. Called by the polling thread.
	bool TryCreateQueue();

	// Records the actions of requests that the polling thread gave up on as abandoned, and asks the
	// server to cancel them and those that an earlier call could not get an answer for. An action
	// that the server says it cannot cancel has finished: its result is fetched and dropped here if
	// the server has it ready. Called by the polling thread.
	void AbandonActions(TConstArrayView<int32> Lsns);

	// Fetches and drops the results of abandoned actions that the completion poll listed. A result
	// stays listed until it is fetched. Called by the polling thread.
	void DiscardAbandonedResults(TConstArrayView<int32> Lsns);

	// Records the outcome of fetching the result of an abandoned action to drop it. HttpStatus is
	// the status that the server gave for that result, or 0 for a fetch that failed as a whole.
	void OnAbandonedResultFetched(int32 Lsn, int32 HttpStatus);

	// Worker upload coordination, called from requests.
	//
	// GetWorkerDescriptor returns the cached descriptor and hash for the worker, building it on
	// first use. JoinWorkerUpload decides the request's role for the worker with this descriptor
	// hash; if it returns Waiting, the request has been added to the waiters and may be resumed
	// on another thread before JoinWorkerUpload returns, so the caller must not touch it again.
	// FinishWorkerUpload ends a Leader or Independent role and resumes any waiters.
	//
	// InvalidateWorkerUpload is for a request whose submission the server answered by saying that
	// it does not have the worker, as a server that restarted does. It makes the next request check
	// for the worker again, unless the worker was found or uploaded after SubmitStartCycles, which
	// was when the submission began. RejectWorkerUpload records that the server refused to
	// register the worker, so that requests fail without asking it again. ResetWorkerUploads
	// forgets what is known about every worker on the server, for when its queue is found gone.
	void GetWorkerDescriptor(const FBuildWorker& Worker, FCbObject& OutDescriptor, FIoHash& OutHash);
	EWorkerUploadRole JoinWorkerUpload(const FIoHash& WorkerHash, FRemoteBuildExecutionRequest* Request);
	void FinishWorkerUpload(const FIoHash& WorkerHash, EWorkerUploadRole Role, bool bReady);
	void InvalidateWorkerUpload(const FIoHash& WorkerHash, uint64 SubmitStartCycles);
	void RejectWorkerUpload(const FIoHash& WorkerHash);
	void ResetWorkerUploads();

	// Joining of identical actions, called from requests and from the polling thread. See the
	// request's JoinPrimary.
	//
	// JoinAction makes the request the primary for its action, or adds it to the requests that
	// joined the primary and returns true. A request that joined may be ended on another thread
	// before JoinAction returns, so the caller must not touch it again.
	// EndJoin ends the request's time as primary and returns the requests that joined it, which
	// the caller must deliver to. It returns nothing for a request that is not a primary.
	// HandOffJoin is for a primary that was cancelled: it makes the first request that joined it
	// the primary for the rest and returns it, for the caller to give it the action in flight or
	// to start it. It returns null when no request joined.
	// LeaveJoin is for a request whose owner cancels it: it returns true if the request was
	// waiting for a primary and no longer is, and the caller must then end it.
	bool JoinAction(FRemoteBuildExecutionRequest* Request);
	TArray<FRemoteBuildExecutionRequest*> EndJoin(FRemoteBuildExecutionRequest* Request);
	FRemoteBuildExecutionRequest* HandOffJoin(FRemoteBuildExecutionRequest* Request);
	bool LeaveJoin(FRemoteBuildExecutionRequest* Request);

	struct FWorkerDescriptor
	{
		FCbObject Object;
		FIoHash Hash;
	};

	struct FWorkerUploadState
	{
		TArray<FRemoteBuildExecutionRequest*> Waiters;
		// Cycle counter at the moment the worker was last found on or uploaded to the server.
		uint64 ReadyCycles = 0;
		int32 FailedAttempts = 0;
		bool bReady = false;
		bool bHasLeader = false;
		bool bRejected = false;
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
	// Give a request for an action that is already in flight the result of that action, instead of
	// submitting the action again.
	bool bJoinIdenticalActions = true;
	std::atomic<bool> bProcessingThreadRunning;

	TUniquePtr<FZenQueueClient> QueueClient;
	FCriticalSection InFlightLock;
	TMap<int32, FRemoteBuildExecutionRequest*> InFlightByLsn;
	// Set, under InFlightLock, once the polling thread has exited and nothing delivers results any more.
	bool bInFlightClosed = false;

	// What is known about an action that the polling thread gave up on.
	struct FAbandonedAction
	{
		// The server has not answered a request to cancel the action. It is asked again on a later tick.
		bool bCancelPending = false;
		// A fetch of the result failed, and the server may have taken the result off its list before it did,
		// or may not have. The next poll that the server answers tells: it lists the result, which is then
		// fetched again, or it does not, and the LSN is dropped.
		bool bFetchUnconfirmed = false;
		// Fetches of the result that failed, and the time before which it is not fetched again. The wait
		// starts at DiscardRetrySeconds and doubles with each failure, up to MaxDiscardRetrySeconds. The
		// LSN stays for as long as the server lists the result: giving up would leave the result on the
		// server until the queue ends.
		uint8 FailedFetches = 0;
		double NextFetchSeconds = 0.0;
	};
	static constexpr double DiscardRetrySeconds = 1.0;
	static constexpr double MaxDiscardRetrySeconds = 60.0;
	// The failed fetch of a result that is logged, once for each result.
	static constexpr uint8 DiscardFetchesLogged = 3;

	// Actions that the polling thread gave up on, by LSN, because their request was cancelled or
	// passed its deadline, and whose results are to be fetched and discarded once the completion
	// poll lists them, because the server lists a result until it is fetched. Also the LSNs of
	// requests that were failed because the fetch of their result failed, for the same reason.
	// An LSN that the poll lists and that is in neither this map nor InFlightByLsn is left alone:
	// it may belong to a submission that has not registered its request yet.
	// bAbandonedCancelsPending is set while an action in the map has bCancelPending set.
	// Used only by the polling thread.
	TMap<int32, FAbandonedAction> AbandonedLsns;
	bool bAbandonedCancelsPending = false;

	// State of creating a queue when there is none. bAwaitingQueue is set while the last attempt
	// failed, and the next one is made no earlier than NextQueueCreateSeconds. bQueueRefused is
	// set once an attempt was refused in a way that another attempt would not change. Written by
	// the constructor before the polling thread starts, and by the polling thread after that.
	static constexpr double MaxQueueCreateRetrySeconds = 60.0;
	double QueueCreateRetrySeconds = 2.0;
	double NextQueueCreateSeconds = 0.0;
	bool bAwaitingQueue = false;
	bool bQueueRefused = false;

	// The primary request for each action that is in flight, by action key. Guards the join members
	// of every request as well.
	FCriticalSection JoinLock;
	TMap<FIoHash, FRemoteBuildExecutionRequest*> JoinedActions;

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

	// An identical action that another request has on its way to the server, or running there, serves
	// this request too. The request that it joined ends this one, possibly before JoinAction returns.
	if (Executor.JoinAction(this))
	{
		return;
	}

	DetermineIfWorkerExists_Async();
}

void FRemoteBuildExecutionRequest::Cancel()
{
	bCancelPending.store(true, std::memory_order_relaxed);

	// A request that is waiting for the result of the request that it joined is in no stage of its own
	// that would notice the cancellation, so it ends here. The action goes on for the other requests.
	if (Executor.LeaveJoin(this))
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Verbose,
			"Request %u was cancelled while it waited for the result of an identical action", RequestId);
		DeliverCancel();
		return;
	}

	Wait();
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

	// Likewise for the requests that joined this one: every path that ends a request delivers to them
	// first, and this keeps them from waiting forever if one does not. A request that joined another
	// has been taken off that request's list by the time it ends, and this makes sure of it.
	for (FRemoteBuildExecutionRequest* Follower : Executor.EndJoin(this))
	{
		Follower->OnJoinedActionFailed(TEXT("the request that it joined ended without a result"));
	}
	Executor.LeaveJoin(this);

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

		// This request has not submitted its action. If other requests joined it, one of them takes
		// over and starts from the worker check.
		if (FRemoteBuildExecutionRequest* Heir = Executor.HandOffJoin(this))
		{
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Verbose,
				"Request %u submits the action of request %u, which was cancelled before it submitted it",
				Heir->RequestId, RequestId);
			Heir->DetermineIfWorkerExists_Async();
		}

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
	UE::Zen::FZenHttpRequest::Result Result, const TCHAR* Operation, bool bAllowMissing, bool bRegistration)
{
	if (ProcessCancellation())
	{
		return false;
	}
	const int32 Status = Request.GetResponseCode();
	if (bRegistration && Status == 400)
	{
		const FString Reason = ReadZenErrorText(Request);
		if (!Reason.IsEmpty())
		{
			// The server cannot serve this worker, for a reason that it gives and that holds for every request with
			// this descriptor: its platform or its transport, for example. Recorded so that the requests that follow
			// fail without asking again. This request reports the reason.
			Executor.RejectWorkerUpload(State.WorkerDescriptionId);
			DeliverError(*FString::Printf(TEXT("%s: HTTP 400: the server refused the worker: %s"), Operation, *Reason));
			return false;
		}
		// A 400 without a reason is about this upload and not about the worker: the server answers that way when a
		// file of the worker does not decompress or does not match its hash. Another upload may succeed, so the
		// worker is not recorded as refused, and the requests that wait for it try again.
		DeliverError(*FString::Printf(TEXT("%s: HTTP 400: the server did not accept the upload and gave no reason"), Operation));
		return false;
	}
	if (Result == Zen::FZenHttpRequest::Result::Failed)
	{
		DeliverError(*FString::Printf(TEXT("%s: curl %d (%s), HTTP %d"), Operation,
			Request.GetErrorCode(), *FString(Request.GetError()), Request.GetResponseCode()));
		return false;
	}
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
			if (Role == EWorkerUploadRole::Rejected)
			{
				if (!ProcessCancellation())
				{
					// The request that the server refused has reported why.
					DeliverError(TEXT("the server refused to register this worker"), /*bExpected*/ true);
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

			if (!CheckWorkerResponse(*Request, Result, TEXT("GetWorkerExists"), /*bAllowMissing*/ true, /*bRegistration*/ false))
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

			if (!CheckWorkerResponse(*Request, Result, TEXT("PostWorkerObject"), /*bAllowMissing*/ true, /*bRegistration*/ true))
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

			if (!CheckWorkerResponse(*Request, Result, TEXT("PostWorkerPackage"), /*bAllowMissing*/ false, /*bRegistration*/ true))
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

void FRemoteBuildExecutionRequest::DeliverError(const TCHAR* Reason, bool bExpected)
{
	if (bExpected)
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Verbose,
			"Remote build failed: request=%u worker=%ls action=%ls lsn=%d function=%ls: %ls",
			RequestId, *WriteToString<48>(State.WorkerDescriptionId), *WriteToString<48>(State.BuildAction.GetKey()),
			QueueLsn, *FString(State.BuildAction.GetFunction()), Reason);
	}
	else
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"Remote build failed: request=%u worker=%ls action=%ls lsn=%d function=%ls: %ls",
			RequestId, *WriteToString<48>(State.WorkerDescriptionId), *WriteToString<48>(State.BuildAction.GetKey()),
			QueueLsn, *FString(State.BuildAction.GetFunction()), Reason);
	}

	const uint64 NewErrored = Executor.Stats.TotalErroredRemoteBuilds.fetch_add(1, std::memory_order_relaxed) + 1;
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalErrored"), int64(NewErrored));

	// The requests that joined this one fail with it: the same action would fail for them.
	for (FRemoteBuildExecutionRequest* Follower : Executor.EndJoin(this))
	{
		Follower->OnJoinedActionFailed(Reason);
	}

	State.Owner.End(this, [this]
		{
			CompletionCallback({ State.BuildAction.GetKey(), {}, {}, EStatus::Error });
			CompletionEvent->Trigger();
		});
}

void FRemoteBuildExecutionRequest::OnJoinedActionFailed(const TCHAR* Reason)
{
	if (bCancelPending.load(std::memory_order_relaxed))
	{
		DeliverCancel();
		return;
	}

	// The request that this one joined has reported the failure.
	DeliverError(*WriteToString<256>(TEXT("the identical action that it joined failed: "), Reason), /*bExpected*/ true);
}

void FRemoteBuildExecutionRequest::DeliverCancel()
{
	UE_TRACE_LOG(DDCRemoteExec, RequestCancel, DDCRemoteExecChannel)
		<< RequestCancel.RequestId(RequestId)
		<< RequestCancel.Stage(LastStage.load(std::memory_order_relaxed));

	const uint64 NewCancelled = Executor.Stats.TotalCancelledRemoteBuilds.fetch_add(1, std::memory_order_relaxed) + 1;
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalCancelled"), int64(NewCancelled));

	// Requests that are still joined to this one are cancelled with it. That is the case only when
	// the executor shuts down: a request that its owner cancels hands its action to one of them
	// before it gets here, and one that received a result or a failure has passed it on to them.
	for (FRemoteBuildExecutionRequest* Follower : Executor.EndJoin(this))
	{
		Follower->DeliverCancel();
	}

	FinalStatus = (uint8)DDCRemoteExecTrace::EFinalStatus::Cancel;
	State.Owner.End(this, [this]
		{
			CompletionCallback({ State.BuildAction.GetKey(), {}, {}, EStatus::Canceled });
			CompletionEvent->Trigger();
		});
}

void FRemoteBuildExecutionRequest::OnQueueResultFailed(int32 HttpStatus, const TCHAR* Reason)
{
	// Polling thread context. The LSN map entry has already been removed by the caller.
	bQueueResultReceived = true;

	if (bCancelPending.load(std::memory_order_relaxed))
	{
		// The failure is still the outcome for the requests that joined this one.
		for (FRemoteBuildExecutionRequest* Follower : Executor.EndJoin(this))
		{
			Follower->OnJoinedActionFailed(Reason);
		}
		DeliverCancel();
		return;
	}

	UE_TRACE_LOG(DDCRemoteExec, ResultReceived, DDCRemoteExecChannel)
		<< ResultReceived.RequestId(RequestId)
		<< ResultReceived.MainObjectBytes(0)
		<< ResultReceived.AttachmentCount(0)
		<< ResultReceived.AttachmentTotalBytes(0)
		<< ResultReceived.HttpStatus(HttpStatus);

	DeliverError(Reason);
}

void FRemoteBuildExecutionRequest::OnQueueResultReceived(FCbPackage&& Package, int32 HttpStatus)
{
	// Polling thread context. The LSN map entry has already been removed by the caller.
	bQueueResultReceived = true;

	// The requests that joined this one get the same result, whether or not this one was cancelled.
	// Each decodes its own copy of the package, which shares the buffers, and handles its own cancellation.
	for (FRemoteBuildExecutionRequest* Follower : Executor.EndJoin(this))
	{
		Follower->OnQueueResultReceived(FCbPackage(Package), HttpStatus);
	}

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
		<< ResultReceived.HttpStatus(HttpStatus);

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
			int32 HttpStatus = 0;
			FString SubmitQueueToken;
			const uint64 SubmitStartCycles = FPlatformTime::Cycles64();
			const FZenQueueClient::ESubmitResult SubmitResult = Executor.QueueClient->SubmitAction(
				ActionPackage, State.WorkerDescriptionId, State.Owner.GetPriority(), Lsn, HttpStatus, SubmitQueueToken);

			// HttpStatus is the status that the server answered, and 0 when it gave no answer.
			UE_TRACE_LOG(DDCRemoteExec, ActionSubmit, DDCRemoteExecChannel)
				<< ActionSubmit.RequestId(RequestId)
				<< ActionSubmit.ActionHash(reinterpret_cast<const uint8*>(State.ActionId.GetBytes()), uint32(sizeof(FIoHash::ByteArray)))
				<< ActionSubmit.PackageBytes(PackageBytes + AttachmentBytesTotal)
				<< ActionSubmit.AttachmentCount(uint32(AttachmentCount))
				<< ActionSubmit.HttpStatus(HttpStatus)
				<< ActionSubmit.Lsn(Lsn);

			if (SubmitResult == FZenQueueClient::ESubmitResult::WorkerMissing && !bWorkerRegisteredAgain)
			{
				// The server had the worker when this request checked, or when an earlier one did, and has lost it
				// since: it restarted, most likely. Register the worker again and submit once more. Only once,
				// because a server that keeps answering this way is not one that registering the worker fixes.
				bWorkerRegisteredAgain = true;
				Executor.InvalidateWorkerUpload(State.WorkerDescriptionId, SubmitStartCycles);
				DetermineIfWorkerExists_Async();
				return;
			}

			if (SubmitResult != FZenQueueClient::ESubmitResult::Ok)
			{
				const uint64 NewSubmitFailures = Executor.Stats.TotalSubmitFailures.fetch_add(1, std::memory_order_relaxed) + 1;
				TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalSubmitFailures"), int64(NewSubmitFailures));
				DeliverError(SubmitResult == FZenQueueClient::ESubmitResult::WorkerMissing
					? TEXT("queue submit failed: the server does not have the worker after it was registered again")
					: TEXT("queue submit failed"));
				return;
			}

			// Order matters: write all per-request state BEFORE publishing `this` to the
			// in-flight map. Once RegisterInFlight returns, the polling thread can find this
			// request, observe bCancelPending or expiry, and destroy it via DeliverCancel /
			// DeliverError. Any access to members after RegisterInFlight is a UAF.
			QueueLsn = Lsn;
			SubmissionCycles = FPlatformTime::Cycles64();
			LastStage.store((uint8)DDCRemoteExecTrace::EStage::ResultWait, std::memory_order_relaxed);
			if (!Executor.RegisterInFlight(Lsn, this, SubmitQueueToken))
			{
				// The queue that took the action was replaced, or the executor shut down, after the server
				// answered and before this point. The requests that were in flight then have been failed, and
				// this one was not among them. Its LSN means nothing in the queue that the polling thread
				// polls now, where it may be the LSN of another request's action. Not registered, so this
				// request is still this thread's to end.
				if (!ProcessCancellation())
				{
					DeliverError(TEXT("the Zen queue was replaced before the submitted action was registered"));
				}
				return;
			}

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

bool FZenQueueClient::BuildQueueUri(TStringBuilder<128>& OutUri, FString* OutToken) const
{
	FScopeLock Lock(&TokenLock);
	if (QueueToken.IsEmpty())
	{
		return false;
	}
	OutUri.Reset();
	OutUri.Append(TEXT("/compute/queues/"));
	OutUri.Append(*QueueToken);
	if (OutToken)
	{
		*OutToken = QueueToken;
	}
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

void FZenQueueClient::AddTag(FStringView Name, FStringView Value)
{
	if (Value.IsEmpty() || Tags.Num() >= MaxTags)
	{
		return;
	}
	FString Tag = WriteToString<96>(Name, TEXTVIEW("="), Value).ToString();
	Tag.LeftInline(MaxTagLen);
	for (TCHAR& Char : Tag)
	{
		const bool bValid = (Char >= TEXT('a') && Char <= TEXT('z')) || (Char >= TEXT('A') && Char <= TEXT('Z')) ||
			(Char >= TEXT('0') && Char <= TEXT('9')) || Char == TEXT('.') || Char == TEXT('_') || Char == TEXT('-') ||
			Char == TEXT(':') || Char == TEXT('=') || Char == TEXT('+') || Char == TEXT('@');
		if (!bValid)
		{
			Char = TEXT('_');
		}
	}
	Tags.AddUnique(MoveTemp(Tag));
}

FZenQueueClient::ECreateResult FZenQueueClient::EnsureQueue(bool bForce, bool bQuiet)
{
	{
		FScopeLock Lock(&TokenLock);
		if (!bForce && !QueueToken.IsEmpty())
		{
			return ECreateResult::Created;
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
			return ECreateResult::Refused;
		}
		if (!LocalExecution.IsEmpty() && LocalExecution != TEXT("prefer") && LocalExecution != TEXT("allow") &&
			LocalExecution != TEXT("never") && LocalExecution != TEXT("only"))
		{
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Error, "QueueLocalExecution must be prefer, allow, never, or only.");
			return ECreateResult::Refused;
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
	if (!Tags.IsEmpty())
	{
		Body.BeginArray(ANSITEXTVIEW("tags"));
		for (const FString& Tag : Tags)
		{
			Body.AddString(*Tag);
		}
		Body.EndArray();
	}
	Body.EndObject();
	FCbObject BodyObject = Body.Save().AsObject();

	// Not a request from the pool, because those have no limit on the time that a server takes to respond, and a server
	// that accepts this request without answering it would otherwise block the game thread forever.
	UE::Zen::FZenHttpRequest Request(Endpoint, /*bLogErrors*/ false, QueueLifetimeConnectTimeoutMS, QueueLifetimeTimeoutMS);
	UE::Zen::FZenHttpRequest::Result Result = Request.PerformBlockingPost(
		TEXTVIEW("/compute/queues/remote"), BodyObject, UE::Zen::EContentType::CbObject);

	// No answer, and the answers of a server that is busy or not ready, are worth another attempt later.
	const int ResponseCode = Request.GetResponseCode();
	const bool bNoAnswer = Result != UE::Zen::FZenHttpRequest::Result::Success;
	if (bNoAnswer || ResponseCode == 408 || ResponseCode == 429 || ResponseCode >= 500)
	{
		const FString Failure = bNoAnswer
			? FString::Printf(TEXT("curl error %d (%s)"), Request.GetErrorCode(), *FString(Request.GetError()))
			: FString::Printf(TEXT("HTTP %d"), ResponseCode);
		if (bQuiet)
		{
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Verbose, "Queue create failed: %ls", *Failure);
		}
		else
		{
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning, "Queue create failed: %ls", *Failure);
		}
		return ECreateResult::Unavailable;
	}

	if (!UE::Zen::IsSuccessCode(ResponseCode))
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"Queue create failed: HTTP %d %ls", ResponseCode, *ReadZenErrorText(Request));
		return ECreateResult::Refused;
	}

	FCbObjectView Response = Request.GetResponseAsObject();
	FString NewToken(Response[ANSITEXTVIEW("queue_token")].AsString());
	if (!CheckRoute(Response["route"].AsObjectView()))
	{
		return ECreateResult::Refused;
	}
	int32 NewQueueId = (int32)Response[ANSITEXTVIEW("queue_id")].AsInt32();

	if (NewToken.IsEmpty())
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"Queue create returned empty queue_token");
		return ECreateResult::Refused;
	}

	{
		FScopeLock Lock(&TokenLock);
		QueueToken = MoveTemp(NewToken);
		QueueId = NewQueueId;
	}
	return ECreateResult::Created;
}

FZenQueueClient::ESubmitResult FZenQueueClient::SubmitAction(const FCbPackage& ActionPackage, const FIoHash& WorkerId,
	EPriority Priority, int32& OutLsn, int32& OutHttpStatus, FString& OutQueueToken)
{
	OutLsn = -1;
	OutHttpStatus = 0;
	OutQueueToken.Reset();

	TStringBuilder<128> Uri;
	FString SubmitToken;
	if (!BuildQueueUri(Uri, &SubmitToken))
	{
		// The queue was found gone since Build let this request in, and has not been replaced yet.
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Log,
			"SubmitAction called without an established queue token");
		return ESubmitResult::Failed;
	}
	Uri.Append(TEXT("/jobs/"));
	Uri << WorkerId;
	Uri.Append(TEXT("?priority="));
	Uri.Appendf(TEXT("%u"), (uint8)Priority);

	UE::Zen::FZenScopedRequestPtr Request(&Pool, false);
	UE::Zen::FZenHttpRequest::Result Result = Request->PerformBlockingPostPackage(
		Uri.ToView(), ActionPackage, UE::Zen::EContentType::CbObject);

	if (Result != UE::Zen::FZenHttpRequest::Result::Success)
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"SubmitAction transport failure (curl=%d)", Request->GetErrorCode());
		return ESubmitResult::Failed;
	}

	const int ResponseCode = Request->GetResponseCode();
	OutHttpStatus = ResponseCode;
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
				return ESubmitResult::Failed;
			}
		}
		// The server does not have the worker. A server that predates 410 also answers this way for a queue that
		// is gone, which the completion poll finds, and the submission that follows fails the same way.
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Log,
			"SubmitAction HTTP 404: the Zen server does not have worker %ls", *WriteToString<48>(WorkerId));
		return ESubmitResult::WorkerMissing;
	}

	if (ResponseCode == 424)
	{
		// The server takes no actions at the moment, and says why: it is shutting down, for example.
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"SubmitAction HTTP 424: %ls", *ReadZenErrorText(*Request));
		return ESubmitResult::Failed;
	}

	if (ResponseCode == QueueGoneStatus)
	{
		// The queue is gone, or it exists and takes no more work because it was cancelled or is draining. Either way
		// it has to be replaced, which the polling thread does: it finds a queue that is gone when it polls, and one
		// that is closed through InvalidateClosedQueue, after it has fetched the results that the queue has ready.
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"SubmitAction HTTP %d: the Zen queue no longer takes work and will be recreated", ResponseCode);
		{
			// Not marked if the polling thread has replaced the queue since this submission read the token.
			FScopeLock Lock(&TokenLock);
			if (QueueToken == SubmitToken)
			{
				ClosedToken = MoveTemp(SubmitToken);
			}
		}
		OnQueueGone();
		return ESubmitResult::Failed;
	}

	if (!UE::Zen::IsSuccessCode(ResponseCode))
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"SubmitAction HTTP %d", ResponseCode);
		return ESubmitResult::Failed;
	}

	FCbObjectView Response = Request->GetResponseAsObject();
	FCbFieldView LsnField = Response[ANSITEXTVIEW("lsn")];
	if (!LsnField.IsInteger())
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"SubmitAction response missing 'lsn' field");
		return ESubmitResult::Failed;
	}
	OutLsn = (int32)LsnField.AsInt32();
	OutQueueToken = MoveTemp(SubmitToken);
	return ESubmitResult::Ok;
}

void FZenQueueClient::InvalidateQueue()
{
	FScopeLock Lock(&TokenLock);
	QueueToken.Reset();
	ClosedToken.Reset();
	QueueId = -1;
}

bool FZenQueueClient::InvalidateClosedQueue()
{
	FString Token;
	{
		FScopeLock Lock(&TokenLock);
		if (ClosedToken.IsEmpty() || ClosedToken != QueueToken)
		{
			return false;
		}
		Token = MoveTemp(QueueToken);
		QueueToken.Reset();
		ClosedToken.Reset();
		QueueId = -1;
	}
	// A queue that is draining still runs the actions that it has, and their requests are about to be failed.
	DeleteQueue(Token);
	return true;
}

void FZenQueueClient::DeleteQueue(const FString& Token)
{
	// Not a request from the pool, because those have no limit on the time that a server takes to respond, and this
	// is also called on the game thread while the executor shuts down. The response is not checked: what the server
	// does not cancel is left to the idle expiry of its queue.
	UE::Zen::FZenHttpRequest Request(Endpoint, /*bLogErrors*/ false, QueueLifetimeConnectTimeoutMS, QueueLifetimeTimeoutMS);
	(void)Request.PerformBlockingDelete(WriteToString<128>(TEXTVIEW("/compute/queues/"), Token));
}

void FZenQueueClient::CancelQueue()
{
	FString Token;
	{
		FScopeLock Lock(&TokenLock);
		Token = MoveTemp(QueueToken);
		QueueToken.Reset();
		ClosedToken.Reset();
		QueueId = -1;
	}
	if (!Token.IsEmpty())
	{
		DeleteQueue(Token);
	}
}

int32 FZenQueueClient::CancelAction(int32 Lsn)
{
	TStringBuilder<128> Uri;
	if (!BuildQueueUri(Uri))
	{
		return 0;
	}
	Uri.Append(TEXT("/jobs/"));
	Uri.Appendf(TEXT("%d"), Lsn);

	// Not a request from the pool, because those have no limit on the time that a server takes to respond. A server
	// that accepts this request without answering it would otherwise hold the polling thread, and with it the
	// results and deadlines of every other request and the shutdown of the executor, for as long as it likes.
	UE::Zen::FZenHttpRequest Request(Endpoint, /*bLogErrors*/ false, QueueLifetimeConnectTimeoutMS, QueueLifetimeTimeoutMS);
	if (Request.PerformBlockingDelete(Uri.ToView()) != UE::Zen::FZenHttpRequest::Result::Success)
	{
		return 0;
	}
	const int32 ResponseCode = Request.GetResponseCode();
	if (ResponseCode == QueueGoneStatus)
	{
		// The queue and its actions are gone. The poll that follows reports the expiry.
		InvalidateQueue();
	}
	return ResponseCode;
}

int32 FZenQueueClient::DiscardResult(int32 Lsn)
{
	TStringBuilder<128> Uri;
	if (!BuildQueueUri(Uri))
	{
		return 0;
	}
	Uri.Append(TEXT("/jobs/"));
	Uri.Appendf(TEXT("%d"), Lsn);

	// Not a request from the pool, for the reason given in CancelAction. The result is read and dropped.
	UE::Zen::FZenHttpRequest Request(Endpoint, /*bLogErrors*/ false, QueueLifetimeConnectTimeoutMS, QueueLifetimeTimeoutMS);
	if (Request.PerformBlockingDownload(Uri.ToView(), nullptr, UE::Zen::EContentType::CbPackage) != UE::Zen::FZenHttpRequest::Result::Success)
	{
		return 0;
	}
	const int32 ResponseCode = Request.GetResponseCode();
	if (ResponseCode == QueueGoneStatus)
	{
		// The queue and its results are gone. The poll that follows reports the expiry.
		InvalidateQueue();
	}
	return ResponseCode;
}

FZenQueueClient::EPollResult FZenQueueClient::PollCompleted(TArray<int32>& OutCompletedLsns, int32& OutHttpStatus)
{
	OutCompletedLsns.Reset();
	OutHttpStatus = 0;

	TStringBuilder<128> Uri;
	if (!BuildQueueUri(Uri))
	{
		// A fetch found the queue gone, or the queue could not be recreated after it expired.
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
	OutHttpStatus = ResponseCode;
	// 410 is the answer for a queue that is gone. Servers that predate it answered 404.
	if (ResponseCode == QueueGoneStatus || ResponseCode == 404)
	{
		InvalidateQueue();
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

bool FZenQueueClient::FetchResults(TConstArrayView<int32> Lsns, TArray<FResult>& OutResults, int32& OutHttpStatus)
{
	OutHttpStatus = 0;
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
	const UE::Zen::FZenHttpRequest::Result Result =
		Request->PerformBlockingPost(Uri.ToView(), Body.Save().AsObject(), UE::Zen::EContentType::CbObject);
	if (Result == UE::Zen::FZenHttpRequest::Result::Success)
	{
		OutHttpStatus = Request->GetResponseCode();
	}
	if (OutHttpStatus != 200)
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning, "FetchResults HTTP %d (curl=%d)",
			Request->GetResponseCode(), Request->GetErrorCode());
		if (Request->GetResponseCode() == QueueGoneStatus)
		{
			// The queue and its results are gone. Without the token, the fetches that remain in this tick fail
			// without asking the server, and the next poll reports the expiry.
			InvalidateQueue();
			OnQueueGone();
		}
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
		const int32 Lsn = Lsns[OutResults.Num()];
		const int32 EntryLsn = Entry["lsn"].AsInt32(-1);
		if (EntryLsn != Lsn)
		{
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
				"FetchResults response has lsn=%d at index %d where lsn=%d was requested", EntryLsn, OutResults.Num(), Lsn);
			return false;
		}
		FResult& EntryResult = OutResults.AddDefaulted_GetRef();
		EntryResult.HttpStatus = Entry["status"].AsInt32();
		if (EntryResult.HttpStatus != 200)
		{
			UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning, "FetchResults status %d for lsn=%d", EntryResult.HttpStatus, Lsn);
			continue;
		}
		FCbFieldIterator Fields = FCbArray::Clone(Entry["package"].AsArrayView()).CreateIterator();
		if (!EntryResult.Package.TryLoad(Fields) || Fields || !EntryResult.Package.GetObject())
		{
			EntryResult.Package = FCbPackage();
		}
	}
	return true;
}

bool FZenQueueClient::FetchResult(int32 Lsn, FCbPackage& OutPackage, int32& OutHttpStatus)
{
	OutHttpStatus = 0;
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
	OutHttpStatus = ResponseCode;
	if (!UE::Zen::IsSuccessCode(ResponseCode))
	{
		// 404 here means the LSN was retired or never existed - completed-poll already told
		// us it was done, so 404 indicates a server-side state desync. Treat as failure.
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"FetchResult HTTP %d for lsn=%d", ResponseCode, Lsn);
		if (ResponseCode == QueueGoneStatus)
		{
			// The queue and its results are gone. See FetchResults.
			InvalidateQueue();
			OnQueueGone();
		}
		return false;
	}

	OutPackage = Request->GetResponseAsPackage();
	return true;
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
	if (Upload.bRejected)
	{
		return EWorkerUploadRole::Rejected;
	}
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
			Upload->ReadyCycles = FPlatformTime::Cycles64();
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

void FRemoteBuildWorkerExecutor::InvalidateWorkerUpload(const FIoHash& WorkerHash, uint64 SubmitStartCycles)
{
	{
		FScopeLock Lock(&WorkerLock);
		FWorkerUploadState* Upload = WorkerUploads.Find(WorkerHash);
		// Nothing to do if another request has reported the loss, or has found or uploaded the worker since
		// the submission began: the server's answer is then older than what is recorded.
		if (!Upload || !Upload->bReady || Upload->ReadyCycles > SubmitStartCycles)
		{
			return;
		}
		Upload->bReady = false;
	}

	Stats.TotalWorkersLost.fetch_add(1, std::memory_order_relaxed);
	UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display,
		"The Zen server no longer has worker %ls; registering it again", *WriteToString<48>(WorkerHash));
}

void FRemoteBuildWorkerExecutor::RejectWorkerUpload(const FIoHash& WorkerHash)
{
	FScopeLock Lock(&WorkerLock);
	WorkerUploads.FindOrAdd(WorkerHash).bRejected = true;
}

void FRemoteBuildWorkerExecutor::ResetWorkerUploads()
{
	// The entries stay, because they hold the requests that are checking for or uploading a worker and those
	// that wait for them. A server that lost its queue may have restarted, and one that restarted has lost its
	// workers and may not refuse the ones that it refused before.
	FScopeLock Lock(&WorkerLock);
	for (TPair<FIoHash, FWorkerUploadState>& Pair : WorkerUploads)
	{
		Pair.Value.bReady = false;
		Pair.Value.bRejected = false;
	}
}

// =====================================================================================
// FRemoteBuildWorkerExecutor - queue-mode helpers
// =====================================================================================

bool FRemoteBuildWorkerExecutor::RegisterInFlight(int32 Lsn, FRemoteBuildExecutionRequest* Request, const FString& QueueToken)
{
	int32 NewDepth;
	{
		FScopeLock Lock(&InFlightLock);
		// Checked under the lock that RecreateQueue and Exit empty the map under. RecreateQueue runs after the
		// token of the old queue was forgotten, so a request of the old queue either gets in before the map is
		// emptied, and is failed with the others, or finds here that its token is no longer the current one.
		if (bInFlightClosed || !QueueClient->IsQueueToken(QueueToken))
		{
			return false;
		}
		InFlightByLsn.Add(Lsn, Request);
		NewDepth = InFlightByLsn.Num();
	}
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::QueueDepth"), NewDepth);
	return true;
}

void FRemoteBuildWorkerExecutor::ReplaceInFlight(int32 Lsn, FRemoteBuildExecutionRequest* Request)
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

bool FRemoteBuildWorkerExecutor::JoinAction(FRemoteBuildExecutionRequest* Request)
{
	if (!bJoinIdenticalActions)
	{
		return false;
	}

	// The key is a hash of the action, which names the function, its version, the constants and the
	// hashes of the inputs. Two requests with the same key ask for the same work.
	const FIoHash ActionKey = Request->State.BuildAction.GetKey().Hash;

	FScopeLock Lock(&JoinLock);

	FRemoteBuildExecutionRequest*& Primary = JoinedActions.FindOrAdd(ActionKey);
	if (Primary == nullptr)
	{
		Primary = Request;
		Request->bJoinPrimary = true;
		return false;
	}

	// A request that was cancelled already does not join, because its Cancel may have looked for it
	// on a list before this point. It goes on alone, and its first stage ends it. A Cancel that sets
	// the flag after this check waits for the lock, and then finds the request on the list.
	if (Request->bCancelPending.load(std::memory_order_relaxed))
	{
		return false;
	}

	Request->LastStage.store((uint8)DDCRemoteExecTrace::EStage::ResultWait, std::memory_order_relaxed);
	Request->JoinPrimary = Primary;
	Primary->JoinFollowers.Add(Request);

	const uint64 NewJoined = Stats.TotalJoinedBuilds.fetch_add(1, std::memory_order_relaxed) + 1;
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalJoined"), int64(NewJoined));
	UE_TRACE_LOG(DDCRemoteExec, ActionJoined, DDCRemoteExecChannel)
		<< ActionJoined.RequestId(Request->RequestId)
		<< ActionJoined.PrimaryRequestId(Primary->RequestId);
	UE_LOGF(LogDerivedDataBuildRemoteExecutor, Verbose, "Request %u joins request %u for action %ls",
		Request->RequestId, Primary->RequestId, *WriteToString<48>(Request->State.BuildAction.GetKey()));

	// The primary can end the request as soon as the lock is released.
	return true;
}

TArray<FRemoteBuildExecutionRequest*> FRemoteBuildWorkerExecutor::EndJoin(FRemoteBuildExecutionRequest* Request)
{
	TArray<FRemoteBuildExecutionRequest*> Followers;

	FScopeLock Lock(&JoinLock);
	if (!Request->bJoinPrimary)
	{
		return Followers;
	}

	Request->bJoinPrimary = false;
	JoinedActions.Remove(Request->State.BuildAction.GetKey().Hash);

	Followers = MoveTemp(Request->JoinFollowers);
	Request->JoinFollowers.Reset();
	for (FRemoteBuildExecutionRequest* Follower : Followers)
	{
		Follower->JoinPrimary = nullptr;
	}
	return Followers;
}

FRemoteBuildExecutionRequest* FRemoteBuildWorkerExecutor::HandOffJoin(FRemoteBuildExecutionRequest* Request)
{
	FScopeLock Lock(&JoinLock);
	if (!Request->bJoinPrimary)
	{
		return nullptr;
	}

	Request->bJoinPrimary = false;

	const FIoHash ActionKey = Request->State.BuildAction.GetKey().Hash;
	if (Request->JoinFollowers.IsEmpty())
	{
		JoinedActions.Remove(ActionKey);
		return nullptr;
	}

	FRemoteBuildExecutionRequest* Heir = Request->JoinFollowers[0];
	Request->JoinFollowers.RemoveAt(0);

	Heir->JoinPrimary = nullptr;
	Heir->bJoinPrimary = true;
	Heir->JoinFollowers = MoveTemp(Request->JoinFollowers);
	Request->JoinFollowers.Reset();
	for (FRemoteBuildExecutionRequest* Follower : Heir->JoinFollowers)
	{
		Follower->JoinPrimary = Heir;
	}

	JoinedActions.Add(ActionKey, Heir);
	return Heir;
}

bool FRemoteBuildWorkerExecutor::LeaveJoin(FRemoteBuildExecutionRequest* Request)
{
	FScopeLock Lock(&JoinLock);
	if (Request->JoinPrimary == nullptr)
	{
		return false;
	}

	Request->JoinPrimary->JoinFollowers.RemoveSingle(Request);
	Request->JoinPrimary = nullptr;
	return true;
}

// One iteration of the queue-mode polling thread body.
//
// Order of operations:
//   1) Cancellation sweep: any in-flight request whose Cancel() has been called gets removed
//      from the map and delivered a cancel callback. We do this BEFORE the completion poll
//      so a request that was cancelled mid-flight doesn't race with a fetched result. If other
//      requests joined the cancelled one, its action is left running and one of them takes it over.
//   1b) Timeout sweep: any request that has been in-flight longer than QueueRequestTimeoutSeconds
//      is failed with DeliverError. This is the safety net for server-side failures that never
//      report an LSN on /completed (worker crashes, build errors), which would otherwise hang
//      forever and keep the queue alive past its idle expiry.
//   1c) Ask the server to cancel the actions of the requests that the two sweeps ended, so that it
//      does not go on running work that nobody collects, and record them as abandoned.
//   2) Poll /completed for the queue. When the queue is gone (410, or 404 from an older server),
//      attempt to recreate the queue and fail all currently in-flight requests (MVP: no automatic
//      resubmit). On transport failure, skip this tick and try again next time. While there is no
//      queue because it could not be created, try to create it instead, at growing intervals.
//   3) For each completed LSN, atomically remove the request from the map, fetch the result
//      package, and invoke OnQueueResultReceived. Then fetch and drop the listed results of
//      abandoned actions, because a result stays listed until it is fetched.
void FRemoteBuildWorkerExecutor::TickQueueMode()
{
	check(QueueClient.IsValid());

	// LSNs of the requests that the two sweeps end. Their actions are still on the server.
	TArray<int32> LsnsToAbandon;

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
			if (FRemoteBuildExecutionRequest* Heir = HandOffJoin(Entry.Value))
			{
				// Other requests joined this one. Its action stays on the server for them, and the first
				// of them takes its place: the result, the deadline and a later cancellation are now its.
				// It is in no stage of its own, so nothing else touches it before it is registered.
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Verbose,
					"Request %u takes over the action in flight (lsn=%d) of cancelled request %u",
					Heir->RequestId, Entry.Key, Entry.Value->RequestId);
				Heir->QueueLsn = Entry.Key;
				Heir->SubmissionCycles = Entry.Value->SubmissionCycles;
				ReplaceInFlight(Entry.Key, Heir);
			}
			else
			{
				LsnsToAbandon.Add(Entry.Key);
			}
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
					LsnsToAbandon.Add(It.Key());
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

	// 1c) Tell the server to stop the actions of the requests that the sweeps ended, and those of
	//     earlier ticks that it has not answered for. This comes after their owners were told.
	if (!LsnsToAbandon.IsEmpty() || bAbandonedCancelsPending)
	{
		AbandonActions(LsnsToAbandon);
	}

	// 2) Poll for completed LSNs. Without a queue, because the last attempt to create one failed,
	//    there is nothing to poll until another attempt succeeds.
	if (bAwaitingQueue && !TryCreateQueue())
	{
		return;
	}

	TArray<int32> CompletedLsns;
	// Copied before the poll, because a poll that finds the queue expired forgets the token.
	uint8 TokenPrefix[8];
	QueueClient->CopyQueueTokenPrefix(TokenPrefix);
	int32 PollHttpStatus = 0;
	const uint64 PollStartCycles = FPlatformTime::Cycles64();
	const FZenQueueClient::EPollResult PollResult = QueueClient->PollCompleted(CompletedLsns, PollHttpStatus);
	const uint64 PollDurationCycles = FPlatformTime::Cycles64() - PollStartCycles;
	const uint64 NewPolls = Stats.TotalCompletedPolls.fetch_add(1, std::memory_order_relaxed) + 1;
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalCompletedPolls"), int64(NewPolls));
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::LastBatchSize"), int64(CompletedLsns.Num()));
	TRACE_FLOAT_VALUE(TEXT("DDCRemoteExec::LastPollLatencyMs"), float(FPlatformTime::ToMilliseconds64(PollDurationCycles)));

	// Emit QueuePollCompleted regardless of result. HttpStatus is the status that the server
	// answered: 200 for "ok", 410 for "queue expired" (404 from an older server), and anything
	// else for a failed poll. It is 0 when the server gave no answer, and when there was no
	// token to poll with, which the QueueExpired event that follows tells apart. The token
	// prefix lets analysts visually group polls of the same queue across queue-expiry recreations.
	UE_TRACE_LOG(DDCRemoteExec, QueuePollCompleted, DDCRemoteExecChannel)
		<< QueuePollCompleted.TokenPrefix(TokenPrefix, 8)
		<< QueuePollCompleted.CompletedCount(uint32(CompletedLsns.Num()))
		<< QueuePollCompleted.HttpStatus(PollHttpStatus)
		<< QueuePollCompleted.DurationCycles(PollDurationCycles);

	if (PollResult == FZenQueueClient::EPollResult::QueueExpired)
	{
		RecreateQueue(/*bClosed=*/false);
		return;
	}

	if (PollResult == FZenQueueClient::EPollResult::TransportFailure)
	{
		// Transient. Skip this tick; next sleep + retry.
		return;
	}

	// 3a) Find the listed results of actions that were abandoned. They are fetched after the results
	//     that requests wait for. A result that is not listed after a fetch of it failed was dropped
	//     by the server before the fetch failed, so there is nothing left to fetch. One that is still
	//     listed is fetched again once its wait is over.
	TArray<int32> LsnsToDiscard;
	if (!AbandonedLsns.IsEmpty())
	{
		const TSet<int32> Listed(CompletedLsns);
		const double NowSeconds = FPlatformTime::Seconds();
		for (auto It = AbandonedLsns.CreateIterator(); It; ++It)
		{
			if (Listed.Contains(It.Key()))
			{
				if (It.Value().NextFetchSeconds <= NowSeconds)
				{
					LsnsToDiscard.Add(It.Key());
				}
			}
			else if (It.Value().bFetchUnconfirmed)
			{
				It.RemoveCurrent();
			}
		}
		LsnsToDiscard.Sort();
	}

	if (CompletedLsns.IsEmpty())
	{
		// 4) Replace a queue that refused a submission. See the end of this function.
		if (QueueClient->InvalidateClosedQueue())
		{
			RecreateQueue(/*bClosed=*/true);
		}
		return;
	}

	// 3) Drain completed LSNs.
	int32 LastDepth = -1;
	{
		FScopeLock Lock(&InFlightLock);
		CompletedLsns.RemoveAll([this](int32 Lsn) { return !InFlightByLsn.Contains(Lsn); });
	}
	TArray<FZenQueueClient::FResult> Batch;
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
			int32 BatchHttpStatus = 0;
			bBatchFailed = !QueueClient->FetchResults(MakeArrayView(CompletedLsns.GetData() + Index, Count), Batch, BatchHttpStatus);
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
				for (FZenQueueClient::FResult& Failed : Batch)
				{
					Failed.HttpStatus = BatchHttpStatus;
				}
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
		int32 ResultHttpStatus = 0;
		if (Batch.IsValidIndex(Index - BatchStart))
		{
			ResultPackage = MoveTemp(Batch[Index - BatchStart].Package);
			ResultHttpStatus = Batch[Index - BatchStart].HttpStatus;
			if (!ResultPackage)
			{
				Request->OnQueueResultFailed(ResultHttpStatus, bBatchFailed
					? TEXT("queue FetchResults failed after completion")
					: TEXT("queue batch result missing or invalid after completion"));
				if (bBatchFailed)
				{
					// The server may not have dropped the result before the fetch failed, and it lists a result
					// until it is fetched. The next poll tells, and a result that is still listed is fetched and
					// dropped like that of an abandoned action.
					AbandonedLsns.FindOrAdd(Lsn).bFetchUnconfirmed = true;
				}
				continue;
			}
		}
		else if (!QueueClient->FetchResult(Lsn, ResultPackage, ResultHttpStatus))
		{
			Request->OnQueueResultFailed(ResultHttpStatus, TEXT("queue FetchResult failed after completion"));
			// As for a batch that failed.
			AbandonedLsns.FindOrAdd(Lsn).bFetchUnconfirmed = true;
			continue;
		}

		const uint64 NewLsnsCompleted = Stats.TotalLsnsCompleted.fetch_add(1, std::memory_order_relaxed) + 1;
		TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalLsnsCompleted"), int64(NewLsnsCompleted));
		Stats.TotalPackagesDownloaded.AddBlob(ResultPackage.GetObject().GetSize());
		Request->OnQueueResultReceived(MoveTemp(ResultPackage), ResultHttpStatus);
	}

	// Emit a single QueueDepth value at the end of the drain - cheaper than emitting once
	// per LSN, and the per-event QueuePollCompleted already carries the batch size.
	if (LastDepth >= 0)
	{
		TRACE_INT_VALUE(TEXT("DDCRemoteExec::QueueDepth"), LastDepth);
	}

	// 3b) Fetch the results of abandoned actions, which is what makes the server stop listing them.
	if (!LsnsToDiscard.IsEmpty())
	{
		DiscardAbandonedResults(LsnsToDiscard);
	}

	// 4) Replace a queue that refused a submission: it was cancelled or is draining, and takes no
	//    more work for as long as it exists. This comes after the results that it had ready were
	//    delivered, and fails the requests that are still in flight on it.
	if (QueueClient->InvalidateClosedQueue())
	{
		RecreateQueue(/*bClosed=*/true);
	}
}

// Fails every in-flight request and creates a queue in place of one whose token has been forgotten,
// because it expired or, with bClosed, because it refused a submission. Called by the polling thread.
void FRemoteBuildWorkerExecutor::RecreateQueue(bool bClosed)
{
	if (!bClosed)
	{
		const uint64 NewExpiries = Stats.TotalQueueExpiries.fetch_add(1, std::memory_order_relaxed) + 1;
		TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalQueueExpiries"), int64(NewExpiries));
	}

	// Fail all currently in-flight requests. MVP: no automatic resubmission.
	TArray<FRemoteBuildExecutionRequest*> ToFail;
	{
		FScopeLock Lock(&InFlightLock);
		InFlightByLsn.GenerateValueArray(ToFail);
		InFlightByLsn.Empty();
	}
	TRACE_INT_VALUE(TEXT("DDCRemoteExec::QueueDepth"), 0);

	if (bClosed)
	{
		// Somebody other than this executor cancelled or drained the queue.
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"Zen queue no longer takes work; failing %d in-flight request(s) and replacing queue", ToFail.Num());
	}
	else if (ToFail.IsEmpty())
	{
		// Expected of a queue that had no work for 15 minutes, and nothing is lost.
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Log, "Zen queue expired while idle; recreating queue");
	}
	else
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"Zen queue expired; failing %d in-flight request(s) and recreating queue", ToFail.Num());
	}

	UE_TRACE_LOG(DDCRemoteExec, QueueExpired, DDCRemoteExecChannel)
		<< QueueExpired.InFlightCount(uint32(ToFail.Num()));

	for (FRemoteBuildExecutionRequest* Request : ToFail)
	{
		Request->DeliverError(bClosed
			? TEXT("Zen queue stopped taking work before result was delivered")
			: TEXT("Zen queue expired before result was delivered"));
	}

	// The abandoned actions went with the queue, and a server that restarted numbers its actions from the start.
	AbandonedLsns.Empty();
	bAbandonedCancelsPending = false;

	// A queue that is gone may mean a server that restarted, and such a server has lost its workers.
	// Checking for each of them again costs one request, and saves a submission that would be refused.
	ResetWorkerUploads();

	// Best-effort recreate so subsequent submissions can proceed. If this fails, later ticks
	// try again; meanwhile Build turns new work away.
	TryCreateQueue();
}

bool FRemoteBuildWorkerExecutor::TryCreateQueue()
{
	if (bQueueRefused)
	{
		return false;
	}
	const double NowSeconds = FPlatformTime::Seconds();
	if (bAwaitingQueue && NowSeconds < NextQueueCreateSeconds)
	{
		return false;
	}

	// Only the first failure in a row is reported at Warning.
	const FZenQueueClient::ECreateResult Result = QueueClient->EnsureQueue(/*bForce=*/true, /*bQuiet=*/bAwaitingQueue);
	if (Result == FZenQueueClient::ECreateResult::Created)
	{
		const uint64 NewCreates = Stats.TotalQueueCreates.fetch_add(1, std::memory_order_relaxed) + 1;
		TRACE_INT_VALUE(TEXT("DDCRemoteExec::TotalQueueCreates"), int64(NewCreates));
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Display,
			"DDC remote build executor using compute queue (token=%ls)",
			*QueueClient->GetQueueTokenForLogging());
		bAwaitingQueue = false;
		QueueCreateRetrySeconds = 2.0;
		return true;
	}

	if (Result == FZenQueueClient::ECreateResult::Refused)
	{
		bQueueRefused = true;
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"DDC remote build executor: the Zen server refused to create a compute queue; remote execution is disabled for the rest of this session");
	}
	else if (!bAwaitingQueue)
	{
		UE_LOGF(LogDerivedDataBuildRemoteExecutor, Warning,
			"DDC remote build executor: could not create a compute queue on the Zen server; "
			"it will be tried again, and no build runs remotely until it succeeds");
	}
	bAwaitingQueue = true;
	NextQueueCreateSeconds = NowSeconds + QueueCreateRetrySeconds;
	QueueCreateRetrySeconds = FMath::Min(QueueCreateRetrySeconds * 2.0, MaxQueueCreateRetrySeconds);
	return false;
}

void FRemoteBuildWorkerExecutor::AbandonActions(TConstArrayView<int32> Lsns)
{
	// Recorded before the server is asked, so that the results of these actions are fetched and dropped
	// whatever the server answers, and whether it answers at all.
	for (const int32 Lsn : Lsns)
	{
		AbandonedLsns.FindOrAdd(Lsn).bCancelPending = true;
	}

	TArray<int32, TInlineAllocator<16>> Pending;
	for (const TPair<int32, FAbandonedAction>& Pair : AbandonedLsns)
	{
		if (Pair.Value.bCancelPending)
		{
			Pending.Add(Pair.Key);
		}
	}
	Pending.Sort();

	uint64 Cancelled = 0;
	int32 Answered = 0;
	for (const int32 Lsn : Pending)
	{
		// On shutdown the queue is cancelled as a whole.
		if (!bProcessingThreadRunning)
		{
			break;
		}
		const int32 HttpStatus = QueueClient->CancelAction(Lsn);
		if (HttpStatus == 0 || HttpStatus == 410)
		{
			// No answer, or no queue any more, and the same holds for the actions that remain. Without an answer
			// they are asked about again on the next tick. Without a queue, RecreateQueue forgets them.
			break;
		}
		++Answered;
		AbandonedLsns.FindChecked(Lsn).bCancelPending = false;
		if (HttpStatus == 204 || HttpStatus == 202)
		{
			// The result is listed once the action ends, cancelled or not, and stays listed until it is fetched.
			++Cancelled;
		}
		else if (HttpStatus == 404)
		{
			// The server has no action with this LSN that it can cancel. Either the action has ended, and its result
			// is listed or is about to be, or the server has neither the action nor a result. Asking for the result
			// tells these apart, where the next poll would not: it can come before the server lists the result.
			const int32 ResultStatus = QueueClient->DiscardResult(Lsn);
			if (ResultStatus == 200 || ResultStatus == 202 || ResultStatus == 404)
			{
				OnAbandonedResultFetched(Lsn, ResultStatus);
			}
			else
			{
				// No answer that tells them apart. Asked again on the next tick, from the cancel on.
				AbandonedLsns.FindChecked(Lsn).bCancelPending = true;
				--Answered;
				break;
			}
		}
		// After any other answer the action runs on, and its result is listed once it ends.
	}
	bAbandonedCancelsPending = Answered < Pending.Num();
	if (Cancelled > 0)
	{
		Stats.TotalActionCancels.fetch_add(Cancelled, std::memory_order_relaxed);
	}
}

void FRemoteBuildWorkerExecutor::OnAbandonedResultFetched(int32 Lsn, int32 HttpStatus)
{
	if (HttpStatus == 200)
	{
		// The server had the result and has dropped it.
		AbandonedLsns.Remove(Lsn);
		Stats.TotalResultsDiscarded.fetch_add(1, std::memory_order_relaxed);
	}
	else if (HttpStatus == 404)
	{
		// The server has no result and no action for this LSN, so there is nothing to wait for.
		AbandonedLsns.Remove(Lsn);
	}
	else if (HttpStatus == 202)
	{
		// The action has not ended, or has ended and its result is not listed yet. A later poll lists it.
		if (FAbandonedAction* Action = AbandonedLsns.Find(Lsn))
		{
			Action->bFetchUnconfirmed = false;
		}
	}
	else if (HttpStatus != 410)
	{
		// The fetch failed, and the server may have dropped the result before it did. The next poll that the server
		// answers tells. If the result is still listed it is fetched again after a wait that doubles with each
		// failure, for as long as it stays listed. After a 410 there is no queue, and RecreateQueue forgets the LSN.
		if (FAbandonedAction* Action = AbandonedLsns.Find(Lsn))
		{
			Action->bFetchUnconfirmed = true;
			if (Action->FailedFetches < MAX_uint8)
			{
				++Action->FailedFetches;
			}
			const double WaitSeconds = FMath::Min(
				DiscardRetrySeconds * double(uint64(1) << FMath::Min<uint32>(Action->FailedFetches - 1, 16u)), MaxDiscardRetrySeconds);
			Action->NextFetchSeconds = FPlatformTime::Seconds() + WaitSeconds;
			if (Action->FailedFetches == DiscardFetchesLogged)
			{
				UE_LOGF(LogDerivedDataBuildRemoteExecutor, Log,
					"The result of abandoned action lsn=%d could not be fetched %d times (last HTTP %d); "
					"it is fetched again every %.0f s at most, for as long as the server lists it",
					Lsn, int32(DiscardFetchesLogged), HttpStatus, MaxDiscardRetrySeconds);
			}
		}
	}
}

void FRemoteBuildWorkerExecutor::DiscardAbandonedResults(TConstArrayView<int32> AllLsns)
{
	// A result whose fetch failed before is fetched on its own, after the others. If it is the result that the
	// server cannot deliver, it would otherwise fail the fetch of every result that shares its batch, each time.
	TArray<int32, TInlineAllocator<64>> Lsns;
	TArray<int32, TInlineAllocator<64>> Retries;
	for (const int32 Lsn : AllLsns)
	{
		const FAbandonedAction* Action = AbandonedLsns.Find(Lsn);
		if (Action && Action->FailedFetches > 0)
		{
			Retries.Add(Lsn);
		}
		else
		{
			Lsns.Add(Lsn);
		}
	}
	const int32 NumBatched = Lsns.Num();
	Lsns.Append(Retries);

	int32 Index = 0;
	while (Index < Lsns.Num() && bProcessingThreadRunning)
	{
		const int32 Count = FMath::Min(64, NumBatched - Index);
		int32 Handled = 1;
		int32 HttpStatus = 0;
		if (Count > 1 && QueueClient->SupportsBatchResults())
		{
			TArray<FZenQueueClient::FResult> Results;
			if (QueueClient->FetchResults(MakeArrayView(Lsns.GetData() + Index, Count), Results, HttpStatus))
			{
				// The server answers for a prefix of the batch, with a status for each result.
				Handled = Results.Num();
				for (int32 Done = 0; Done < Handled; ++Done)
				{
					OnAbandonedResultFetched(Lsns[Index + Done], Results[Done].HttpStatus);
				}
			}
			else
			{
				// The server may have dropped all of these results, some of them or none before the fetch failed.
				// None of them is taken as dropped: the next poll tells which the server still lists. The status
				// is that of the request as a whole and says nothing about any one result, except that a 410
				// means that the queue is gone.
				Handled = Count;
				const int32 FailedStatus = HttpStatus == 410 ? 410 : 0;
				for (int32 Done = 0; Done < Handled; ++Done)
				{
					OnAbandonedResultFetched(Lsns[Index + Done], FailedStatus);
				}
			}
		}
		else
		{
			HttpStatus = QueueClient->DiscardResult(Lsns[Index]);
			OnAbandonedResultFetched(Lsns[Index], HttpStatus);
		}
		if (HttpStatus == 0 || HttpStatus == 410)
		{
			// No answer, or no queue any more. What remains is tried when a later poll lists it,
			// or forgotten when the queue is recreated.
			break;
		}
		Index += Handled;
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
