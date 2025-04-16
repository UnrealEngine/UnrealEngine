// Copyright Epic Games, Inc. All Rights Reserved.

#include "OnDemandHttpThread.h"

#if UE_ENABLE_REQUEST_THREAD

#include "Async/UniqueLock.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/RunnableThread.h"
#include "IO/IoStoreOnDemand.h"
#include "IasHostGroup.h"
#include "Logging/StructuredLog.h"
#include "Misc/CommandLine.h"
#include "Misc/Fork.h"
#include "OnDemandHttpClient.h"
#include "OnDemandIoStore.h"
#include "Statistics.h"

#ifndef UE_IOSTORE_ONDEMAND_NO_HTTP_THREAD
#define UE_IOSTORE_ONDEMAND_NO_HTTP_THREAD 0
#endif

// TODO - Maybe do LexToString/LexFromString (dupe code in UnrealEngine.cpp ThreadPriorityToString)
static const TCHAR* LexToString(EThreadPriority Priority)
{
	switch (Priority)
	{
		case EThreadPriority::TPri_Normal:
			return TEXT("TPri_Normal");
		case EThreadPriority::TPri_AboveNormal:
			return TEXT("TPri_AboveNormal");
		case EThreadPriority::TPri_BelowNormal:
			return TEXT("TPri_BelowNormal");
		case EThreadPriority::TPri_Highest:
			return TEXT("TPri_Highest");
		case EThreadPriority::TPri_Lowest:
			return TEXT("TPri_Lowest");
		case EThreadPriority::TPri_SlightlyBelowNormal:
			return TEXT("TPri_SlightlyBelowNormal");
		case EThreadPriority::TPri_TimeCritical:
			return TEXT("TPri_TimeCritical");
		case EThreadPriority::TPri_Num:
		default:
			return TEXT("TPri_Undefined");
			break;
	};
}

namespace UE::IoStore
{

////////////////////////////////////////
// START EXTERN CVARS
////////////////////////////////////////

extern int32 GIasHttpHealthCheckWaitTime;
extern int32 GOnDemandBackendThreadPriorityIndex;
extern int32 GIasHttpTimeOutMs;
extern int32 GIasHttpConnectionCount;
extern int32 GIasHttpRecvBufKiB;
extern int32 GIasHttpRetryCount;
extern int32 GIasHttpFailTimeOutMs;
extern bool GIasHttpAllowChunkedXfer;
extern int32 GIasHttpConcurrentRequests;
extern int32 GIasHttpRateLimitKiBPerSecond;
extern int32 GIasHttpPollTimeoutMs;

const int32 GREPLACEOnDemandBackendThreadPriorities[5] =
{
	EThreadPriority::TPri_Lowest,
	EThreadPriority::TPri_BelowNormal,
	EThreadPriority::TPri_SlightlyBelowNormal,
	EThreadPriority::TPri_Normal,
	EThreadPriority::TPri_AboveNormal
};

////////////////////////////////////////
// END EXTERN CVARS
////////////////////////////////////////

struct FHttpRequest
{
	FHttpRequest() = default;
	FHttpRequest(FOnDemandChunkInfo&& InChunkInfo)
		: ChunkInfo(MoveTemp(InChunkInfo))
	{

	}

	~FHttpRequest() = default;

	void OnRequestCompleted(uint32 StatusCode, FStringView ErrorReason, FIoBuffer&& Data)
	{
		CompletionCallback(StatusCode, ErrorReason, MoveTemp(Data));
	}

	FIASHostGroup HostGroup()
	{
		return ChunkInfo.HostGroup();
	}

	void GetUrl(FAnsiStringBuilderBase& Url) const
	{
		ChunkInfo.GetUrl(Url);
	}

