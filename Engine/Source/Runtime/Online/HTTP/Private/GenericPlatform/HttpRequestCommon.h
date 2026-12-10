// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/HttpRequestImpl.h"
#include "GenericPlatform/HttpRequestPayload.h"

class FHttpResponseCommon;
class IHttpTaskTimerHandle;

/**
 * Contains implementation of some common functions that don't vary between implementations of different platforms
 */
class FHttpRequestCommon : public FHttpRequestImpl
{
public:
	// IHttpBase
	virtual FString GetURLParameter(const FString& ParameterName) const override;
	virtual FString GetContentType() const override;
	virtual uint64 GetContentLength() const override;
	virtual const TArray<uint8>& GetContent() const override;

	// IHttpRequest
	virtual void SetHeader(const FString& HeaderName, const FString& HeaderValue) override;
	virtual FString GetHeader(const FString& HeaderName) const override;
	virtual EHttpRequestStatus::Type GetStatus() const override;
	virtual const FString& GetEffectiveURL() const override;
	virtual EHttpFailureReason GetFailureReason() const override;
	virtual void SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy InDelegateThreadPolicy) override;
	virtual EHttpRequestDelegateThreadPolicy GetDelegateThreadPolicy() const override;
	virtual FString GetOption(const FName Option) const override;
	virtual void SetOption(const FName Option, const FString & OptionValue) override;

	virtual void SetTimeout(float InTimeoutSecs) override;
	virtual void ClearTimeout() override;
	virtual void ResetTimeoutStatus() override;
	virtual TOptional<float> GetTimeout() const override;
	float GetTimeoutOrDefault() const;

	virtual void SetActivityTimeout(float InTimeoutSecs) override;

	virtual const FHttpResponsePtr GetResponse() const override;

	// Can be called on game thread or http thread depend on the delegate thread policy
	virtual void FinishRequest() = 0;

	virtual void CancelRequest() override;

	virtual void Shutdown() override;

	virtual void ProcessRequestUntilComplete() override;

	virtual bool SetResponseBodyReceiveStream(TSharedRef<FArchive> Stream) override;

	virtual float GetElapsedTime() const override;

	virtual bool IsThreadedRequestComplete() = 0;
	bool StartThreadedRequest();
	virtual void TickThreadedRequest(float DeltaSeconds) = 0;

	void StartWaitingInQueue();
	double GetTimeStartedWaitingInQueue() const;

	virtual void SetURL(const FString& InURL) override;
	virtual const FString& GetURL() const override;

	virtual void SetPriority(EHttpRequestPriority InPriority) override;
	virtual EHttpRequestPriority GetPriority() const override;

	virtual void ClearInCaseOfRetry();

	void SetStatus(EHttpRequestStatus::Type InCompletionStatus);
	void SetFailureReason(EHttpFailureReason InFailureReason);

	void BuildErrorResponse();

protected:
	/**
	 * Check if this request is valid or allowed, before actually process the request
	 */
	bool PreProcess();
	void PostProcess();
	void PopulateUserAgentHeader();
	virtual bool SetupRequest() = 0;
	virtual bool StartThreadedRequestImpl() = 0;
	bool PreCheck() const;
	/**
	 * Set a header even when the request is in flight. Only for the http implementation itself, e.g. to
	 * set Content-Length from the final (possibly compressed) payload in StartThreadedRequestImpl().
	 */
	virtual void SetHeaderWithoutInProgressCheck(const FString& HeaderName, const FString& HeaderValue);
	virtual void RemoveHeader(const FString& HeaderName);
	void SnapshotRequestContentForCompression();
	bool IsGzipContentEncodingRequested() const;

	/**
	 * Finish the request when it's not in http manager
	 */
	void FinishRequestNotInHttpManager();

	void HandleRequestSucceed();
	void HandleRequestFailed();

	void StartActivityTimeoutTimer();
	void StartActivityTimeoutTimerBy(double DelayToTrigger);
	void ResetActivityTimeoutTimer(FStringView Reason);
	void OnActivityTimeoutTimerTaskTrigger();
	void StopActivityTimeoutTimer();
	void StartTotalTimeoutTimer();
	void StopTotalTimeoutTimer();
	void OnTotalTimeoutTimerTaskTrigger();

	virtual void AbortRequest() = 0;

	virtual void CleanupRequest() = 0;

	void HandleStatusCodeReceived(int32 StatusCode);
	void TriggerStatusCodeReceivedDelegate(int32 StatusCode);

	void SetEffectiveURL(const FString& InEffectiveURL);

	bool PassReceivedDataToStream(void* Ptr, int64 Length);
	void StopPassingReceivedData();

	float GetActivityTimeoutOrDefault() const;

	virtual void SetContent(const TArray<uint8>& ContentPayload) override;
	virtual void SetContent(TArray<uint8>&& ContentPayload) override;
	virtual void SetContentAsString(const FString& ContentString) override;
	bool SetContentDefaultImpl(TArray<uint8>&& ContentPayload);
	bool SetContentAsStringDefaultImpl(const FString& ContentString);
	bool SetContentAsStreamedFileDefaultImpl(const FString& Filename);
	bool SetContentFromStreamDefaultImpl(TSharedRef<FArchive, ESPMode::ThreadSafe> Stream);
	bool OpenRequestPayloadDefaultImpl();
	void CloseRequestPayloadDefaultImpl();

	/**
	 * Gzip compress the payload if Content-Encoding: gzip is set, then set Content-Length from the payload which will
	 * actually be sent. Must be called right before the platform implementation hands the body to the native API.
	 */
	void PrepareRequestBody();
	/** Size of the body which will actually be uploaded, after any compression. Called on the http thread */
	virtual uint64 GetContentLengthToSend() const;
	/** Return false if the native API sets Content-Length itself, so PrepareRequestBody() doesn't add a duplicate */
	virtual bool ShouldSetContentLengthHeader() const { return true; }

	void LogFailure() const;
	void LogRequest() const;
	void LogResponse(const TSharedPtr<FHttpResponseCommon>& InResponse) const;
	void LogHeaders(const TMap<FString, FString>& Headers, bool bShouldLogAsWarning, bool bIsResponse) const;
	void LogContent(bool bShouldLogDetails, const IHttpBase& HttpBase, bool bIsResponse) const;
	bool TriggerMockResponse();

	void InitResponse();

	virtual FHttpResponsePtr CreateResponse() = 0;
	// The function for each impl to make sure when mocking response code, the internal state is valid for finishing request successfully
	virtual void MockResponseData() = 0;

	void OnFinishRequest(bool bSucceeded);

