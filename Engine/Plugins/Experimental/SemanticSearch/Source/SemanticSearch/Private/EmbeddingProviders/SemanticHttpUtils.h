// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/ManualResetEvent.h"
#include "Containers/Array.h"
#include "Containers/Queue.h"
#include "Containers/Set.h"
#include "DerivedDataRequest.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "Dom/JsonObject.h"
#include "HttpRetrySystem.h"
#include "HybridSearchIndex.h"
#include "HAL/CriticalSection.h"
#include "ISemanticSearchModule.h"
#include "Misc/ScopeLock.h"
#include "Templates/RefCounting.h"
#include "Interfaces/IEmbeddingProvider.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "SemanticSearchModule.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Settings/SemanticSearchSettings.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include <atomic>

namespace UE::SemanticSearch::Private
{

// Approximation knobs for the caption queue's token budget. Not surfaced through
// USemanticSearchSettings — bump in-place if the upstream provider tier changes.
inline constexpr int64 GCaptionSystemPromptTokenCost = 512;
inline constexpr int64 GCaptionImageTokenCost        = 512;
inline constexpr int64 GCaptionVideoTokenCost        = 512;
inline constexpr int64 GCaptionAudioTokenCost        = 512;
inline constexpr float GCaptionCharsPerToken         = 3.5f;
inline constexpr int64 GCaptionMaxConcurrentTokens   = 15000000;

/**
 * Async-friendly concurrency limiter for HTTP requests.
 *
 * Two independent gates: a concurrent-request count and, optionally, a concurrent
 * in-flight token budget. The token gate is disabled when MaxConcurrentTokens <= 0
 * (the default), so embed-queue callers retain today's request-count-only behavior.
 */
struct FThrottledRequestQueue
{
	struct FQueueEntry
	{
		int64 TokenCost;
		TFunction<void()> Dispatch;
		TFunction<void()> Cancel;
	};

	FCriticalSection Lock;
	TQueue<FQueueEntry> PendingRequests;
	int32 InFlightCount = 0;
	int64 InFlightTokens = 0;
	int32 MaxConcurrent = 8;
	int64 MaxConcurrentTokens = 0;  // 0 = token gate disabled

	bool CanDispatchLocked(int64 TokenCost) const
	{
		if (InFlightCount >= MaxConcurrent) return false;
		if (MaxConcurrentTokens <= 0)       return true;
		if (InFlightCount == 0)             return true;  // never starve a lone oversized request
		return (InFlightTokens + TokenCost) <= MaxConcurrentTokens;
	}

	/** Try to dispatch a request. If at capacity (either gate), queues it for later. */
	inline void Enqueue(int64 TokenCost, TFunction<void()>&& DispatchFn, TFunction<void()>&& CancelFn)
	{
		{
			FScopeLock ScopeLock(&Lock);
			if (!CanDispatchLocked(TokenCost))
			{
				PendingRequests.Enqueue(FQueueEntry{ TokenCost, MoveTemp(DispatchFn), MoveTemp(CancelFn) });
				return;
			}
			++InFlightCount;
			InFlightTokens += TokenCost;
		}
		// Cancellation or an immediate failure can release the slot synchronously.
		DispatchFn();
	}

	/**
	 * Called when a request completes. Returns the slot + token cost to the pool and dispatches
	 * as many queued requests as the freed capacity allows (one slot may unblock several small
	 * token-gated requests).
	 */
	inline void OnRequestComplete(int64 TokenCost = 0)
	{
		TArray<TFunction<void()>> ToDispatch;
		{
			FScopeLock ScopeLock(&Lock);
			--InFlightCount;
			InFlightTokens -= TokenCost;

			FQueueEntry Head;
			while (PendingRequests.Peek(Head) && CanDispatchLocked(Head.TokenCost))
			{
				PendingRequests.Dequeue(Head);
				++InFlightCount;
				InFlightTokens += Head.TokenCost;
				ToDispatch.Add(MoveTemp(Head.Dispatch));
			}
		}
		for (TFunction<void()>& Fn : ToDispatch)
		{
			Fn();
		}
	}

