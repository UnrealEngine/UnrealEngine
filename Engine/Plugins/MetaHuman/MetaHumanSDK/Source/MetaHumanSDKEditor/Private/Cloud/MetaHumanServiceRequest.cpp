// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cloud/MetaHumanServiceRequest.h"
#include "Cloud/MetaHumanCloudServicesSettings.h"
#include "MetaHumanCloudAuthenticationInternal.h"
#include "MetaHumanDdcUtils.h"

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
#include "Misc/Optional.h"
#include "Misc/ScopeLock.h"

#include "JsonDomBuilder.h"
#include "Editor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanServiceRequest)


#define LOCTEXT_NAMESPACE "MetaHumanServiceClient"
DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanServiceClient, Log, All)

namespace UE::MetaHuman
{
	struct FRequestContextBase::FImpl
	{
		FString PollUri;		
		TSharedPtr<FRequestContextBase> Outer;
		TSharedPtr<FMetaHumanServiceRequestBase> RequestOwner;

		FImpl() = default;
		~FImpl() = default;
		void CheckRequestStatus();
	};

	FRequestContextBase::FRequestContextBase()
	{
		BaseImpl = MakePimpl<FImpl>();
	}

	FRequestContextBase::FRequestContextBase(TSharedRef<FMetaHumanServiceRequestBase> Owner)
	{
		BaseImpl = MakePimpl<FImpl>();
		BaseImpl->RequestOwner = Owner;
	}

	namespace
	{		
		// we send all requests through the engine retry manager
		TSharedPtr<FHttpRetrySystem::FManager> RetryManager;
		TSet<int32> RetryCodes;	
	}

	namespace ServiceAuthentication
	{
		namespace
		{
			// State of one Initialise/Shutdown cycle. Callbacks hold a weak pointer to the environment that started them,
			// so a callback arriving after shutdown (or after a re-initialise) can't change the state of another environment
			class FAuthEnvironment
			{
			public:
				explicit FAuthEnvironment(TSharedPtr<TArray<uint8>> InNonProdData)
					: NonProdData(MoveTemp(InNonProdData))
				{
				}

				UE_NONCOPYABLE(FAuthEnvironment);


				// Callers work on a copy, so a concurrent shutdown can't release the client mid-call
				TSharedPtr<Authentication::FClient> GetClient() const
				{
					FScopeLock Lock(&ClientLock);
					return Client;
				}

				// Only one auth operation runs at a time; whoever starts one must end it with CompleteAuthOperation.
				// Returns the client (created on first use) to run the operation on, or null if it can't start.
				// Admission and client creation share the lock with Shutdown, so a client is never created after it.
				TSharedPtr<Authentication::FClient> TryBeginAuthOperation()
				{
					FScopeLock Lock(&ClientLock);
					bool bNotBusy = false;
					if (bShuttingDown || !bAuthBusy.compare_exchange_strong(bNotBusy, true))
					{
						return nullptr;
					}

					if (!Client.IsValid())
					{
						const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();
						const Authentication::EEosEnvironmentType EosEnvironmentType = (Settings->ServiceEnvironment == EMetaHumanCloudServiceEnvironment::GameDev ? Authentication::EEosEnvironmentType::GameDev : Authentication::EEosEnvironmentType::Prod);
						Client = Authentication::FClient::CreateClient(EosEnvironmentType, NonProdData ? NonProdData->GetData() : nullptr);
					}
					return Client;
				}

				void CompleteAuthOperation(bool bInLoggedIn)
				{
					bLoggedIn = bInLoggedIn;
					bAuthBusy = false;
				}

				bool IsAuthBusy() const
				{
					return bAuthBusy;
				}

				bool IsLoggedIn() const
				{
					return bLoggedIn;
				}

				bool IsShuttingDown() const
				{
					return bShuttingDown;
				}

