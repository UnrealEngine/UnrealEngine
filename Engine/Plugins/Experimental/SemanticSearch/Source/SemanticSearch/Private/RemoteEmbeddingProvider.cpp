// Copyright Epic Games, Inc. All Rights Reserved.

#include "RemoteEmbeddingProvider.h"

#include "DerivedDataRequest.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "Dom/JsonObject.h"
#include "Interfaces/IHttpRequest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "SemanticSearchModule.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <atomic>

namespace UE::SemanticSearch::Private
{

class FSemanticHttpRequest : public DerivedData::FRequestBase
{
public:
	FSemanticHttpRequest(
		const TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& InHttpRequest,
		DerivedData::FRequestOwner& InRequestOwner,
		TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> InCanceledBeforeSendFlag)
		: FRequestBase()
		, HttpRequest(InHttpRequest)
		, RequestOwner(&static_cast<DerivedData::IRequestOwner&>(InRequestOwner))
		, CanceledBeforeSendFlag(MoveTemp(InCanceledBeforeSendFlag))
	{
		RequestCompleteDelegate = MoveTemp(HttpRequest->OnProcessRequestComplete());
		HttpRequest->OnProcessRequestComplete().BindRaw(this, &FSemanticHttpRequest::OnRequestComplete);
		RequestOwner->Begin(this);
	}

	/**
	 * Start the HTTP request. Separated from construction so Begin() can run in the caller's DDC context.
	 * Returns true if HTTP was dispatched, false if the request was canceled before it could be sent
	 * (in which case the caller must release the throttled queue slot).
	 */
	bool Start()
	{
		EState Expected = EState::Pending;
		if (State.compare_exchange_strong(Expected, EState::Started))
		{
			HttpRequest->ProcessRequest();
			return true;
		}
		return false;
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
		EState Expected = EState::Pending;
		if (State.compare_exchange_strong(Expected, EState::Canceled))
		{
			// Cancel() raced ahead of Start(); Start() will no-op when it runs.
			// Avoids the slow HttpRequest->CancelRequest() path on an unsent request.
			// Signal downstream and synthesize a failure completion so the caller's
			// OnComplete callback still fires with a canceled error.
			CanceledBeforeSendFlag->store(true, std::memory_order_release);
			OnRequestComplete(HttpRequest, nullptr, false);
			return;
		}
		if (Expected == EState::Started)
		{
			HttpRequest->CancelRequest();
		}
		// else: already canceled or completed, nothing to do.
	}

	virtual void Wait() override
	{
		HttpRequest->ProcessRequestUntilComplete();
	}

private:
	void OnRequestComplete(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bConnected)
	{
		// Mark completed so a late Cancel() skips the redundant HttpRequest->CancelRequest().
		State.store(EState::Completed, std::memory_order_release);

		// This will die after the scope
		RequestOwner->End(this, [this, &Request, &Response, bConnected]()
			{
				// Free the http request thread asap
				RequestOwner->LaunchTask(TEXT("SemanticSearch_RemoteRequestComplete"), [InRequestCompleteDelegate = MoveTemp(RequestCompleteDelegate), Request, Response, bConnected]()
					{
						InRequestCompleteDelegate.ExecuteIfBound(Request, Response, bConnected);
					});
			});
	}

