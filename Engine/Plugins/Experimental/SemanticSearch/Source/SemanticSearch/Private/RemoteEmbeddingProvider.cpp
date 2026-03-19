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


static FString ReadBaseURLFromConfig()
{
	const FString ConfigPath = FPaths::EngineDir() / TEXT("Restricted/NotForLicensees/Config/SemanticSearch.json");
	FString FileContents;
	if (!FFileHelper::LoadFileToString(FileContents, *ConfigPath))
	{
		UE_LOG(LogSemanticSearch, Warning, TEXT("Failed to load config: %s"), *ConfigPath);
		return FString();
	}

	TSharedPtr<FJsonObject> Json;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FileContents);
	if (!FJsonSerializer::Deserialize(Reader, Json) || !Json.IsValid())
	{
		UE_LOG(LogSemanticSearch, Warning, TEXT("Failed to parse config JSON: %s"), *ConfigPath);
		return FString();
	}

	FString URL;
	if (!Json->TryGetStringField(TEXT("base_url"), URL))
	{
		UE_LOG(LogSemanticSearch, Warning, TEXT("Missing 'base_url' in config: %s"), *ConfigPath);
	}
	return URL;
}

FRemoteEmbeddingProvider::FRemoteEmbeddingProvider(const FString& InBaseURL)
	: BaseURL(InBaseURL.IsEmpty() ? ReadBaseURLFromConfig() : InBaseURL)
	, EmbeddingDimension(0)
{
	UE_LOG(LogSemanticSearch, Log, TEXT("RemoteEmbeddingProvider created (URL: %s)"), *BaseURL);
}

int32 FRemoteEmbeddingProvider::GetEmbeddingDimension() const
{
	return EmbeddingDimension.Load();
}

void FRemoteEmbeddingProvider::GenerateCaptionAsync(
	FCaptionRequest&& Request,
	FOnCaptionComplete&& InOnComplete,
	DerivedData::FRequestOwner* RequestOwner)
{
	FString Boundary;
	TArray<uint8> Body = BuildMultipartBody(Request, Boundary);

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Http = FHttpModule::Get().CreateRequest();
	Http->SetURL(BaseURL / TEXT("v1") / TEXT("caption"));
	Http->SetVerb(TEXT("POST"));
	Http->SetHeader(TEXT("Content-Type"),
		FString::Printf(TEXT("multipart/form-data; boundary=%s"), *Boundary));
	Http->SetContent(MoveTemp(Body));
	Http->SetTimeout(60.0f);
	Http->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);

	Http->OnProcessRequestComplete().BindLambda(
		[this, OnComplete = MakeShared<FOnCaptionComplete>(MoveTemp(InOnComplete))](FHttpRequestPtr /*Req*/, FHttpResponsePtr Resp, bool bConnected)
		{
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

			const TArray<TSharedPtr<FJsonValue>>* KeywordsArray;
			if (Json->TryGetArrayField(TEXT("keywords"), KeywordsArray))
			{
				for (const TSharedPtr<FJsonValue>& Val : *KeywordsArray)
				{
					FString Kw;
					if (Val->TryGetString(Kw))
					{
						Response.Keywords.Add(Kw);
					}
				}
			}

			OnComplete->operator()(MoveTemp(Response));
		});


	if (RequestOwner)
	{
		//  use ref counting to delete itself
		new FSemanticHttpRequest(Http, *RequestOwner);
	}
	else
	{
		Http->ProcessRequest();
	}
}

void FRemoteEmbeddingProvider::GenerateEmbeddingAsync(
	const FStringView Text,
	FOnEmbeddingComplete&& InOnComplete,
	DerivedData::FRequestOwner* RequestOwner)
{
	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("text"), FString(Text));

	FString PayloadStr;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&PayloadStr);
	FJsonSerializer::Serialize(Payload, Writer);

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Http = FHttpModule::Get().CreateRequest();
	Http->SetURL(BaseURL / TEXT("v1") / TEXT("embed"));
	Http->SetVerb(TEXT("POST"));
	Http->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Http->SetContentAsString(PayloadStr);
	Http->SetTimeout(30.0f);
	Http->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);

	Http->OnProcessRequestComplete().BindLambda(
		[this, OnComplete = MakeShared<FOnEmbeddingComplete>(MoveTemp(InOnComplete))](FHttpRequestPtr /*Req*/, FHttpResponsePtr Resp, bool bConnected)
		{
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

			if (EmbeddingDimension.Load() == 0 && Response.Embedding.Num() > 0)
			{
				EmbeddingDimension.Store(Response.Embedding.Num());
				UE_LOG(LogSemanticSearch, Log, TEXT("RemoteProvider: Embedding dimension: %d"),
					Response.Embedding.Num());
			}

			Json->TryGetStringField(TEXT("model_version"), Response.ModelVersion);

			OnComplete->operator()(MoveTemp(Response));
		});

	if (RequestOwner)
	{
		//  use ref counting to delete itself
		new FSemanticHttpRequest(Http, *RequestOwner);
	}
	else
	{
		Http->ProcessRequest();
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

	// media[] file parts + media_types[] form fields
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
		Append(FString::Printf(TEXT("Content-Disposition: form-data; name=\"media[]\"; filename=\"media_%d.%s\"\r\n"), i, *Ext));
		Append(FString::Printf(TEXT("Content-Type: %s\r\n\r\n"), *M.MimeType));
		Body.Append(M.Data.GetData(), M.Data.Num());
		Append(TEXT("\r\n"));

		Append(Delim);
		Append(TEXT("Content-Disposition: form-data; name=\"media_types[]\"\r\n\r\n"));
		Append(FString::Printf(TEXT("%s\r\n"), *M.MimeType));
	}

	if (!Request.AssetPath.IsEmpty())
	{
		Append(Delim);
		Append(TEXT("Content-Disposition: form-data; name=\"asset_path\"\r\n\r\n"));
		Append(FString::Printf(TEXT("%s\r\n"), *Request.AssetPath));
	}

	if (!Request.AssetType.IsEmpty())
	{
		Append(Delim);
		Append(TEXT("Content-Disposition: form-data; name=\"asset_class\"\r\n\r\n"));
		Append(FString::Printf(TEXT("%s\r\n"), *Request.AssetType));
	}

	if (Request.Metadata.IsValid() && Request.Metadata->Values.Num() > 0)
	{
		FString MetaStr;
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Wr =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&MetaStr);
		FJsonSerializer::Serialize(Request.Metadata.ToSharedRef(), Wr);

		Append(Delim);
		Append(TEXT("Content-Disposition: form-data; name=\"metadata\"\r\n\r\n"));
		Append(FString::Printf(TEXT("%s\r\n"), *MetaStr));
	}

	Append(End);
	return Body;
}
}