				void Shutdown()
				{
					// Shut the client down outside the lock, it may wait on EOS
					TSharedPtr<Authentication::FClient> ClientToShutDown;
					{
						FScopeLock Lock(&ClientLock);
						bShuttingDown = true;
						ClientToShutDown = MoveTemp(Client);
					}

					if (bAuthBusy)
					{
						UE_LOGFMT(LogMetaHumanServiceClient, Warning, "Shutting down auth environment while authentication operation is in progress");
					}
					if (ClientToShutDown.IsValid())
					{
						ClientToShutDown->Shutdown();
					}
				}

			private:
				mutable FCriticalSection ClientLock;
				TSharedPtr<Authentication::FClient> Client;
				TSharedPtr<TArray<uint8>> NonProdData;
				std::atomic<bool> bLoggedIn = false;
				std::atomic<bool> bAuthBusy = false;
				std::atomic<bool> bShuttingDown = false;
			};

			FCriticalSection ActiveEnvironmentLock;
			TSharedPtr<FAuthEnvironment> ActiveEnvironment;

			TSharedPtr<FAuthEnvironment> GetActiveEnvironment()
			{
				FScopeLock Lock(&ActiveEnvironmentLock);
				return ActiveEnvironment;
			}

			TSharedRef<FAuthEnvironment> GetActiveEnvironmentChecked()
			{
				TSharedPtr<FAuthEnvironment> Environment = GetActiveEnvironment();
				check(Environment.IsValid());
				return Environment.ToSharedRef();
			}
		}

		void InitialiseAuthEnvironment(TSharedPtr<TArray<uint8>> NonProdData)
		{
			FScopeLock Lock(&ActiveEnvironmentLock);
			if (ActiveEnvironment.IsValid())
			{
				// ok to call multiple times for now
				return;
			}

			ActiveEnvironment = MakeShared<FAuthEnvironment>(MoveTemp(NonProdData));
		}

		void ShutdownAuthEnvironment()
		{
			TSharedPtr<FAuthEnvironment> Environment;
			{
				FScopeLock Lock(&ActiveEnvironmentLock);
				Environment = MoveTemp(ActiveEnvironment);
			}
			if (Environment.IsValid())
			{
				Environment->Shutdown();
			}
		}

		void CheckHasLoggedInUserAsync(FOnCheckHasLoggedInUserCompleteDelegate&& OnCheckHasLoggedInUserCompleteDelegate)
		{
			const TSharedRef<FAuthEnvironment> Environment = GetActiveEnvironmentChecked();
			const TWeakPtr<FAuthEnvironment> WeakEnvironment = Environment;

			if (const TSharedPtr<Authentication::FClient> AuthClient = Environment->TryBeginAuthOperation())
			{
				AuthClient->HasLoggedInUser(FOnCheckHasLoggedInUserCompleteDelegate::CreateLambda([WeakEnvironment, OnCheckHasLoggedInUserCompleteDelegate = MoveTemp(OnCheckHasLoggedInUserCompleteDelegate)](bool bUserLoggedIn, FString InUserId, FString InUserName)
					{
						if (const TSharedPtr<FAuthEnvironment> PinnedEnvironment = WeakEnvironment.Pin())
						{
							PinnedEnvironment->CompleteAuthOperation(bUserLoggedIn);
						}
						OnCheckHasLoggedInUserCompleteDelegate.ExecuteIfBound(bUserLoggedIn, InUserId, InUserName);
					}));
			}
			else
			{
				AsyncTask(ENamedThreads::Type::AnyBackgroundThreadNormalTask, [WeakEnvironment, OnCheckHasLoggedInUserCompleteDelegate = MoveTemp(OnCheckHasLoggedInUserCompleteDelegate)] () mutable
				{
					const TSharedPtr<FAuthEnvironment> PinnedEnvironment = WeakEnvironment.Pin();
					while (PinnedEnvironment.IsValid() && !PinnedEnvironment->IsShuttingDown() && PinnedEnvironment->IsAuthBusy())
					{
						FPlatformProcess::Sleep(0.75f);
					}
					if (PinnedEnvironment.IsValid() && !PinnedEnvironment->IsShuttingDown())
					{
						// move to the game task since most of the delegates for this deal with UI or Rendering in some form
						AsyncTask(ENamedThreads::Type::GameThread, [PinnedEnvironment, OnCheckHasLoggedInUserCompleteDelegate = MoveTemp(OnCheckHasLoggedInUserCompleteDelegate)]()
						{
							const TSharedPtr<Authentication::FClient> Client = PinnedEnvironment->GetClient();
							const FString AccountId = Client.IsValid() ? Client->GetLoggedInAccountId() : FString();
							const FString AccountUserName = Client.IsValid() ? Client->GetLoggedInAccountUserName() : FString();
							OnCheckHasLoggedInUserCompleteDelegate.ExecuteIfBound(PinnedEnvironment->IsLoggedIn(), AccountId, AccountUserName);
						});
					}
				});
			}
		}