	FHttpRequest* NextRequest = nullptr;
	FOnDemandHttpThread::FCompletionCallback CompletionCallback;
	FOnDemandChunkInfo ChunkInfo;
	FIoOffsetAndLength ChunkRange;
	bool bCancelled = false;
	int32 Priority = 0;
};

FOnDemandHttpThread* FOnDemandHttpThread::SingletonInstance = nullptr;

FOnDemandHttpThread::FOnDemandHttpThread()
{
	LLM_SCOPE_BYTAG(Ias);

	checkf(SingletonInstance == nullptr, TEXT("Attempting to create multiple instances of FOnDemandHttpThread"));
	SingletonInstance = this;

#if UE_IOSTORE_ONDEMAND_NO_HTTP_THREAD
	ensure(TryCreateHttpClient());
#else
	const int32 ThreadPriorityIndex			= FMath::Clamp(GOnDemandBackendThreadPriorityIndex, 0, (int32)UE_ARRAY_COUNT(GREPLACEOnDemandBackendThreadPriorities) - 1);
	EThreadPriority DesiredThreadPriority	= (EThreadPriority)GREPLACEOnDemandBackendThreadPriorities[ThreadPriorityIndex];
	ThreadPriority							= DesiredThreadPriority;
	const uint32 StackSize					= 0; // Use default stack size
	const uint64 ThreadAffinityMask			= FGenericPlatformAffinity::GetNoAffinityMask();
	const EThreadCreateFlags CreateFlags	= EThreadCreateFlags::None;
	const bool bAllowPreFork				= FParse::Param(FCommandLine::IsInitialized() ? FCommandLine::Get() : TEXT(""), TEXT("-Ias.EnableHttpThreadPreFork"));

	Thread.Reset(FForkProcessHelper::CreateForkableThread(this, TEXT("IoStoreOnDemand.Http"), StackSize, ThreadPriority, ThreadAffinityMask, CreateFlags, bAllowPreFork));
#endif
}

FOnDemandHttpThread::~FOnDemandHttpThread()
{
	checkf(SingletonInstance == this, TEXT("SingletonInstance was reassigned"));
	SingletonInstance = nullptr;

	Thread.Reset();

	// TODO: Not 100% sure this is still needed?
	DrainHttpRequests();
}

FOnDemandHttpThread& FOnDemandHttpThread::Get()
{
	check(SingletonInstance != nullptr);
	return *SingletonInstance;
}

FOnDemandHttpThread::FRequestHandle FOnDemandHttpThread::IssueRequest(const FOnDemandChunkInfo& ChunkInfo, const FIoOffsetAndLength& ReadRange, int32 Priority, FCompletionCallback&& CompletionCallback)
{
	return IssueRequest(FOnDemandChunkInfo(ChunkInfo), ReadRange, Priority, MoveTemp(CompletionCallback));
}

FOnDemandHttpThread::FRequestHandle FOnDemandHttpThread::IssueRequest(FOnDemandChunkInfo&& ChunkInfo, const FIoOffsetAndLength& ReadRange, int32 Priority, FCompletionCallback&& CompletionCallback)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandHttpThread::IssueRequest);

	FHttpRequest* Request = AllocateRequest(MoveTemp(ChunkInfo));

	Request->ChunkRange = ReadRange;
	Request->CompletionCallback = MoveTemp(CompletionCallback);
	Request->Priority = Priority;

	FOnDemandIoBackendStats::Get()->OnHttpEnqueue();

	HttpRequests.EnqueueByPriority(Request);
#if UE_IOSTORE_ONDEMAND_NO_HTTP_THREAD 
	// When threading is disabled the completion callback has already been triggered and the handle is destroyed before returned to the caller.
	Tick();
#else
	TickThreadEvent->Trigger();
#endif
	return Request;
}

void FOnDemandHttpThread::ReprioritizeRequest(FRequestHandle Request, int32 NewPriority)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandHttpThread::ReprioritizeRequest);
	if (Request != 0)
	{
		HttpRequests.Reprioritize(static_cast<FHttpRequest*>(Request), NewPriority);
	}
}

void FOnDemandHttpThread::CancelRequest(FRequestHandle Request)
{
	if (Request != 0)
	{
		static_cast<FHttpRequest*>(Request)->bCancelled = true;
	}
}

bool FOnDemandHttpThread::Init()
{
	LLM_SCOPE_BYTAG(Ias);
	if (!TryCreateHttpClient())
	{
		return false;
	}

	return true;
}