	/** Complete pending requests as canceled without consuming a queue slot. */
	inline void CancelPending()
	{
		TArray<TFunction<void()>> ToCancel;
		{
			FScopeLock ScopeLock(&Lock);
			FQueueEntry Entry;
			while (PendingRequests.Dequeue(Entry))
			{
				ToCancel.Add(MoveTemp(Entry.Cancel));
			}
		}
		for (TFunction<void()>& Cancel : ToCancel)
		{
			Cancel();
		}
	}
};

/**
 * Cheap approximation of the token cost of a caption request. Used by the caption queue's
 * token gate. Image/video/audio media are charged a fixed per-payload cost (we don't probe
 * duration in v1); text/JSON media is charged by byte count / GCaptionCharsPerToken.
 * Asset path / type / metadata are intentionally not counted — small enough to ignore.
 */
inline int64 EstimateCaptionTokenCost(const FCaptionRequest& Request)
{
	int64 Tokens = GCaptionSystemPromptTokenCost;

	for (const FAssetMedia& Media : Request.AssetMedia)
	{
		if (Media.MimeType.StartsWith(TEXT("image/")))
		{
			Tokens += GCaptionImageTokenCost;
		}
		else if (Media.MimeType.StartsWith(TEXT("video/")))
		{
			Tokens += GCaptionVideoTokenCost;
		}
		else if (Media.MimeType.StartsWith(TEXT("audio/")))
		{
			Tokens += GCaptionAudioTokenCost;
		}
		else if (Media.MimeType.StartsWith(TEXT("text/")) || Media.MimeType == TEXT("application/json"))
		{
			Tokens += FMath::CeilToInt(Media.Data.Num() / GCaptionCharsPerToken);
		}
	}

	return Tokens;
}

/**
 * Shared HTTP plumbing for embedding providers: owns the FHttpRetrySystem manager and the
 * two throttled queues (caption + embed), and exposes a CreateRetryRequest() factory that
 * applies the standard retry policy (retry on 429/5xx, POST only).
 *
 * Providers compose this instead of duplicating retry/queue/concurrency wiring.
 */
class FSemanticHttpClient
{
public:
	FSemanticHttpClient(int32 MaxRetries, double RetryTimeoutSeconds, int32 MaxConcurrentCaption, int32 MaxConcurrentEmbed)
		: RetryManager(MakeShared<FHttpRetrySystem::FManager>(
			FHttpRetrySystem::RetryLimitCount(MaxRetries),
			FHttpRetrySystem::RetryTimeoutRelativeSeconds(RetryTimeoutSeconds)))
	{
		CaptionQueue->MaxConcurrent = MaxConcurrentCaption;
		CaptionQueue->MaxConcurrentTokens = GCaptionMaxConcurrentTokens;
		EmbedQueue->MaxConcurrent = MaxConcurrentEmbed;
		// EmbedQueue.MaxConcurrentTokens stays 0 — token gate is caption-only.
	}

	/** Build a client snapshotting retry/concurrency knobs from USemanticSearchSettings. */
	static FSemanticHttpClient CreateFromSettings()
	{
		const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
		const int32 MaxRetries         = Settings ? Settings->MaxRetries                    : 1;
		const float RetryTimeoutSecs   = Settings ? Settings->RetryTimeoutSeconds           : 300.0f;
		const int32 MaxCaptionInFlight = Settings ? Settings->MaxConcurrentCaptionRequests  : 2000;
		const int32 MaxEmbedInFlight   = Settings ? Settings->MaxConcurrentEmbedRequests    : 2000;
		return FSemanticHttpClient(MaxRetries, static_cast<double>(RetryTimeoutSecs), MaxCaptionInFlight, MaxEmbedInFlight);
	}

	/** Create a retry-aware HTTP request (retries on 429/5xx, POST only). */
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> CreateRetryRequest() const
	{
		FHttpRetrySystem::FRetryResponseCodes RetryResponseCodes({429, 500, 502, 503, 504});
		FHttpRetrySystem::FRetryVerbs RetryVerbs;
		RetryVerbs.Add(FName(TEXT("POST")));

		return RetryManager->CreateRequest(
			FHttpRetrySystem::FRetryLimitCountSetting(),
			FHttpRetrySystem::FRetryTimeoutRelativeSecondsSetting(),
			RetryResponseCodes,
			RetryVerbs);
	}

	const TSharedRef<FThrottledRequestQueue, ESPMode::ThreadSafe>& GetCaptionQueue() const
	{
		return CaptionQueue;
	}
	const TSharedRef<FThrottledRequestQueue, ESPMode::ThreadSafe>& GetEmbedQueue() const
	{
		return EmbedQueue;
	}