		void LogoutFromAuthEnvironment(FOnLogoutCompleteDelegate&& OnLogoutCompleteDelegate)
		{
			const TSharedRef<FAuthEnvironment> Environment = GetActiveEnvironmentChecked();
			const TWeakPtr<FAuthEnvironment> WeakEnvironment = Environment;

			if (const TSharedPtr<Authentication::FClient> AuthClient = Environment->TryBeginAuthOperation())
			{
				AuthClient->LogoutAsync(Authentication::FOnLogoutCompleteDelegate::CreateLambda([WeakEnvironment, LogoutCompleteDelegate = MoveTemp(OnLogoutCompleteDelegate)](TSharedRef<Authentication::FClient> EosAuthClient)
					{
						if (const TSharedPtr<FAuthEnvironment> PinnedEnvironment = WeakEnvironment.Pin())
						{
							// Logout also completes when it failed, in which case the user keeps their previous state;
							// an Auth session alone (Connect login never completed) doesn't count as logged in
							PinnedEnvironment->CompleteAuthOperation(PinnedEnvironment->IsLoggedIn() && !EosAuthClient->GetLoggedInAccountId().IsEmpty());
						}
						LogoutCompleteDelegate.ExecuteIfBound();
					}));
			}
			else
			{
				// Another auth operation is in progress so nothing is logged out, but still complete so callers
				// don't wait forever; the user keeps their previous state
				OnLogoutCompleteDelegate.ExecuteIfBound();
			}
		}

		bool IsAccountLoggedIn(const FString& InAccountId)
		{
			if (InAccountId.IsEmpty())
			{
				return false;
			}

			const TSharedPtr<FAuthEnvironment> Environment = GetActiveEnvironment();
			const TSharedPtr<Authentication::FClient> Client = Environment.IsValid() ? Environment->GetClient() : nullptr;
			if (!Client.IsValid())
			{
				return false;
			}

			// Not gated on IsLoggedIn: that only becomes true once the Connect login completes too,
			// while the EOS Auth session (which needs logging out) exists as soon as Auth login succeeds
			return Client->GetLoggedInAccountId().Equals(InAccountId, ESearchCase::IgnoreCase);
		}