uint32 FOnDemandHttpThread::Run()
{
	LLM_SCOPE_BYTAG(Ias);

	check(HttpClient.IsValid());

	while (!bStopRequested)
	{
		UpdateThreadPriorityIfNeeded();

		if(!bStopRequested)
		{
			Tick();
			TickThreadEvent->Wait(FHostGroupManager::Get().GetNumDisconnctedHosts() > 0 ? GIasHttpHealthCheckWaitTime : MAX_uint32);
		}
	}

	return 0;
}

void FOnDemandHttpThread::Stop()
{
	bStopRequested = true;
	TickThreadEvent->Trigger();
}

void FOnDemandHttpThread::Exit()
{
	HttpClient.Reset();
}

void FOnDemandHttpThread::Tick()
{
	FHostGroupManager::Get().Tick(GIasHttpTimeOutMs, bStopRequested);
	
	// TODO: It would be better to only update connections as they need it, consider doing this on
	// hostgroup connect/disconnect events.
	HttpClient->UpdateConnections();

	TickRequests();

	OnTickIdleDelegate.Broadcast();
}

void FOnDemandHttpThread::TickRequests()
{
	// We can't limit cvars so add a hard coded cap to prevent concurrent requests from getting out of hand.
	const int32 MaxConcurrentRequests = FMath::Min(GIasHttpConcurrentRequests, 32);

	int32 NumConcurrentRequests = 0;
	FHttpRequest* NextHttpRequest = HttpRequests.Dequeue(MaxConcurrentRequests);

	while (NextHttpRequest)
	{
		while (NextHttpRequest)
		{
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandHttpThread::IssueHttpGet);
				FHttpRequest* HttpRequest = NextHttpRequest;
				NextHttpRequest = HttpRequest->NextRequest;
				HttpRequest->NextRequest = nullptr;

				FOnDemandIoBackendStats::Get()->OnHttpDequeue();

				if (HttpRequest->bCancelled)
				{
					HttpRequest->OnRequestCompleted(0, TEXTVIEW("Request cancelled"), FIoBuffer());
					FOnDemandIoBackendStats::Get()->OnHttpCancel();

					DestroyRequest(HttpRequest);
				}
				else if (!HttpRequest->HostGroup().IsConnected() || !bHttpEnabled)
				{
					HttpRequest->OnRequestCompleted(0, TEXTVIEW("Hostgroup is disconnected"), FIoBuffer());

					// Technically this request is being skipped because of a pre-existing error. It is not
					// an error itself and it is not being canceled by higher level code. However we do not
					// currently have a statistic for that and we have to call one of the existing types in
					// order to correctly reduce the pending count.
					FOnDemandIoBackendStats::Get()->OnHttpCancel();

					DestroyRequest(HttpRequest);
				}
				else
				{
					NumConcurrentRequests++;

					TAnsiStringBuilder<128> ChunkUrl;
					HttpRequest->GetUrl(ChunkUrl);

					HttpClient->Get(HttpRequest->HostGroup().GetUnderlyingHostGroup(), ChunkUrl, HttpRequest->ChunkRange,
						[this, HttpRequest, &NumConcurrentRequests]
						(FMultiEndpointHttpClientResponse&& HttpResponse)
						{
							TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandHttpThread::RequestCallback);

							NumConcurrentRequests--;

							if (HttpResponse.RetryCount > 0)
							{
								FOnDemandIoBackendStats::Get()->OnHttpRetry();
							}

							FOnDemandIoBackendStats::Get()->OnHttpCdnCacheReply(HttpResponse.CDNCacheStatus);

							if (HttpResponse.IsOk())
							{
								HttpRequest->HostGroup().OnSuccessfulResponse();

								FOnDemandIoBackendStats::Get()->OnHttpGet(HttpResponse.Body.DataSize(), HttpResponse.DurationMilliseconds);

								HttpRequest->OnRequestCompleted(HttpResponse.StatusCode, HttpResponse.Reason, MoveTemp(HttpResponse.Body));
								DestroyRequest(HttpRequest);
							}
							else
							{
								FOnDemandIoBackendStats::Get()->OnHttpError();

								if (HttpRequest->HostGroup().OnFailedResponse())
								{
									// A disconnect was triggered
									FOnDemandIoBackendStats::Get()->OnHttpDisconnected();
								}

								HttpRequest->OnRequestCompleted(HttpResponse.StatusCode, HttpResponse.Reason, FIoBuffer());
								DestroyRequest(HttpRequest);
							}
						});
				}
			}

			if (NumConcurrentRequests >= MaxConcurrentRequests)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandHttpThread::TickHttpSaturated);
				while (NumConcurrentRequests >= MaxConcurrentRequests) //-V654
				{
					HttpClient->Tick(MAX_uint32, GIasHttpRateLimitKiBPerSecond);
				}
			}

			if (!NextHttpRequest)
			{
				NextHttpRequest = HttpRequests.Dequeue(MaxConcurrentRequests - NumConcurrentRequests);
			}
		}

		{
			// Keep processing pending connections until all requests are completed or a new one is issued
			TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandHttpThread::TickHttp);
			while (HttpClient->Tick(GIasHttpPollTimeoutMs, GIasHttpRateLimitKiBPerSecond))
			{
				if (!NextHttpRequest)
				{
					NextHttpRequest = HttpRequests.Dequeue(MaxConcurrentRequests - NumConcurrentRequests);
				}

				if (NextHttpRequest)
				{
					break;
				}
			}
		}
	}
}

