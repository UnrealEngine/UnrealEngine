// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cloud/MetaHumanServiceRequest.h"
#include "Cloud/MetaHumanCloudServicesSettings.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "HttpRetrySystem.h"

#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"

#include "MetaHumanEulaDialog.h"
#include "HAL/PlatformFileManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Culture.h"

#include "Logging/StructuredLog.h"
#include "Async/Async.h"

#include "JsonDomBuilder.h"
#include "Editor.h"

#include "DerivedDataCacheInterface.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheModule.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataValueId.h"
#include "Settings/EditorProjectSettings.h"
#include "Memory/SharedBuffer.h"

#define LOCTEXT_NAMESPACE "MetaHumanServiceClient"
DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanServiceClient, Log, All)

using namespace UE::MetaHuman::Internal;

namespace UE::MetaHuman
{
	// we send all requests through the engine retry manager
	TSharedPtr<FHttpRetrySystem::FManager> RetryManager;
	TSet<int32> RetryCodes;
	
	TSharedRef<IHttpRequest> CreateHttpRequest()
	{
		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();
		if (!RetryManager.IsValid())
		{
			RetryManager = MakeShared<FHttpRetrySystem::FManager>(Settings->RetryCount, Settings->Timeout);
			RetryCodes.Add(500);
			RetryCodes.Add(502);
			RetryCodes.Add(503);
			RetryCodes.Add(504);
		}
		const TSharedRef<IHttpRequest> HttpRequest = RetryManager->CreateRequest(Settings->RetryCount, Settings->Timeout, RetryCodes);
		HttpRequest->SetHeader(TEXT("User-Agent"), "X-UnrealEngine-Agent");
		HttpRequest->SetActivityTimeout(Settings->Timeout);
		return HttpRequest;
	}

	EMetaHumanServiceRequestResult HttpErrorReporterHelper(const int32 HttpErrorCode)
	{
		EMetaHumanServiceRequestResult Result = EMetaHumanServiceRequestResult::ServerError;
		switch (const int32 ErrorClass = HttpErrorCode / 100)
		{
		case 4:
			switch (HttpErrorCode)
			{
			case EHttpResponseCodes::Denied:
				Result = EMetaHumanServiceRequestResult::Unauthorized;
				break;
			case EHttpResponseCodes::Forbidden:
				Result = EMetaHumanServiceRequestResult::EulaNotAccepted;
				break;
			default:
				Result = EMetaHumanServiceRequestResult::InvalidArguments;
				break;
			}
			break;
		case 5:
		{
			switch (HttpErrorCode)
			{
			case 502:
			case 504:
				Result = EMetaHumanServiceRequestResult::GatewayError;
				break;
			case 503:
				Result = EMetaHumanServiceRequestResult::Busy;
				break;
			default:
				break;
			}
		}
		break;
		case 2:
			Result = EMetaHumanServiceRequestResult::Ok;
			break;
		default:
			break;
		}
		return Result;
	}

	FMetaHumanServiceRequestBase::FMetaHumanServiceRequestBase()
	{
		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();
		PollIntervalSeconds = Settings->InitialPollInterval;
	}

	FMetaHumanServiceRequestBase::~FMetaHumanServiceRequestBase()
	{
		if (bPollInProgress)
		{
			StopPolling();
		}
	}

	void FMetaHumanServiceRequestBase::CheckRequestStatus(FRequestContextBasePtr Context)
	{
		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();

		const TSharedRef<IHttpRequest> ProgressRequest = CreateHttpRequest();
		ProgressRequest->SetURL(PollUri);
		ProgressRequest->SetVerb("GET");
		ProgressRequest->SetHeader("Content-Type", TEXT("application/json"));
		TSharedPtr<FMetaHumanServiceRequestBase> Owner = AsShared();
		ProgressRequest->OnProcessRequestComplete().BindLambda([Owner, Context, Settings](FHttpRequestPtr Request, FHttpResponsePtr Response, bool bCompletedOk)
			{
				int32 ResponseCode = bCompletedOk && Response ? Response->GetResponseCode() : -1;

				// while the service is processing the request it will keep returning OK (or fail)
				if (EHttpResponseCodes::IsOk(ResponseCode))
				{
					const FString ContentType = Response->GetHeader(TEXT("Content-Type"));
					if (ContentType.Equals(TEXT("application/octet-stream")))
					{
						// the work is complete
						// we can now stop the timer
						Owner->StopPolling();
						// give a kick to the progress reporter 
						Owner->MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(1.0f);
						Owner->OnRequestCompleted(Response->GetContent(), Context);
					}
					else
					{
						TSharedRef<TJsonReader<TCHAR>> JsonReader = TJsonReaderFactory<TCHAR>::Create(Response->GetContentAsString());
						TSharedPtr<FJsonObject> ResponseJson;
						if (FJsonSerializer::Deserialize(JsonReader, ResponseJson))
						{
							const FString Status = ResponseJson->GetStringField(TEXT("status"));
							if (Status.Equals(TEXT("QUEUED")))
							{
								Owner->MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(0.5f);
							}
							else if (Status.Equals(TEXT("RUNNING")))
							{
								if (!Owner->bPollResultReady)
								{
									Owner->MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(0.75f);
									Owner->bPollResultReady = true;
									Owner->StopPolling();
									// trigger the handler at 1 second intervals from now on to get the results as soon as possible
									Owner->PollIntervalSeconds = Settings->RetryPollInterval;
									// pass in a timeout of 0 so we don't try to time out in this stage
									Owner->StartRequestPoll(0.0f, Context);
								}
							}
							else if (Status.Equals(TEXT("FAILED")))
							{
								ResponseCode = 500;
							}
						}
						else
						{
							ResponseCode = 500;
						}
					}
				}

				if (EHttpResponseCodes::IsOk(ResponseCode)==false)
				{
					Owner->StopPolling();
					Owner->OnRequestFailed(HttpErrorReporterHelper(ResponseCode), Context);
				}
				// we can fire off another poll if we need to
				Owner->bPollInProgress = false;
			});
		ProgressRequest->ProcessRequest();
	}

