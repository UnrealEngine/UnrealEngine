// Copyright Epic Games, Inc. All Rights Reserved.

#include "OnDemandHttpThread.h"

#if UE_ENABLE_REQUEST_THREAD

#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/RunnableThread.h"
#include "IO/IoStoreOnDemand.h"
#include "IasHostGroup.h"
#include "Logging/StructuredLog.h"
#include "OnDemandHttpClient.h"
#include "Statistics.h"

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

extern UE::Tasks::ETaskPriority GetRequestCompletionTaskPriority();

// TODO - Maybe do LexToString/LexFromString (dupe code in UnrealEngine.cpp ThreadPriorityToString)
const int32 GREPLACEOnDemandBackendThreadPriorities[5] =
{
	EThreadPriority::TPri_Lowest,
	EThreadPriority::TPri_BelowNormal,
	EThreadPriority::TPri_SlightlyBelowNormal,
	EThreadPriority::TPri_Normal,
	EThreadPriority::TPri_AboveNormal
};

const TCHAR* LexToString(EThreadPriority Priority)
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

////////////////////////////////////////
// END EXTERN CVARS
////////////////////////////////////////

FOnDemandThread* FOnDemandThread::SingletonInstance = nullptr;

FOnDemandThread::FOnDemandThread()
{
	LLM_SCOPE_BYTAG(Ias);

	checkf(SingletonInstance == nullptr, TEXT("Attempting to create multiple instances of FOnDemandThread"));
	SingletonInstance = this;

	const int32 ThreadPriorityIndex = FMath::Clamp(GOnDemandBackendThreadPriorityIndex, 0, (int32)UE_ARRAY_COUNT(GREPLACEOnDemandBackendThreadPriorities) - 1);
	EThreadPriority DesiredThreadPriority = (EThreadPriority)GREPLACEOnDemandBackendThreadPriorities[ThreadPriorityIndex];
	ThreadPriority = DesiredThreadPriority;

	const uint32 StackSize = 0; // Use default stack size

	Thread.Reset(FRunnableThread::Create(this, TEXT("IoStoreOnDemand.Http"), StackSize, ThreadPriority));
}

FOnDemandThread::~FOnDemandThread()
{
	checkf(SingletonInstance == this, TEXT("SingletonInstance was reassigned"));
	SingletonInstance = nullptr;

	Thread.Reset();

	// TODO: Not 100% sure this is still needed?
	DrainHttpRequests();
}

FOnDemandThread& FOnDemandThread::Get()
{
	check(SingletonInstance != nullptr);
	return *SingletonInstance;
}

void FOnDemandThread::QueueRequest(FChunkRequest* Request)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandThread::QueueRequest);

	FOnDemandIoBackendStats::Get()->OnHttpEnqueue();

	HttpRequests.EnqueueByPriority(Request);
	TickThreadEvent->Trigger();
}

void FOnDemandThread::ReprioritizeRequest(FChunkRequest* Request)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandThread::ReprioritizeRequest);
	HttpRequests.Reprioritize(Request);
}

bool FOnDemandThread::Init()
{
	LLM_SCOPE_BYTAG(Ias);
	if (!TryCreateHttpClient())
	{
		return false;
	}

	return true;
}

uint32 FOnDemandThread::Run()
{
	LLM_SCOPE_BYTAG(Ias);

	check(HttpClient.IsValid());

	while (!bStopRequested)
	{
		UpdateThreadPriorityIfNeeded();

		if(!bStopRequested)
		{
			FHostGroupManager::Get().Tick(GIasHttpTimeOutMs, bStopRequested);
			
			// TODO: It would be better to only update connections as they need it, consider doing this on
			// hostgroup connect/disconnect events.
			HttpClient->UpdateConnections();

			TickRequests();

			OnTickIdleDelegate.Broadcast();

			TickThreadEvent->Wait(FHostGroupManager::Get().GetNumDisconnctedHosts() > 0 ? GIasHttpHealthCheckWaitTime : 1000/*MAX_uint32*/);
		}
	}

	return 0;
}

void FOnDemandThread::Stop()
{
	bStopRequested = true;
	TickThreadEvent->Trigger();
}

void FOnDemandThread::Exit()
{
	HttpClient.Reset();
}