void FOnDemandHttpThread::DrainHttpRequests()
{
	FHttpRequest* Iterator = HttpRequests.Dequeue();
	while (Iterator != nullptr)
	{
		FHttpRequest* Request = Iterator;
		Iterator = Iterator->NextRequest;

		FOnDemandIoBackendStats::Get()->OnHttpDequeue();
		Request->OnRequestCompleted(0, TEXTVIEW("Request cancelled due to shutdown"), FIoBuffer());
		DestroyRequest(Request);
		FOnDemandIoBackendStats::Get()->OnHttpCancel();
	}
}

bool FOnDemandHttpThread::TryCreateHttpClient()
{
	HttpClient = FMultiEndpointHttpClient::Create(FMultiEndpointHttpClientConfig
		{
			.MaxConnectionCount = GIasHttpConnectionCount,
			.ReceiveBufferSize = GIasHttpRecvBufKiB >= 0 ? GIasHttpRecvBufKiB << 10 : -1,
			.MaxRetryCount = GIasHttpRetryCount,
			.TimeoutMs = GIasHttpFailTimeOutMs,
			.Redirects = EHttpRedirects::Disabled,
			.bEnableThreadSafetyChecks = true,
			.bAllowChunkedTransfer = GIasHttpAllowChunkedXfer,
			.LogCategory = &LogIas,
			.LogVerbosity = ELogVerbosity::VeryVerbose
		});

	return HttpClient.IsValid();
}

void FOnDemandHttpThread::UpdateThreadPriorityIfNeeded()
{
	// Read the thread priority from the cvar
	int32 ThreadPriorityIndex = FMath::Clamp(GOnDemandBackendThreadPriorityIndex, 0, (int32)UE_ARRAY_COUNT(GREPLACEOnDemandBackendThreadPriorities) - 1);
	EThreadPriority DesiredThreadPriority = (EThreadPriority)GREPLACEOnDemandBackendThreadPriorities[ThreadPriorityIndex];
	if (DesiredThreadPriority != ThreadPriority)
	{
		UE_LOGFMT(LogIas, Log, "Updated IoStoreOnDemand.Http thread priority to '{Priority}'", LexToString(DesiredThreadPriority));
		
		FPlatformProcess::SetThreadPriority(DesiredThreadPriority);
		ThreadPriority = DesiredThreadPriority;
	}
}

FHttpRequest* FOnDemandHttpThread::AllocateRequest(FOnDemandChunkInfo&& ChunkInfo)
{
	UE::TUniqueLock _(AllocatorMutex);
	return RequestAllocator.Construct(MoveTemp(ChunkInfo));
}

void FOnDemandHttpThread::DestroyRequest(FHttpRequest* Request)
{
	UE::TUniqueLock _(AllocatorMutex);
	RequestAllocator.Destroy(Request);
}

} //namespace UE::IoStore

#endif // UE_ENABLE_REQUEST_THREAD