		void LoginToAuthEnvironment(FOnLoginCompleteDelegate&& OnLoginCompleteDelegate, FOnLoginFailedDelegate&& OnLoginFailedDelegate)
		{
			const TSharedRef<FAuthEnvironment> Environment = GetActiveEnvironmentChecked();
			const TWeakPtr<FAuthEnvironment> WeakEnvironment = Environment;

			if (Environment->IsLoggedIn())
			{
				const TSharedPtr<Authentication::FClient> LoggedInClient = Environment->GetClient();
				if (LoggedInClient.IsValid())
				{
					OnLoginCompleteDelegate.ExecuteIfBound(LoggedInClient->GetLoggedInAccountId());
				}
				else
				{
					OnLoginFailedDelegate.ExecuteIfBound();
				}
				return;
			}

			const TSharedPtr<Authentication::FClient> AuthClient = Environment->TryBeginAuthOperation();
			if (!AuthClient.IsValid())
			{
				// Another auth operation is in progress or the environment is shutting down
				OnLoginFailedDelegate.ExecuteIfBound();
				return;
			}

			// user is not logged in, we need to get a token before we can issue a request to whatever service we're dealing with
			AuthClient->LoginAsync(Authentication::FOnLoginCompleteDelegate::CreateLambda([WeakEnvironment, LoginCompleteDelegate = MoveTemp(OnLoginCompleteDelegate)](TSharedRef<Authentication::FClient> EosAuthClient)
				{
					if (const TSharedPtr<FAuthEnvironment> PinnedEnvironment = WeakEnvironment.Pin())
					{
						PinnedEnvironment->CompleteAuthOperation(true);
					}
					LoginCompleteDelegate.ExecuteIfBound(EosAuthClient->GetLoggedInAccountId());
				}),
			Authentication::FOnLoginFailedDelegate::CreateLambda([WeakEnvironment, LoginFailedDelegate = MoveTemp(OnLoginFailedDelegate)]()
				{
					if (const TSharedPtr<FAuthEnvironment> PinnedEnvironment = WeakEnvironment.Pin())
					{
						PinnedEnvironment->CompleteAuthOperation(false);
					}
					LoginFailedDelegate.ExecuteIfBound();
				}));
		}

		void SetAuthHeader(FHttpRequestPtr Request)
		{
			const TSharedPtr<FAuthEnvironment> Environment = GetActiveEnvironment();
			const TSharedPtr<Authentication::FClient> Client = Environment.IsValid() ? Environment->GetClient() : nullptr;

			bool bWasSet = false;
			if (Client.IsValid())
			{
				bWasSet = Client->SetAuthHeaderForUserBlocking(Request.ToSharedRef());
			}
			if (!bWasSet)
			{
				// force authentication by sending an invalid token
				Request->SetHeader(TEXT("Authorization"), TEXT("Bearer TOKEN"));
			}
		}

		void TickAuthClient()
		{
			// Nothing to tick until an auth operation has created the client
			if (const TSharedPtr<Authentication::FClient> AuthClient = GetActiveEnvironmentChecked()->GetClient())
			{
				AuthClient->Tick();
			}
		}
	}
	using namespace ServiceAuthentication;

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
			case EHttpResponseCodes::TooManyRequests:
				Result = EMetaHumanServiceRequestResult::Busy;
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
	
	void FRequestContextBase::FImpl::CheckRequestStatus()
	{
		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();
		const TSharedRef<IHttpRequest> ProgressRequest = CreateHttpRequest();
		ProgressRequest->SetURL(PollUri + TEXT("?waitSeconds=") + FString::FromInt(Settings->LongPollTimeout));	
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
								RequestOwner->MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(0.75f);
							}
							else if (Status.Equals(TEXT("FAILED")))
							{ 
								ResponseCode = 500;
							}

