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

namespace UE::SemanticSearch::Private
{

class FSemanticHttpRequest : public DerivedData::FRequestBase
{
public:
	FSemanticHttpRequest(const TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& InHttpRequest, DerivedData::FRequestOwner& InRequestOwner)
		: FRequestBase()
		, HttpRequest(InHttpRequest)
		, RequestOwner(&static_cast<DerivedData::IRequestOwner&>(InRequestOwner))
	{
		RequestCompleteDelegate = MoveTemp(HttpRequest->OnProcessRequestComplete());
		HttpRequest->OnProcessRequestComplete().BindRaw(this, &FSemanticHttpRequest::OnRequestComplete);
		RequestOwner->Begin(this);
	}

	/** Start the HTTP request. Separated from construction so Begin() can run in the caller's DDC context. */
	void Start()
	{
		HttpRequest->ProcessRequest();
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
		HttpRequest->CancelRequest();
	}

	virtual void Wait() override
	{
		HttpRequest->ProcessRequestUntilComplete();
	}

private:
	void OnRequestComplete(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bConnected)
	{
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

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> HttpRequest;
	DerivedData::IRequestOwner* RequestOwner;
	FHttpRequestCompleteDelegate RequestCompleteDelegate;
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
	Http->SetURL(Config.CaptionURL);
	Http->SetVerb(TEXT("POST"));
	Http->SetHeader(TEXT("Content-Type"),
		FString::Printf(TEXT("multipart/form-data; boundary=%s"), *Boundary));
	Http->SetContent(MoveTemp(Body));
	Http->SetTimeout(120.0f);
	Http->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);

	Http->OnProcessRequestComplete().BindLambda(
		[this, OnComplete = MakeShared<FOnCaptionComplete>(MoveTemp(InOnComplete))](FHttpRequestPtr /*Req*/, FHttpResponsePtr Resp, bool bConnected)
		{
			CaptionQueue.OnRequestComplete();

			FCaptionResponse Response;

			if (!bConnected || !Resp.IsValid())
			{
				Response.ErrorMessage = TEXT("Connection failed");
				OnComplete->operator()(MoveTemp(Response));
				return;
			}

			if (Resp->GetResponseCode() != 200)
			{
				Response.ErrorMessage = FString::Printf(TEXT("HTTP %d: %s"),
					Resp->GetResponseCode(), *Resp->GetContentAsString().Left(200));
				OnComplete->operator()(MoveTemp(Response));
				return;
			}

			TSharedPtr<FJsonObject> Json;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Resp->GetContentAsString());
			if (!FJsonSerializer::Deserialize(Reader, Json) || !Json.IsValid())
			{
				Response.ErrorMessage = TEXT("Failed to parse JSON response");
				OnComplete->operator()(MoveTemp(Response));
				return;
			}

			FString ServerError;
			if (Json->TryGetStringField(TEXT("error"), ServerError))
			{
				Response.ErrorMessage = FString::Printf(TEXT("Server error: %s"), *ServerError);
				OnComplete->operator()(MoveTemp(Response));
				return;
			}

			if (!Json->TryGetStringField(TEXT("caption"), Response.Caption))
			{
				Response.ErrorMessage = TEXT("Missing 'caption' in response");
				OnComplete->operator()(MoveTemp(Response));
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

			OnComplete->operator()(MoveTemp(Response));
		});

	if (RequestOwner)
	{
		// Create DDC request wrapper immediately so Begin() runs in the caller's barrier context
		TRefCountPtr<FSemanticHttpRequest> DdcRequest = new FSemanticHttpRequest(Http, *RequestOwner);
		CaptionQueue.Enqueue([DdcRequest]() { DdcRequest->Start(); });
	}
	else
	{
		CaptionQueue.Enqueue([Http]() { Http->ProcessRequest(); });
	}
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
	Http->SetURL(Config.EmbedURL);
	Http->SetVerb(TEXT("POST"));
	Http->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Http->SetContentAsString(PayloadStr);
	Http->SetTimeout(120.0f);
	Http->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);

	Http->OnProcessRequestComplete().BindLambda(
		[this, OnComplete = MakeShared<FOnEmbeddingComplete>(MoveTemp(InOnComplete))](FHttpRequestPtr /*Req*/, FHttpResponsePtr Resp, bool bConnected)
		{
			EmbedQueue.OnRequestComplete();

			FEmbeddingResponse Response;

			if (!bConnected || !Resp.IsValid())
			{
				Response.ErrorMessage = TEXT("Connection failed");
				OnComplete->operator()(MoveTemp(Response));
				return;
			}

			if (Resp->GetResponseCode() != 200)
			{
				Response.ErrorMessage = FString::Printf(TEXT("HTTP %d: %s"),
					Resp->GetResponseCode(), *Resp->GetContentAsString().Left(200));
				OnComplete->operator()(MoveTemp(Response));
				return;
			}

			TSharedPtr<FJsonObject> Json;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Resp->GetContentAsString());
			if (!FJsonSerializer::Deserialize(Reader, Json) || !Json.IsValid())
			{
				Response.ErrorMessage = TEXT("Failed to parse JSON response");
				OnComplete->operator()(MoveTemp(Response));
				return;
			}

			FString ServerError;
			if (Json->TryGetStringField(TEXT("error"), ServerError))
			{
				Response.ErrorMessage = FString::Printf(TEXT("Server error: %s"), *ServerError);
				OnComplete->operator()(MoveTemp(Response));
				return;
			}

			const TArray<TSharedPtr<FJsonValue>>* EmbArray;
			if (!Json->TryGetArrayField(TEXT("embedding"), EmbArray))
			{
				Response.ErrorMessage = TEXT("Missing 'embedding' in response");
				OnComplete->operator()(MoveTemp(Response));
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
					OnComplete->operator()(MoveTemp(Response));
					return;
				}
			}

			const TSharedPtr<FJsonObject>* MetadataObj;
			if (Json->TryGetObjectField(TEXT("metadata"), MetadataObj))
			{
				(*MetadataObj)->TryGetStringField(TEXT("model_name"), Response.ModelVersion);
			}

			OnComplete->operator()(MoveTemp(Response));
		});

	if (RequestOwner)
	{
		TRefCountPtr<FSemanticHttpRequest> DdcRequest = new FSemanticHttpRequest(Http, *RequestOwner);
		EmbedQueue.Enqueue([DdcRequest]() { DdcRequest->Start(); });
	}
	else
	{
		EmbedQueue.Enqueue([Http]() { Http->ProcessRequest(); });
	}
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