	/** Clear pending (un-dispatched) requests in both queues. In-flight requests are unaffected. */
	void CancelAllPendingRequests()
	{
		CaptionQueue->CancelPending();
		EmbedQueue->CancelPending();
	}

private:
	TSharedRef<FHttpRetrySystem::FManager> RetryManager;
	TSharedRef<FThrottledRequestQueue, ESPMode::ThreadSafe> CaptionQueue = MakeShared<FThrottledRequestQueue, ESPMode::ThreadSafe>();
	TSharedRef<FThrottledRequestQueue, ESPMode::ThreadSafe> EmbedQueue = MakeShared<FThrottledRequestQueue, ESPMode::ThreadSafe>();
};

/**
 * Tracks every provider request for feature shutdown, including requests without a DDC owner.
 * When an owner is supplied, also forwards its priority and cancellation to HTTP.
 */
class FSemanticHttpRequest : public DerivedData::FRequestBase
{
public:
	FSemanticHttpRequest(
		const TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& InHttpRequest,
		DerivedData::FRequestOwner* InRequestOwner,
		TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> InCanceledBeforeSendFlag,
		uint32 InRevision)
		: FRequestBase()
		, HttpRequest(InHttpRequest)
		, RequestOwner(InRequestOwner ? &static_cast<DerivedData::IRequestOwner&>(*InRequestOwner) : nullptr)
		, CanceledBeforeSendFlag(MoveTemp(InCanceledBeforeSendFlag))
		, Revision(InRevision)
	{
		RequestCompleteDelegate = MoveTemp(HttpRequest->OnProcessRequestComplete());
		HttpRequest->OnProcessRequestComplete().BindRaw(this, &FSemanticHttpRequest::OnRequestComplete);
		if (RequestOwner)
		{
			RequestOwner->Begin(this);
		}
	}

	/**
	 * Start the HTTP request. Separated from construction so Begin() can run in the caller's DDC context.
	 * Returns true if HTTP was dispatched, false if the request was canceled before it could be sent
	 * (in which case the caller must release the throttled queue slot).
	 */
	bool Start()
	{
		if (!ISemanticSearchModule::IsEnabled() || Revision != FSemanticSearchModule::GetEnabledStateRevision())
		{
			RequestCancel();
			return false;
		}
		EState Expected = EState::Pending;
		if (!State.compare_exchange_strong(Expected, EState::Starting))
		{
			return false;
		}
		HttpRequest->ProcessRequest();
		// Cancel can race ProcessRequest or run from a synchronous completion. It must
		// not cancel HTTP before ProcessRequest has registered with the retry manager.
		Expected = EState::Starting;
		if (!State.compare_exchange_strong(Expected, EState::Started) && Expected == EState::CancelRequested)
		{
			HttpRequest->CancelRequest();
		}
		return true;
	}

	/** Register before enqueueing so disabling also cancels requests waiting for a slot. */
	void Register()
	{
		{
			FScopeLock ScopeLock(&RequestsLock);
			if (ISemanticSearchModule::IsEnabled() && Revision == FSemanticSearchModule::GetEnabledStateRevision())
			{
				if (State.load(std::memory_order_acquire) != EState::Completed)
				{
					Requests.Add(TRefCountPtr<FSemanticHttpRequest>(this));
				}
				return;
			}
		}
		RequestCancel();
	}

	/** Cancel queued and active requests, including retry backoff, without holding the registry lock. */
	static void CancelAll()
	{
		TArray<TRefCountPtr<FSemanticHttpRequest>> ToCancel;
		{
			FScopeLock ScopeLock(&RequestsLock);
			ToCancel = Requests.Array();
		}
		for (const TRefCountPtr<FSemanticHttpRequest>& Request : ToCancel)
		{
			Request->RequestCancel();
		}
	}

	virtual ~FSemanticHttpRequest()
	{
		HttpRequest->OnProcessRequestComplete().Unbind();
	}