	enum class EState : uint8 { Pending, Started, Canceled, Completed };

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> HttpRequest;
	DerivedData::IRequestOwner* RequestOwner;
	FHttpRequestCompleteDelegate RequestCompleteDelegate;
	TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> CanceledBeforeSendFlag;
	std::atomic<EState> State { EState::Pending };
};


void FThrottledRequestQueue::Enqueue(TFunction<void()>&& DispatchFn)
{
	FScopeLock ScopeLock(&Lock);
	if (InFlightCount < MaxConcurrent)
	{
		++InFlightCount;
		DispatchFn();
	}
	else
	{
		PendingRequests.Enqueue(MoveTemp(DispatchFn));
	}
}

void FThrottledRequestQueue::OnRequestComplete()
{
	TFunction<void()> Next;
	{
		FScopeLock ScopeLock(&Lock);
		if (!PendingRequests.Dequeue(Next))
		{
			--InFlightCount;
		}
		// else: InFlightCount stays the same — one finished, one starting
	}
	if (Next)
	{
		Next();
	}
}

void FThrottledRequestQueue::CancelPending()
{
	FScopeLock ScopeLock(&Lock);
	PendingRequests.Empty();
	UE_LOGF(LogSemanticSearch, Log, "Cancelled pending HTTP requests (InFlight: %d)", InFlightCount);
}

/**
 * Validate an HTTP/JSON response and populate the standard error cases.
 * On success, invokes ParseBody(Json, Response) to fill in response-specific fields.
 * ResponseT must expose an FString ErrorMessage member.
 */
template <typename ResponseT, typename BodyParserT>
static ResponseT ParseHttpJsonResponse(FHttpResponsePtr Resp, bool bConnected, BodyParserT&& ParseBody)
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
 * When RequestOwner is provided, wraps the request as an FSemanticHttpRequest so DDC can cancel it;
 * when null, dispatches directly through the queue.
 */
template <typename ResponseT, typename OnCompleteT, typename BodyParserT>
static void DispatchHttpJsonRequest(
	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& Http,
	FThrottledRequestQueue& Queue,
	DerivedData::FRequestOwner* RequestOwner,
	OnCompleteT&& InOnComplete,
	BodyParserT&& ParseBody)
{
	// Short-circuit when the owner has already been canceled.
	if (RequestOwner && RequestOwner->IsCanceled())
	{
		ResponseT Response;
		Response.ErrorMessage = TEXT("Request canceled");
		InOnComplete(MoveTemp(Response));
		return;
	}

	TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> CanceledBeforeSendFlag =
		MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);

	auto OnComplete = MakeShared<OnCompleteT>(MoveTemp(InOnComplete));

	Http->OnProcessRequestComplete().BindLambda(
		[&Queue, OnComplete, CanceledBeforeSendFlag, ParseBody = Forward<BodyParserT>(ParseBody)]
		(FHttpRequestPtr /*Req*/, FHttpResponsePtr Resp, bool bConnected)
		{
			if (CanceledBeforeSendFlag->load(std::memory_order_acquire))
			{
				// Request was canceled before it hit the wire. The throttled queue slot
				// is released separately by the enqueued dispatch lambda when Start() no-ops.
				// Reason stays None — cancellation isn't a failure to mark; the module
				// callback skips MarkFailed when Reason == None.
				ResponseT Response;
				Response.ErrorMessage = TEXT("Request canceled");
				(*OnComplete)(MoveTemp(Response));
				return;
			}

			Queue.OnRequestComplete();
			(*OnComplete)(ParseHttpJsonResponse<ResponseT>(Resp, bConnected, ParseBody));
		});

	if (RequestOwner)
	{
		// Create DDC request wrapper immediately so Begin() runs in the caller's barrier context.
		TRefCountPtr<FSemanticHttpRequest> DdcRequest =
			new FSemanticHttpRequest(Http, *RequestOwner, CanceledBeforeSendFlag);
		Queue.Enqueue([&Queue, DdcRequest]()
		{
			if (!DdcRequest->Start())
			{
				// Start was a no-op because Cancel() already fired; release the slot
				// the queue handed to us so pending requests can dispatch.
				Queue.OnRequestComplete();
			}
		});
	}
	else
	{
		Queue.Enqueue([Http]() { Http->ProcessRequest(); });
	}
}

/** Apply POST/timeout/thread-policy settings common to every request. */
static void ConfigureJsonPostRequest(const TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& Http, const FString& URL)
{
	Http->SetURL(URL);
	Http->SetVerb(TEXT("POST"));
	Http->SetTimeout(120.0f);
	Http->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
}

uint32 FRemoteEmbeddingConfig::GetHash() const
{
	uint32 Hash = FCrc::StrCrc32(*EmbeddingModelVersion);
	Hash = HashCombine(Hash, static_cast<uint32>(EmbeddingDimension));
	return Hash;
}