							if (EHttpResponseCodes::IsOk(ResponseCode))
							{
								// keep checking
								CheckRequestStatus();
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
					RequestOwner->OnRequestFailed(HttpErrorReporterHelper(ResponseCode), Outer);
				}
			});
		ProgressRequest->ProcessRequest();
	}

	
	void FMetaHumanServiceRequestBase::ExecuteRequestAsync(FRequestContextBasePtr Context)
	{
		// situations might occur where the request object is being destroyed when we get here through a lambda, so guard against it
		if (!DoesSharedInstanceExist())
		{
			return;
		}
		if (TSharedPtr<IHttpRequest> HttpRequest = CreateRequest(Context))
		{
			OnMetaHumanServiceRequestBeginDelegate.ExecuteIfBound();
			SetAuthHeader(HttpRequest);
			HttpRequest->ProcessRequest();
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
						Owner->MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(0.25f);
						Context->BaseImpl->CheckRequestStatus();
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

					const TSharedPtr<FAuthEnvironment> Environment = GetActiveEnvironment();
					if (!Environment.IsValid())
					{
						// auth environment already shut down, nothing can log in anymore
						Owner->OnRequestFailed(EMetaHumanServiceRequestResult::LoginFailed, Context);
						return;
					}
					const TWeakPtr<FAuthEnvironment> WeakEnvironment = Environment;

					if (const TSharedPtr<Authentication::FClient> AuthClient = Environment->TryBeginAuthOperation())
					{
						// user is not logged in, we need to get a token before we can issue a request to whatever service we're dealing with
						
						AuthClient->LoginAsync(Authentication::FOnLoginCompleteDelegate::CreateLambda([WeakEnvironment, Owner, Request](TSharedRef<Authentication::FClient> EosAuthClient)
							{
								const TSharedPtr<FAuthEnvironment> PinnedEnvironment = WeakEnvironment.Pin();
								if (!PinnedEnvironment.IsValid())
								{
									return;
								}
								PinnedEnvironment->CompleteAuthOperation(true);
								// the HTTP module is torn down before the task graph, so anything queued here can outlive it
								if (!PinnedEnvironment->IsShuttingDown() && !IsEngineExitRequested())
								{
									// re-issue the request with the auth token
									SetAuthHeader(Request);
									Request->ProcessRequest();
								}
							}),
							Authentication::FOnLoginFailedDelegate::CreateLambda([WeakEnvironment, Owner, Context]() {
								// clear the busy flag here rather than in the task below, which may never run
								if (const TSharedPtr<FAuthEnvironment> PinnedEnvironment = WeakEnvironment.Pin())
								{
									PinnedEnvironment->CompleteAuthOperation(false);
								}
								AsyncTask(ENamedThreads::GameThread, [Owner, Context]()
									{
										Owner->OnRequestFailed(EMetaHumanServiceRequestResult::LoginFailed, Context);
									});
							}));
					}
					else
					{
						// some other task is handling authentication so in the meantime we'll just hang around waiting until it's done
						const auto StartWaitTime = FPlatformTime::Seconds();
						AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, [WeakEnvironment, Owner, Request, Context, EndWaitTime = StartWaitTime + Settings->AuthTimeout, AuthPollInterval = Settings->AuthPollInterval]()
							{
								const TSharedPtr<FAuthEnvironment> PinnedEnvironment = WeakEnvironment.Pin();
								if (!PinnedEnvironment.IsValid())
								{
									return;
								}
								while (!PinnedEnvironment->IsShuttingDown() && !IsEngineExitRequested() && PinnedEnvironment->IsAuthBusy() && FPlatformTime::Seconds() < EndWaitTime)
								{
									// authentication is measured in seconds, so 1/2 second is a reasonable interval to wait between checks
									FPlatformProcess::Sleep(AuthPollInterval);
								}
								if (!PinnedEnvironment->IsShuttingDown() && !IsEngineExitRequested())
								{
									if (!PinnedEnvironment->IsAuthBusy())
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
								}
								// else shutting down
							});
					}
				}
				else
				{
					EMetaHumanServiceRequestResult Result = HttpErrorReporterHelper(ResponseCode);
					if (Result == EMetaHumanServiceRequestResult::GatewayError || Result == EMetaHumanServiceRequestResult::Busy)
					{
						UE_LOGFMT(LogMetaHumanServiceClient, Warning, "Got retriable error; Retry manager failed to intercept");
					}
					Owner->OnRequestFailed(Result, Context);
				}
			}
		);

		return HttpRequest;
	}
	
}

#undef LOCTEXT_NAMESPACE 
