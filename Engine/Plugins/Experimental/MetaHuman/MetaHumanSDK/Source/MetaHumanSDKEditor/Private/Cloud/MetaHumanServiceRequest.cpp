// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cloud/MetaHumanServiceRequest.h"
#include "Cloud/MetaHumanCloudServicesSettings.h"
#include "MetaHumanCloudAuthenticationInternal.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "HttpRetrySystem.h"

#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"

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
#define METAHUMAN_CLOUD_ENABLE_AUTHENTICATION 0

namespace UE::MetaHuman
{
	struct FRequestContextBase::FImpl
	{
		FTimerHandle PollTimerHandle;
		FTimerDelegate PollTimerDelegate;
		FString PollUri;
		float PollIntervalSeconds = 1.0f;
		float PollTimeout = 1.0f;
		float PollTime = 5.0f;
		bool bPollInProgress = false;
		bool bPollResultReady = false;
		TSharedPtr<FRequestContextBase> Outer;
		TSharedPtr<FMetaHumanServiceRequestBase> RequestOwner;

		FImpl() = default;
		~FImpl()
		{
			if (bPollInProgress)
			{
				StopPolling();
			}
		}

		void StartRequestPoll(float Timeout)
		{
			// the service request has been accepted but is still in progress, response can be polled for progress until it returns 302 and download link
			PollTime = Timeout;
			bool bTimeout = Timeout != 0.0f;

			PollTimerDelegate.BindLambda([this, bTimeout]()
				{
					if (bTimeout)
					{
						PollTime -= PollIntervalSeconds;
					}
					if (PollTime < 0.0f)
					{
						// timed out, stop further polling and signal the error
						PollTime = 0.0f;
						bPollInProgress = false;
						StopPolling();
						RequestOwner->OnRequestFailed(EMetaHumanServiceRequestResult::Timeout, Outer);
					}
					else if (!bPollInProgress)
					{
						bPollInProgress = true;
						CheckRequestStatus();
					}
				});
			bPollInProgress = false;
			// start the timer to poll the result
			GEditor->GetTimerManager()->SetTimer(PollTimerHandle, PollTimerDelegate, PollIntervalSeconds, true);
		}

		void CheckRequestStatus();
		void StopPolling()
		{
			GEditor->GetTimerManager()->ClearTimer(PollTimerHandle);
		}
	};

	FRequestContextBase::FRequestContextBase()
	{
		BaseImpl = MakePimpl<FImpl>();
	}

	namespace
	{
		TAtomic<bool> bAuthenticationInProgress = false;
		// we send all requests through the engine retry manager
		TSharedPtr<FHttpRetrySystem::FManager> RetryManager;
		TSet<int32> RetryCodes;

		TSharedPtr<Authentication::FClient> AuthClient;
		TSharedPtr<TArray<uint8>> InternalNonProdData;
		Authentication::EEosEnvironmentType EosEnvironmentType = Authentication::EEosEnvironmentType::Prod;		
	}

	void SetAuthHeader(FHttpRequestPtr Request)
	{
		if (AuthClient.IsValid())
		{
			AuthClient->SetAuthHeaderForUserBlocking(Request.ToSharedRef());
		}
#if METAHUMAN_CLOUD_ENABLE_AUTHENTICATION
		else
		{
			// force authentication by sending an invalid token
			Request->SetHeader(TEXT("Authorization"), TEXT("Bearer TOKEN"));
		}
#endif
	}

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

	void FMetaHumanServiceRequestBase::InitialiseAuthEnvironment(Authentication::EEosEnvironmentType EnvironmentType, TSharedPtr<TArray<uint8>> NonProdData)
	{
		EosEnvironmentType = EnvironmentType;
		InternalNonProdData = NonProdData;
	}

	void FMetaHumanServiceRequestBase::LogoutFromAuthEnvironment()
	{
		if (AuthClient.IsValid())
		{
			AuthClient->LogoutAsync(Authentication::FOnLogoutCompleteDelegate::CreateLambda([](TSharedRef<Authentication::FClient>) 
				{
					UE_LOGFMT(LogMetaHumanServiceClient, Display, "Logged out user from MetaHuman services");
				}));
		}
	}