static FRemoteEmbeddingConfig ReadConfigFromFile()
{
	const FString ConfigPath = FPaths::EngineDir() / TEXT("Restricted/NotForLicensees/Config/SemanticSearch.json");
	FString FileContents;
	if (!FFileHelper::LoadFileToString(FileContents, *ConfigPath))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Failed to load config: %ls", *ConfigPath);
		return {};
	}

	TSharedPtr<FJsonObject> Json;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FileContents);
	if (!FJsonSerializer::Deserialize(Reader, Json) || !Json.IsValid())
	{
		UE_LOGF(LogSemanticSearch, Warning, "Failed to parse config JSON: %ls", *ConfigPath);
		return {};
	}

	FRemoteEmbeddingConfig OutConfig;
	if (!Json->TryGetStringField(TEXT("embed_url"), OutConfig.EmbedURL))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Missing 'embed_url' in config: %ls", *ConfigPath);
	}
	if (!Json->TryGetStringField(TEXT("caption_url"), OutConfig.CaptionURL))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Missing 'caption_url' in config: %ls", *ConfigPath);
	}
	if (!Json->TryGetNumberField(TEXT("embedding_dimension"), OutConfig.EmbeddingDimension))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Missing 'embedding_dimension' in config: %ls", *ConfigPath);
	}
	if (!Json->TryGetStringField(TEXT("caption_model_version"), OutConfig.CaptionModelVersion))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Missing 'caption_model_version' in config: %ls", *ConfigPath);
	}
	if (!Json->TryGetStringField(TEXT("embedding_model_version"), OutConfig.EmbeddingModelVersion))
	{
		UE_LOGF(LogSemanticSearch, Warning, "Missing 'embedding_model_version' in config: %ls", *ConfigPath);
	}
	return OutConfig;
}

FRemoteEmbeddingProvider::FRemoteEmbeddingProvider()
	: RetryManager(MakeShared<FHttpRetrySystem::FManager>(
		FHttpRetrySystem::RetryLimitCount(MaxRetries),
		FHttpRetrySystem::RetryTimeoutRelativeSeconds(RetryTimeoutSeconds)))
{
	CaptionQueue.MaxConcurrent = MaxConcurrentCaptionRequests;
	EmbedQueue.MaxConcurrent = MaxConcurrentEmbedRequests;

	Config = ReadConfigFromFile();
	UE_LOGF(LogSemanticSearch, Log, "RemoteEmbeddingProvider created (Embed: %ls, Caption: %ls, Dim: %d, EmbedModel: %ls, CaptionModel: %ls)",
		*Config.EmbedURL, *Config.CaptionURL, Config.EmbeddingDimension, *Config.EmbeddingModelVersion, *Config.CaptionModelVersion);
}

TSharedRef<IHttpRequest, ESPMode::ThreadSafe> FRemoteEmbeddingProvider::CreateRetryRequest() const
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

int32 FRemoteEmbeddingProvider::GetEmbeddingDimension() const
{
	return Config.EmbeddingDimension;
}

uint32 FRemoteEmbeddingProvider::GetConfigHash() const
{
	return Config.GetHash();
}

void FRemoteEmbeddingProvider::GenerateCaptionAsync(
	FCaptionRequest&& Request,
	FOnCaptionComplete&& InOnComplete,
	DerivedData::FRequestOwner* RequestOwner)
{
	FString Boundary;
	TArray<uint8> Body = BuildMultipartBody(Request, Boundary);

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Http = CreateRetryRequest();
	ConfigureJsonPostRequest(Http, Config.CaptionURL);
	Http->SetHeader(TEXT("Content-Type"),
		FString::Printf(TEXT("multipart/form-data; boundary=%s"), *Boundary));
	Http->SetContent(MoveTemp(Body));

	DispatchHttpJsonRequest<FCaptionResponse>(Http, CaptionQueue, RequestOwner, MoveTemp(InOnComplete),
		[](const TSharedRef<FJsonObject>& Json, FCaptionResponse& Response)
		{
			if (!Json->TryGetStringField(TEXT("caption"), Response.Caption))
			{
				Response.ErrorMessage = TEXT("Missing 'caption' in response");
				return;
			}

			const TArray<TSharedPtr<FJsonValue>>* TagsArray;
			if (Json->TryGetArrayField(TEXT("tags"), TagsArray))
			{
				for (const TSharedPtr<FJsonValue>& Val : *TagsArray)
				{
					FString Tag;
					if (Val->TryGetString(Tag))
					{
						Response.Keywords.Add(Tag);
					}
				}
			}
		});
}