	void FMetaHumanServiceRequestBase::StopPolling()
	{
		GEditor->GetTimerManager()->ClearTimer(PollTimerHandle);
	}

	void FMetaHumanServiceRequestBase::StartRequestPoll(float Timeout, FRequestContextBasePtr Context)
	{
		// the service request has been accepted but is still in progress, response can be polled for progress until it returns 302 and download link
		PollTime = Timeout;
		bool bTimeout = Timeout != 0.0f;

		TSharedPtr<FMetaHumanServiceRequestBase> Owner = AsShared();
		PollTimerDelegate.BindLambda([Owner, bTimeout, Context]()
			{
				if (bTimeout)
				{
					Owner->PollTime -= Owner->PollIntervalSeconds;
				}
				if (Owner->PollTime < 0.0f)
				{
					// timed out, stop further polling and signal the error
					Owner->PollTime = 0.0f;
					Owner->bPollInProgress = false;
					Owner->StopPolling();
					Owner->OnRequestFailed(EMetaHumanServiceRequestResult::Timeout, Context);
				}
				else if (!Owner->bPollInProgress)
				{
					Owner->bPollInProgress = true;
					Owner->CheckRequestStatus(Context);
				}
			});
		bPollInProgress = false;
		// start the timer to poll the result
		GEditor->GetTimerManager()->SetTimer(PollTimerHandle, PollTimerDelegate, PollIntervalSeconds, true);
	}
	
	void FMetaHumanServiceRequestBase::ExecuteRequestAsync(FRequestContextBasePtr Context)
	{
		TSharedPtr<IHttpRequest> HttpRequest = CreateRequest(Context);
		OnMetaHumanServiceRequestBeginDelegate.ExecuteIfBound();
		HttpRequest->ProcessRequest();
	}

	bool FMetaHumanServiceRequestBase::CacheAvailable() const
	{
		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();
		if (Settings->DdcPolicy != EMetaHumanCloudServicesDdcPolicy::NoCache)
		{
			using namespace UE::DerivedData;
			return (TryGetCache() != nullptr);
		}
		return false;
	}

	FSharedBuffer FMetaHumanServiceRequestBase::TryCacheFetch(const FString& CacheKeyString)
	{
		FSharedBuffer HighFrequencyDataBuffer;
		if ( CacheAvailable() )
		{
			// check the DDC for this texture data
			using namespace UE::DerivedData;
			if (ICache* Cache = TryGetCache())
			{
				const FValueId CacheKeyValueId = FValueId::FromName(CacheKeyString);

				FCacheKey CacheKey;
				static const TCHAR* MetaHumanCacheBucketName = TEXT("MetaHumanCloudServices");
				CacheKey.Bucket = FCacheBucket(MetaHumanCacheBucketName);
				CacheKey.Hash = FIoHash::HashBuffer(MakeMemoryView(FTCHARToUTF8(CacheKeyString)));

				ECachePolicy QueryPolicy = ECachePolicy::Query;
				const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();
				switch (Settings->DdcPolicy)
				{
				case EMetaHumanCloudServicesDdcPolicy::UseLocalDdc:
					QueryPolicy = ECachePolicy::QueryLocal;
					break;
				case EMetaHumanCloudServicesDdcPolicy::UseSharedDdc:
					QueryPolicy = ECachePolicy::QueryRemote;
					break;
				default:;
				}

				FCacheRecordPolicyBuilder PolicyBuilder(QueryPolicy);
				FCacheGetRequest Request;
				Request.Name = TEXT("MetaHumanTextureSynthesis"); //<TODO: this should ideally be something that can be traced back to the caller...
				Request.Key = CacheKey;
				Request.Policy = PolicyBuilder.Build();

				FRequestOwner GetRequestOwner(EPriority::Blocking);
				Cache->Get(MakeArrayView(&Request, 1), GetRequestOwner,
					[&HighFrequencyDataBuffer, &CacheKeyValueId](FCacheGetResponse&& Response)
					{
						if (Response.Status == EStatus::Ok)
						{
							const FCompressedBuffer& CompressedBuffer = Response.Record.GetValue(CacheKeyValueId).GetData();
							HighFrequencyDataBuffer = CompressedBuffer.Decompress();
						}
					});
				GetRequestOwner.Wait();
			}
		}
		return HighFrequencyDataBuffer;
	}
	