void FOnDemandThread::TickRequests()
{
	// We can't limit cvars so add a hard coded cap to prevent concurrent requests from getting out of hand.
	const int32 MaxConcurrentRequests = FMath::Min(GIasHttpConcurrentRequests, 32);

	int32 NumConcurrentRequests = 0;
	FChunkRequest* NextChunkRequest = HttpRequests.Dequeue();

	while (NextChunkRequest)
	{
		while (NextChunkRequest)
		{
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandThread::IssueHttpGet);
				FChunkRequest* ChunkRequest = NextChunkRequest;
				NextChunkRequest = ChunkRequest->NextRequest;
				ChunkRequest->NextRequest = nullptr;

				FOnDemandIoBackendStats::Get()->OnHttpDequeue();

				if (ChunkRequest->bCancelled)
				{
					ChunkRequest->OnRequestCompleted();
					FOnDemandIoBackendStats::Get()->OnHttpCancel();
				}
				else if (!ChunkRequest->HostGroup.IsConnected() || !bHttpEnabled)
				{
					ChunkRequest->OnRequestCompleted();

					// Technically this request is being skipped because of a pre-existing error. It is not
					// an error itself and it is not being canceled by higher level code. However we do not
					// currently have a statistic for that and we have to call one of the existing types in
					// order to correctly reduce the pending count.
					FOnDemandIoBackendStats::Get()->OnHttpCancel();
				}
				else
				{
					TAnsiStringBuilder<256> Url;
					ChunkRequest->Params.GetUrl(Url);

					NumConcurrentRequests++;

					auto AnsiUrl = StringCast<ANSICHAR>(Url.GetData(), Url.Len());

					HttpClient->Get(ChunkRequest->HostGroup.GetUnderlyingHostGroup(), AnsiUrl, ChunkRequest->Params.ChunkRange,
						[this, &NextChunkRequest, ChunkRequest, &NumConcurrentRequests]
						(FMultiEndpointHttpClientResponse&& HttpResponse)
						{
							TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandThread::RequestCallback);

							NumConcurrentRequests--;

							if (HttpResponse.RetryCount > 0)
							{
								FOnDemandIoBackendStats::Get()->OnHttpRetry();
							}

							FOnDemandIoBackendStats::Get()->OnHttpCdnCacheReply(HttpResponse.CDNCacheStatus);

							if (HttpResponse.IsOk())
							{
								ChunkRequest->HostGroup.OnSuccessfulResponse();

								ChunkRequest->Chunk = MoveTemp(HttpResponse.Body);
								FOnDemandIoBackendStats::Get()->OnHttpGet(ChunkRequest->Chunk.DataSize(), HttpResponse.DurationMilliseconds);

								UE::Tasks::Launch(UE_SOURCE_LOCATION, [ ChunkRequest]()
									{
										ChunkRequest->OnRequestCompleted();
									}, GetRequestCompletionTaskPriority());
							}
							else
							{
								FOnDemandIoBackendStats::Get()->OnHttpError();

								if (ChunkRequest->HostGroup.OnFailedResponse())
								{
									// A disconnect was triggered
									FOnDemandIoBackendStats::Get()->OnHttpDisconnected();
								}

								ChunkRequest->OnRequestCompleted();
							}
						});
				}
			}

			if (NumConcurrentRequests >= MaxConcurrentRequests)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandThread::TickHttpSaturated);
				while (NumConcurrentRequests >= MaxConcurrentRequests) //-V654
				{
					HttpClient->Tick(MAX_uint32, GIasHttpRateLimitKiBPerSecond);
				}
			}

			if (!NextChunkRequest)
			{
				NextChunkRequest = HttpRequests.Dequeue();
			}
		}

		{
			// Keep processing pending connections until all requests are completed or a new one is issued
			TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandThread::TickHttp);
			while (HttpClient->Tick(GIasHttpPollTimeoutMs, GIasHttpRateLimitKiBPerSecond))
			{
				if (!NextChunkRequest)
				{
					NextChunkRequest = HttpRequests.Dequeue();
				}
				if (NextChunkRequest)
				{
					break;
				}
			}
		}
	}
}

void FOnDemandThread::DrainHttpRequests()
{
	FChunkRequest* Iterator = HttpRequests.Dequeue();
	while (Iterator != nullptr)
	{
		FChunkRequest* Request = Iterator;
		Iterator = Iterator->NextRequest;

		FOnDemandIoBackendStats::Get()->OnHttpDequeue();
		Request->OnRequestCompleted();
		FOnDemandIoBackendStats::Get()->OnHttpCancel();
	}
}

bool FOnDemandThread::TryCreateHttpClient()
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

void FOnDemandThread::UpdateThreadPriorityIfNeeded()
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

} //namespace UE::IoStore

#endif // UE_ENABLE_REQUEST_THREAD