void FRemoteEmbeddingProvider::GenerateEmbeddingAsync(
	const FStringView Text,
	FOnEmbeddingComplete&& InOnComplete,
	DerivedData::FRequestOwner* RequestOwner)
{
	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("text"), FString(Text));
	Payload->SetNumberField(TEXT("dimensions"), Config.EmbeddingDimension);

	FString PayloadStr;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&PayloadStr);
	FJsonSerializer::Serialize(Payload, Writer);

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Http = CreateRetryRequest();
	ConfigureJsonPostRequest(Http, Config.EmbedURL);
	Http->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Http->SetContentAsString(PayloadStr);

	DispatchHttpJsonRequest<FEmbeddingResponse>(Http, EmbedQueue, RequestOwner, MoveTemp(InOnComplete),
		[](const TSharedRef<FJsonObject>& Json, FEmbeddingResponse& Response)
		{
			const TArray<TSharedPtr<FJsonValue>>* EmbArray;
			if (!Json->TryGetArrayField(TEXT("embedding"), EmbArray))
			{
				Response.ErrorMessage = TEXT("Missing 'embedding' in response");
				return;
			}

			Response.Embedding.Reserve(EmbArray->Num());
			for (const TSharedPtr<FJsonValue>& Val : *EmbArray)
			{
				double Num;
				if (Val->TryGetNumber(Num))
				{
					Response.Embedding.Add(static_cast<float>(Num));
				}
				else
				{
					Response.Embedding.Empty();
					Response.ErrorMessage = TEXT("Invalid value in embedding array");
					return;
				}
			}

			const TSharedPtr<FJsonObject>* MetadataObj;
			if (Json->TryGetObjectField(TEXT("metadata"), MetadataObj))
			{
				(*MetadataObj)->TryGetStringField(TEXT("model_name"), Response.ModelVersion);
			}
		});
}

void FRemoteEmbeddingProvider::CancelAllPendingRequests()
{
	CaptionQueue.CancelPending();
	EmbedQueue.CancelPending();
}

TArray<uint8> FRemoteEmbeddingProvider::BuildMultipartBody(
	const FCaptionRequest& Request, FString& OutBoundary) const
{
	OutBoundary = FString::Printf(TEXT("----UE%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));

	TArray<uint8> Body;
	const FString Delim = FString::Printf(TEXT("--%s\r\n"), *OutBoundary);
	const FString End   = FString::Printf(TEXT("--%s--\r\n"), *OutBoundary);

	auto Append = [&Body](const FString& S)
	{
		FTCHARToUTF8 Utf8(*S);
		Body.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	};

	// media file parts
	for (int32 i = 0; i < Request.AssetMedia.Num(); ++i)
	{
		const FAssetMedia& M = Request.AssetMedia[i];
		if (M.Data.Num() == 0) continue;

		FString Ext = TEXT("bin");
		if      (M.MimeType == TEXT("image/png"))          Ext = TEXT("png");
		else if (M.MimeType == TEXT("image/jpeg"))         Ext = TEXT("jpg");
		else if (M.MimeType == TEXT("application/json"))   Ext = TEXT("json");
		else if (M.MimeType.StartsWith(TEXT("text/")))     Ext = TEXT("txt");

		Append(Delim);
		Append(FString::Printf(TEXT("Content-Disposition: form-data; name=\"media\"; filename=\"media_%d.%s\"\r\n"), i, *Ext));
		Append(FString::Printf(TEXT("Content-Type: %s\r\n\r\n"), *M.MimeType));
		Body.Append(M.Data.GetData(), M.Data.Num());
		Append(TEXT("\r\n"));
	}

	// task_preset
	Append(Delim);
	Append(TEXT("Content-Disposition: form-data; name=\"task_preset\"\r\n\r\n"));
	Append(FString::Printf(TEXT("%s\r\n"), TaskPreset));

	// metadata — merge asset_path and asset_class into the metadata JSON
	{
		TSharedPtr<FJsonObject> MetadataJson = Request.Metadata.IsValid()
			? MakeShared<FJsonObject>(*Request.Metadata)
			: MakeShared<FJsonObject>();

		if (!Request.AssetPath.IsEmpty())
		{
			MetadataJson->SetStringField(TEXT("asset_path"), Request.AssetPath);
		}
		if (!Request.AssetType.IsEmpty())
		{
			MetadataJson->SetStringField(TEXT("asset_class"), Request.AssetType);
		}

		if (MetadataJson->Values.Num() > 0)
		{
			FString MetaStr;
			TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Wr =
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&MetaStr);
			FJsonSerializer::Serialize(MetadataJson.ToSharedRef(), Wr);

			Append(Delim);
			Append(TEXT("Content-Disposition: form-data; name=\"metadata\"\r\n\r\n"));
			Append(FString::Printf(TEXT("%s\r\n"), *MetaStr));
		}
	}

	Append(End);
	return Body;
}
}