	void FMetaHumanServiceRequestBase::UpdateCacheAsync(const FString& CacheKeyString, FSharedString InRequestName, FSharedBuffer InOutSharedBuffer)
	{
		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();
		if (Settings->DdcPolicy != EMetaHumanCloudServicesDdcPolicy::NoCache)
		{
			using namespace UE::DerivedData;
			if (ICache* Cache = TryGetCache())
			{
				AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, [Cache, InOutSharedBuffer, CacheKeyString, InRequestName]()
					{
						const FValueId CacheKeyValueId = FValueId::FromName(CacheKeyString);
						FCacheKey CacheKey;
						CacheKey.Bucket = FCacheBucket(TEXT("MetaHumanCloudServices"));
						CacheKey.Hash = FIoHash::HashBuffer(MakeMemoryView(FTCHARToUTF8(CacheKeyString)));
						FCacheRecordBuilder RecordBuilder(CacheKey);
						FValue Value = FValue::Compress(InOutSharedBuffer);
						RecordBuilder.AddValue(CacheKeyValueId, Value);

						ECachePolicy StorePolicy = ECachePolicy::Default;
						FRequestOwner PutRequestOwner = FRequestOwner(EPriority::Normal);
						FCachePutRequest PutRequest = {
							InRequestName,
							RecordBuilder.Build(),
							StorePolicy
						};
						Cache->Put(MakeArrayView(&PutRequest, 1), PutRequestOwner,
							[CacheKeyString = CacheKeyString](FCachePutResponse&& Response)
							{
								if (Response.Status == EStatus::Ok)
								{
									//TOO Noisy?
									UE_LOGFMT(LogMetaHumanServiceClient, Display, "Cache updated for {CacheKey}", *CacheKeyString);
								}
							});
						PutRequestOwner.Wait();
					});
			}
		}
	}

	TSharedPtr<IHttpRequest> FMetaHumanServiceRequestBase::CreateRequest(FRequestContextBasePtr Context)
	{
		const TSharedRef<IHttpRequest> HttpRequest = CreateHttpRequest();
		// subclass builds payload (including URL) - if there are issues with the input it may abort
		if (!DoBuildRequest(HttpRequest, Context))
		{
			return {};
		}

		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();

		//NOTE: this has to be strongly bound
		TSharedPtr<FMetaHumanServiceRequestBase> Owner = AsShared();
		HttpRequest->OnProcessRequestComplete().BindLambda([Owner, Settings, Context](FHttpRequestPtr Request, FHttpResponsePtr Response, bool bCompletedOk)
			{
				int32 ResponseCode = bCompletedOk && Response ? Response->GetResponseCode() : -1;
				if (ResponseCode == EHttpResponseCodes::Ok)
				{
					// subclass handles unpacking payload and forwarding to user delegates
					Owner->OnRequestCompleted(Response->GetContent(), Context);
				}
				else if (ResponseCode == EHttpResponseCodes::Accepted)
				{
					// the service request has been accepted but is still in progress, response can be polled for progress until it returns 302 and download link
					Owner->PollUri = Response->GetHeader(TEXT("Location"));
					if (!Owner->PollUri.IsEmpty())
					{
						float Timeout = FCString::Atof(*Response->GetHeader(TEXT("Retry-After")));
						if (Timeout == 0.0f)
						{
							UE_LOG(LogMetaHumanServiceClient, Warning, TEXT("Service returned invalid timeout, using default"));
							Timeout = Settings->Timeout;
						}
						Owner->PollTimeout = Timeout;
						Owner->PollIntervalSeconds = Settings->InitialPollInterval;
						Owner->bPollResultReady = false;
						Owner->MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(0.25f);
						Owner->StartRequestPoll(Timeout, Context);
					}
					else
					{
						Owner->OnRequestFailed(EMetaHumanServiceRequestResult::ServerError, Context);
					}
				}
				else
				{
					EMetaHumanServiceRequestResult Result = HttpErrorReporterHelper(ResponseCode);
					if (Result == EMetaHumanServiceRequestResult::GatewayError || Result == EMetaHumanServiceRequestResult::Busy)
					{
						UE_LOG(LogMetaHumanServiceClient, Warning, TEXT("Got retriable error; Retry manager failed to intercept"));
					}
					Owner->OnRequestFailed(Result, Context);
				}
			});

		return HttpRequest;
	}
}

#undef LOCTEXT_NAMESPACE 