	void FRequestContextBase::FImpl::CheckRequestStatus()
	{
		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();

		const TSharedRef<IHttpRequest> ProgressRequest = CreateHttpRequest();
		ProgressRequest->SetURL(PollUri);
		ProgressRequest->SetVerb("GET");
		ProgressRequest->SetHeader("Content-Type", TEXT("application/json"));
		SetAuthHeader(ProgressRequest);

		ProgressRequest->OnProcessRequestComplete().BindLambda([this, Settings](FHttpRequestPtr Request, FHttpResponsePtr Response, bool bCompletedOk)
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
						StopPolling();
						// give a kick to the progress reporter 
						RequestOwner->MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(1.0f);
						RequestOwner->OnRequestCompleted(Response->GetContent(), Outer);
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
								RequestOwner->MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(0.5f);
							}
							else if (Status.Equals(TEXT("RUNNING")))
							{
								if (!bPollResultReady)
								{
									RequestOwner->MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(0.75f);
									bPollResultReady = true;
									StopPolling();
									// trigger the handler at 1 second intervals from now on to get the results as soon as possible
									PollIntervalSeconds = Settings->RetryPollInterval;
									// pass in a timeout of 0 so we don't try to time out in this stage
									StartRequestPoll(0.0f);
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

				if (EHttpResponseCodes::IsOk(ResponseCode) == false)
				{
					StopPolling();
					RequestOwner->OnRequestFailed(HttpErrorReporterHelper(ResponseCode), Outer);
				}
				// we can fire off another poll if we need to
				bPollInProgress = false;
			});
		ProgressRequest->ProcessRequest();
	}

	
	void FMetaHumanServiceRequestBase::ExecuteRequestAsync(FRequestContextBasePtr Context)
	{
		TSharedPtr<IHttpRequest> HttpRequest = CreateRequest(Context);
		OnMetaHumanServiceRequestBeginDelegate.ExecuteIfBound();
		SetAuthHeader(HttpRequest);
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
				Request.Name = TEXT("MetaHumanServiceRequest");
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
						Cache->Put(MakeArrayView(&PutRequest, 1), PutRequestOwner, [](FCachePutResponse&& Response) {});
						PutRequestOwner.Wait();
					});
			}
		}
	}

	TSharedPtr<IHttpRequest> FMetaHumanServiceRequestBase::CreateRequest(FRequestContextBasePtr Context)
	{
		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();
		const TSharedRef<IHttpRequest> HttpRequest = CreateHttpRequest();

		{
			// Set up the context (or create one) with the information we need for polling etc.
			if (!Context.IsValid())
			{
				// we always need a context even if the caller doesn't
				Context = MakeShared<FRequestContextBase>();
			}
			Context->BaseImpl->Outer = Context;
			Context->BaseImpl->PollIntervalSeconds = Settings->InitialPollInterval;
			Context->BaseImpl->RequestOwner = AsShared();
		}

		// subclass builds payload (including URL) - if there are issues with the input it may abort
		if (!DoBuildRequest(HttpRequest, Context))
		{
			return {};
		}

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
					Context->BaseImpl->PollUri = Response->GetHeader(TEXT("Location"));
					if (!Context->BaseImpl->PollUri.IsEmpty())
					{
						float Timeout = FCString::Atof(*Response->GetHeader(TEXT("Retry-After")));
						if (Timeout == 0.0f)
						{
							UE_LOGFMT(LogMetaHumanServiceClient, Warning, "Service returned invalid timeout, using default");
							Timeout = Settings->Timeout;
						}
						Context->BaseImpl->RequestOwner = Owner;
						Context->BaseImpl->PollTimeout = Timeout;
						Context->BaseImpl->PollIntervalSeconds = Settings->InitialPollInterval;
						Context->BaseImpl->bPollResultReady = false;
						Owner->MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(0.25f);
						Context->BaseImpl->StartRequestPoll(Timeout);
					}
					else
					{
						Owner->OnRequestFailed(EMetaHumanServiceRequestResult::ServerError, Context);
					}
				}
				else if (ResponseCode == EHttpResponseCodes::Denied)
				{
					/////////////////////////////////////////////////////////////////////////////////////////////
					// authenticate or wait for another task to do it

					bool bNotAuthenticating = false;
					if (bAuthenticationInProgress.CompareExchange(bNotAuthenticating, true))
					{
						// user is not logged in, we need to get a token before we can issue a request to whatever service we're dealing with
						if (!AuthClient.IsValid())
						{
							AuthClient = Authentication::FClient::CreateClient(EosEnvironmentType, InternalNonProdData ? InternalNonProdData->GetData() : nullptr);
						}
						AuthClient->LoginAsync(Authentication::FOnLoginCompleteDelegate::CreateLambda([Owner, Request](TSharedRef<Authentication::FClient> EosAuthClient)
							{
								bAuthenticationInProgress.Store(false);
								// re-issue the request with the auth token
								SetAuthHeader(Request);
								Request->ProcessRequest();
							}),
							Authentication::FOnLoginFailedDelegate::CreateLambda([Owner, Context]() {
								AsyncTask(ENamedThreads::GameThread, [Owner, Context]()
									{
										bAuthenticationInProgress.Store(false);
										Owner->OnRequestFailed(EMetaHumanServiceRequestResult::LoginFailed, Context);
									});
							}));
					}
					else
					{
						// some other task is handling authentication so in the meantime we'll just hang around waiting until it's done
						const auto StartWaitTime = FPlatformTime::Seconds();
						AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, [Owner, Request, Context, EndWaitTime = StartWaitTime + Settings->AuthTimeout, AuthPollInterval = Settings->AuthPollInterval]()
							{
								while (bAuthenticationInProgress.Load() && FPlatformTime::Seconds() < EndWaitTime)
								{
									// authentication is measured in seconds, so 1/2 second is a reasonable interval to wait between checks
									FPlatformProcess::Sleep(AuthPollInterval);
								}
								if (!bAuthenticationInProgress.Load())
								{
									// if we've not timed out we can try again and re-issue the request (the token is probably valid)
									SetAuthHeader(Request);
									Request->ProcessRequest();
								}
								else
								{
									// timed out
									AsyncTask(ENamedThreads::GameThread, [Owner, Context]()
										{
											// make sure the caller can take some action
											Owner->OnRequestFailed(EMetaHumanServiceRequestResult::Timeout, Context);
										});
								}
							});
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
