// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IEmbeddingProvider.h"
#include "HttpModule.h"
#include "HttpRetrySystem.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Containers/Queue.h"

namespace UE::SemanticSearch::Private
{

/**
 * Async-friendly concurrency limiter for HTTP requests.
 * Limits the number of in-flight requests and queues excess for later dispatch.
 */
struct FThrottledRequestQueue
{
	FCriticalSection Lock;
	TQueue<TFunction<void()>> PendingRequests;
	int32 InFlightCount = 0;
	int32 MaxConcurrent = 8;

	/** Try to dispatch a request. If at capacity, queues it for later. */
	void Enqueue(TFunction<void()>&& DispatchFn);

	/** Called when a request completes. Dispatches next queued request if any. */
	void OnRequestComplete();

	/** Clear all pending (not yet dispatched) requests. In-flight requests are not affected. */
	void CancelPending();
};

/** Configuration for remote embedding/captioning services, loaded from SemanticSearch.json. */
struct FRemoteEmbeddingConfig
{
	FString EmbedURL;
	FString CaptionURL;
	int32 EmbeddingDimension = 0;
	FString CaptionModelVersion;
	FString EmbeddingModelVersion;

	/** Compute a hash from the embedding model version and dimension. */
	uint32 GetHash() const;
};

/**
 *  Remote embedding provider that communicates with MLS backend services.
 *
 *  GenerateCaptionAsync   -> POST caption_url  (multipart/form-data)
 *  GenerateEmbeddingAsync -> POST embed_url    (application/json)
 */
class FRemoteEmbeddingProvider : public IEmbeddingProvider
{
public:
	FRemoteEmbeddingProvider();

	virtual int32 GetEmbeddingDimension() const override;
	virtual void GenerateCaptionAsync(FCaptionRequest&& Request, FOnCaptionComplete&& OnComplete, DerivedData::FRequestOwner* RequestOwner) override;
	virtual void GenerateEmbeddingAsync(const FStringView Text, FOnEmbeddingComplete&& OnComplete, DerivedData::FRequestOwner* RequestOwner) override;

	/** Returns a hash derived from the embedding model version and dimension. */
	uint32 GetConfigHash() const override;

	/** Cancel all pending requests in both caption and embedding queues. */
	void CancelAllPendingRequests() override;

private:
	/** Build multipart/form-data body.*/
	TArray<uint8> BuildMultipartBody(const FCaptionRequest& Request, FString& OutBoundary) const;

	/** Create an HTTP request with retry configuration. */
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> CreateRetryRequest() const;

	static constexpr const TCHAR* TaskPreset = TEXT("UE_ASSET_TAG_AND_CAPTION_V1");

	FRemoteEmbeddingConfig Config;

	/** HTTP retry configuration */
	int32 MaxRetries = 3;
	double RetryTimeoutSeconds = 300.0;
	int32 MaxConcurrentCaptionRequests = 2000;
	int32 MaxConcurrentEmbedRequests = 2000;

	TSharedRef<FHttpRetrySystem::FManager> RetryManager;
	FThrottledRequestQueue CaptionQueue;
	FThrottledRequestQueue EmbedQueue;
};
}