	virtual void SetPriority(DerivedData::EPriority Priority) override
	{
		// Keep the priority lower the then actual tasks to not accidentally starve the ddc
		EHttpRequestPriority HttpPriority = EHttpRequestPriority::Lowest;
		switch (Priority)
		{
			case DerivedData::EPriority::Lowest:
				HttpPriority = EHttpRequestPriority::Lowest;
				break;
			case DerivedData::EPriority::Low:
				HttpPriority = EHttpRequestPriority::Lowest;
				break;
			case DerivedData::EPriority::Normal:
				HttpPriority = EHttpRequestPriority::Low;
				break;
			case DerivedData::EPriority::High:
				HttpPriority = EHttpRequestPriority::Normal;
				break;
			case DerivedData::EPriority::Highest:
				HttpPriority = EHttpRequestPriority::High;
			case DerivedData::EPriority::Blocking:
				HttpPriority = EHttpRequestPriority::Highest;
				break;

			default:
				break;
		}

		HttpRequest->SetPriority(HttpPriority);
	}


	virtual void Cancel() override
	{
		RequestCancel();
		CompletionEvent.Wait();
	}

	/** Non-blocking cancellation for feature transitions and queue cleanup. */
	void RequestCancel()
	{
		EState Expected = State.load(std::memory_order_acquire);
		bool bCancelRequested = false;
		while (!bCancelRequested && (Expected == EState::Pending || Expected == EState::Starting || Expected == EState::Started))
		{
			const EState NewState = Expected == EState::Pending ? EState::Canceled : EState::CancelRequested;
			bCancelRequested = State.compare_exchange_weak(Expected, NewState);
		}

		if (Expected == EState::Pending)
		{
			CanceledBeforeSendFlag->store(true, std::memory_order_release);
			// Unsent requests have no HTTP completion; callers still need one.
			OnRequestComplete(HttpRequest, nullptr, false);
		}
		else if (Expected == EState::Started)
		{
			HttpRequest->CancelRequest();
		}
	}

	virtual void Wait() override
	{
		CompletionEvent.Wait();
	}

private:
	void OnRequestComplete(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bConnected)
	{
		TRefCountPtr<FSemanticHttpRequest> KeepAlive(this);
		if (State.exchange(EState::Completed, std::memory_order_acq_rel) == EState::Completed)
		{
			return;
		}
		{
			FScopeLock ScopeLock(&RequestsLock);
			Requests.Remove(KeepAlive);
		}

		if (RequestOwner)
		{
			RequestOwner->End(this, [this, &Request, &Response, bConnected]()
				{
					RequestOwner->LaunchTask(TEXT("SemanticSearch_RemoteRequestComplete"),
						[InRequestCompleteDelegate = MoveTemp(RequestCompleteDelegate), Request, Response, bConnected]()
						{
							InRequestCompleteDelegate.ExecuteIfBound(Request, Response, bConnected);
						});
				});
		}
		else
		{
			FHttpRequestCompleteDelegate OnComplete = MoveTemp(RequestCompleteDelegate);
			OnComplete.ExecuteIfBound(Request, Response, bConnected);
		}
		CompletionEvent.Notify();
	}

	enum class EState : uint8
	{
		Pending,
		Starting,
		Started,
		CancelRequested,
		Canceled,
		Completed
	};

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> HttpRequest;
	DerivedData::IRequestOwner* RequestOwner;
	FHttpRequestCompleteDelegate RequestCompleteDelegate;
	TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> CanceledBeforeSendFlag;
	std::atomic<EState> State { EState::Pending };
	const uint32 Revision;
	FManualResetEvent CompletionEvent;
	inline static FCriticalSection RequestsLock;
	inline static TSet<TRefCountPtr<FSemanticHttpRequest>> Requests;
};

/**
 * Validate an HTTP/JSON response and populate the standard error cases.
 * On success, invokes ParseBody(Json, Response) to fill in response-specific fields.
 * ResponseT must expose an FString ErrorMessage member.
 */
template <typename ResponseT, typename BodyParserT>
inline ResponseT ParseHttpJsonResponse(FHttpResponsePtr Resp, bool bConnected, BodyParserT&& ParseBody)
{
	ResponseT Response;
	if (!bConnected || !Resp.IsValid())
	{
		Response.ErrorMessage = TEXT("Connection failed");
		Response.FailureReason = EAssetIndexFailureReason::Provider;
		return Response;
	}
	if (Resp->GetResponseCode() != 200)
	{
		Response.ErrorMessage = FString::Printf(TEXT("HTTP %d: %s"),
			Resp->GetResponseCode(), *Resp->GetContentAsString().Left(200));
		Response.FailureReason = EAssetIndexFailureReason::Provider;
		return Response;
	}
	TSharedPtr<FJsonObject> Json;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Resp->GetContentAsString());
	if (!FJsonSerializer::Deserialize(Reader, Json) || !Json.IsValid())
	{
		Response.ErrorMessage = TEXT("Failed to parse JSON response");
		Response.FailureReason = EAssetIndexFailureReason::Provider;
		return Response;
	}
	FString ServerError;
	if (Json->TryGetStringField(TEXT("error"), ServerError))
	{
		Response.ErrorMessage = FString::Printf(TEXT("Server error: %s"), *ServerError);
		Response.FailureReason = EAssetIndexFailureReason::Provider;
		return Response;
	}
	ParseBody(Json.ToSharedRef(), Response);
	// If the body parser set ErrorMessage without a reason, default to Provider.
	if (!Response.ErrorMessage.IsEmpty() && Response.FailureReason == EAssetIndexFailureReason::None)
	{
		Response.FailureReason = EAssetIndexFailureReason::Provider;
	}
	return Response;
}