protected:
	/** Current status of request being processed */
	EHttpRequestStatus::Type CompletionStatus = EHttpRequestStatus::NotStarted;

	/** Reason of failure of the HTTP request */
	EHttpFailureReason FailureReason = EHttpFailureReason::None;

	/** Thread policy about which thread to complete this request */
	EHttpRequestDelegateThreadPolicy DelegateThreadPolicy = EHttpRequestDelegateThreadPolicy::CompleteOnGameThread;

	/** Timeout in seconds for the entire HTTP request to complete */
	TOptional<float> TimeoutSecs;

	/** Timeout in seconds for the HTTP request activity timeout */
	TOptional<float> ActivityTimeoutSecs;

	/** Indicate the request is timed out, it should quit and fail with EHttpFailureReason::TimedOut */
	std::atomic<bool> bTimedOut = false;
	/** Indicate the request is activity timed out, it should quit and fail with EHttpFailureReason::ConnectionError */
	std::atomic<bool> bActivityTimedOut = false;
	/** Indicate the request is cancelled, it should quit and fail with EHttpFailureReason::Cancelled */
	std::atomic<bool> bCanceled = false;

	/** TODO: Move this feature into CurlHttp */
	bool bUsePlatformActivityTimeout = true;

	/** Record when this request will activity timeout */
	double ActivityTimeoutAt = 0.0;

	/** Holder the timer handle, if the request get destroyed before triggering the timeout, use this to remove the timer */
	TSharedPtr<IHttpTaskTimerHandle> TotalTimeoutHttpTaskTimerHandle;
	/** Holder the timer handle, if the request get destroyed before triggering the timeout, use this to remove the timer */
	TSharedPtr<IHttpTaskTimerHandle> ActivityTimeoutHttpTaskTimerHandle;
	/** Critical section for accessing HttpTaskTimerHandle */
	FCriticalSection HttpTaskTimerHandleCriticalSection;

	/** Record when the request start to process */
	double StartProcessTime = 0.0;

	/** Record how long it take to connect to the endpoint */
	double ConnectTime = -1.0;

	FString URL;

	/** Cache the effective URL. When redirected, it will be different with original URL */
	FString EffectiveURL;

	/** The response object which we will use to pair with this request */
	TSharedPtr<FHttpResponseCommon> ResponseCommon;

	/** The stream to receive response body */
	TSharedPtr<FArchive> ResponseBodyReceiveStream;

	/** Critical section for accessing ResponseBodyReceiveStream */
	FCriticalSection ResponseBodyReceiveStreamCriticalSection;

	// Flag to indicate the request was initialized with stream. In that case even if stream was set to 
	// null later on internally, the request itself won't cache received data anymore
	std::atomic<bool> bInitializedWithValidStream = false;

	/** Mapping of header section to values. */
	TMap<FString, FString> RequestHeaders;

	/** Payload to use with the request. Typically for POST, PUT, or PATCH */
	TUniquePtr<FRequestPayload> RequestPayload;

	/**
	 * Original (pre-compression) content, snapshotted on game thread in PreProcess() when Content-Encoding: gzip
	 * is configured. Never written by the HTTP thread, so GetContent()/GetContentLength() can safely read it
	 * from the game thread while Compress() runs concurrently on the HTTP thread.
	 * Empty when gzip compression is not configured.
	 */
	TArray<uint8> OriginalRequestContent;

	/** Options for this request. */
	TMap<const FName, FString> Options;

	/** Total elapsed time in seconds since the start of the request */
	float ElapsedTime = 0.0f;

	/** Record the time started to wait in the queue */
	double TimeStartedWaitingInQueue = 0.0;

	EHttpRequestPriority Priority = EHttpRequestPriority::Normal;

	/** Flag to prevent double-compression on retry: set to true after successful compression */
	bool bRequestBodyCompressed = false;
};