/**
 * Bind the cancel-aware completion delegate on Http, then enqueue the request through Queue.
 * FSemanticHttpRequest participates in feature cancellation with or without a DDC owner.
 */
template <typename ResponseT, typename OnCompleteT, typename BodyParserT>
inline void DispatchHttpJsonRequest(
	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& Http,
	const TSharedRef<FThrottledRequestQueue, ESPMode::ThreadSafe>& Queue,
	DerivedData::FRequestOwner* RequestOwner,
	OnCompleteT&& InOnComplete,
	BodyParserT&& ParseBody,
	int64 TokenCost = 0)
{
	const uint32 Revision = FSemanticSearchModule::GetEnabledStateRevision();
	if (!ISemanticSearchModule::IsEnabled())
	{
		ResponseT Response;
		Response.ErrorMessage = TEXT("Semantic search is disabled.");
		InOnComplete(MoveTemp(Response));
		return;
	}
	if (RequestOwner && RequestOwner->IsCanceled())
	{
		ResponseT Response;
		Response.ErrorMessage = TEXT("Request canceled");
		InOnComplete(MoveTemp(Response));
		return;
	}

	TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> CanceledBeforeSendFlag =
		MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);

	auto OnComplete = MakeShared<OnCompleteT, ESPMode::ThreadSafe>(Forward<OnCompleteT>(InOnComplete));

	Http->OnProcessRequestComplete().BindLambda(
		[Queue, OnComplete, CanceledBeforeSendFlag, TokenCost, Revision, ParseBody = Forward<BodyParserT>(ParseBody)]
		(FHttpRequestPtr Request, FHttpResponsePtr Resp, bool bConnected)
		{
			const bool bCanceledBeforeSend = CanceledBeforeSendFlag->load(std::memory_order_acquire);
			if (!bCanceledBeforeSend)
			{
				Queue->OnRequestComplete(TokenCost);
			}
			if (!ISemanticSearchModule::IsEnabled() || Revision != FSemanticSearchModule::GetEnabledStateRevision())
			{
				ResponseT Response;
				Response.ErrorMessage = TEXT("Request canceled because semantic search was disabled.");
				(*OnComplete)(MoveTemp(Response));
			}
			else if (bCanceledBeforeSend || Request->GetFailureReason() == EHttpFailureReason::Cancelled)
			{
				// Cancellation is not an asset indexing failure.
				ResponseT Response;
				Response.ErrorMessage = TEXT("Request canceled");
				(*OnComplete)(MoveTemp(Response));
			}
			else
			{
				(*OnComplete)(ParseHttpJsonResponse<ResponseT>(Resp, bConnected, ParseBody));
			}
		});

	TRefCountPtr<FSemanticHttpRequest> TrackedRequest =
		new FSemanticHttpRequest(Http, RequestOwner, CanceledBeforeSendFlag, Revision);
	TrackedRequest->Register();
	Queue->Enqueue(TokenCost,
		[Queue, TrackedRequest, TokenCost]()
		{
			if (!TrackedRequest->Start())
			{
				Queue->OnRequestComplete(TokenCost);
			}
		},
		[TrackedRequest]()
		{
			TrackedRequest->RequestCancel();
		});
}

/** Apply POST/timeout/thread-policy settings common to every request. */
inline void ConfigureJsonPostRequest(const TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& Http, const FString& URL)
{
	Http->SetURL(URL);
	Http->SetVerb(TEXT("POST"));
	Http->SetTimeout(120.0f);
	Http->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
}

}
