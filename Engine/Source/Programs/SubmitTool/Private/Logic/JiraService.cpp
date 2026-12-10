// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JiraService.h"
#include "GenericPlatform/GenericPlatformProcess.h"
#include "HAL/PlatformMisc.h"
#include "Logic/Services/Interfaces/IDialogService.h"
#include "Logging/SubmitToolLog.h"
#include "SubmitToolCoreUtils.h"
#include "Logic/Services/Interfaces/ITagService.h"
#include "Logic/Services/Interfaces/IPreflightService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"

#include "HttpModule.h"
#include "PlatformHttp.h"
#include "String/LexFromString.h"
#include "Interfaces/IHttpResponse.h"
#include "Json.h"
#include "Modules/ModuleManager.h"
#include "Parameters/SubmitToolParameters.h"
#include "JsonObjectConverter.h"
#include "Configuration/Configuration.h"

namespace
{
	FString MakeOAuthState()
	{
		uint8 StateBytes[16];
		FPlatformMisc::GetSecureRandomBytes(StateBytes, sizeof(StateBytes));
		return BytesToHex(StateBytes, sizeof(StateBytes));
	}
}


FJiraService::FJiraService(const FJiraParameters& InJiraSettings, const int32 InMaxResults, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider) :
	Definition(InJiraSettings),
	MaxResults(InMaxResults),
	ServiceProvider(InServiceProvider)
{
	OAuthState = MakeOAuthState();

	bLastBroadcastCredentialsState = CanQuery();
	if(!Definition.ServerAddress.IsEmpty())
	{
		LoadJiraIssues();
		const TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
		const TSharedPtr<ICredentialsService> CredentialsService = Provider.IsValid() ? Provider->GetService<ICredentialsService>() : nullptr;
		if (CredentialsService.IsValid() && CredentialsService->HasJiraCredentials())
		{
			FetchJiraTickets(true, true);
		}
	}
}

FJiraService::~FJiraService()
{
	if(JiraRequest.IsValid())
	{
		// The completion lambda captures raw this.
		JiraRequest->OnProcessRequestComplete().Unbind();
		JiraRequest->CancelRequest();
	}
	OnJiraIssuesRetrievedCallback.Unbind();
}

void FJiraService::ObtainOAuth(FOnJiraLoginComplete InCallback)
{
	if (!Definition.OAuthClientId.IsEmpty())
	{
		// A login already pending still re-opens the consent page: the user may have closed the first one.
		OAuthWaiters.Add(MoveTemp(InCallback));
		if (!HttpServerListener.IsValid() || !HttpServerListener->IsListening())
		{
			HttpServerListener = MakeUnique<FHttpServerListener>(TEXT("/submittool/code"), EHttpServerRequestVerbs::VERB_GET, 8451, FHttpRequestHandler::CreateLambda([this](const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
			{
				bool bStateMatched = false;
				OnComplete(MakeOAuthCallbackResponse(Request, OAuthState, bStateMatched));

				if (!bStateMatched)
				{
					// Not ours, but already answered; pending logins keep waiting.
					UE_LOGF(LogSubmitTool, Warning, "Ignored a Jira OAuth redirect without this login's state.");
					return true;
				}

				// Consumed: a reload or a second tab of this attempt now gets the expired-link page.
				OAuthState = MakeOAuthState();

				if (Request.QueryParams.Contains(TEXT("code")))
				{
					AuthCode = Request.QueryParams[TEXT("code")];
					UE_LOGF(LogSubmitToolDebug, Log, "Retrieved Jira Auth Code");
					// The exchange answers only the callers waiting so far; later ones wait for their own consent.
					ExchangeOAuthCode(MoveTemp(OAuthWaiters));
				}
				else
				{
					UE_LOGF(LogSubmitTool, Error, "Could not obtain Authorization code from Atlassian.");
					CompleteOAuth(MoveTemp(OAuthWaiters), false, TEXT("Atlassian returned no authorization code (was the consent declined?)"));
				}

				return true;
			}));

			if(!HttpServerListener->StartListening())
			{
				CompleteOAuth(MoveTemp(OAuthWaiters), false, TEXT("could not listen on 127.0.0.1:8451 (another SubmitTool, or an earlier -jira-login still waiting?)"));
				return;
			}
		}

		FPlatformProcess::LaunchURL(*BuildAuthorizeUrl(), nullptr, nullptr);
		UE_LOGF(LogSubmitToolDebug, Log, "Sending OAuth request for code");
	}
}

FString FJiraService::BuildAuthorizeUrl() const
{
	return FString::Format(TEXT("https://auth.atlassian.com/authorize?audience=api.atlassian.com&client_id={0}&scope=offline_access%20read%3Ajira-work%20read%3Ajira-user&redirect_uri=http%3A%2F%2F127.0.0.1%3A8451%2Fsubmittool%2Fcode&state={1}&response_type=code&prompt=consent"), { Definition.OAuthClientId, OAuthState });
}

TUniquePtr<FHttpServerResponse> FJiraService::MakeOAuthCallbackResponse(const FHttpServerRequest& InRequest, const FString& InExpectedState, bool& bOutStateMatched)
{
	const FString* State = InRequest.QueryParams.Find(TEXT("state"));
	bOutStateMatched = State != nullptr && State->Equals(InExpectedState);
	const bool bHasCode = InRequest.QueryParams.Contains(TEXT("code"));

	const TCHAR* Body = TEXT("<html><body><h2>Expired login link</h2><p>This login link is from an earlier attempt; use the latest one.</p></body></html>");
	if (bOutStateMatched)
	{
		Body = bHasCode
			? TEXT("<html><body><h2>Authentication received</h2><p>You can return to the application.</p></body></html>")
			: TEXT("<html><body><h2>Login not completed</h2><p>Atlassian returned no authorization code. Return to the application to try again.</p></body></html>");
	}

	TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(FString(Body), TEXT("text/html; charset=utf-8"));
	Response->Code = bOutStateMatched && bHasCode ? EHttpServerResponseCodes::Ok : EHttpServerResponseCodes::BadRequest;
	return Response;
}

bool FJiraService::FetchJiraTickets(bool InForce, bool bInFailSilently)
{
	TSharedPtr<ICredentialsService> CredentialsService = ServiceProvider.Pin()->GetService<ICredentialsService>();
	if(CredentialsService->HasJiraCredentials() && !Definition.ServerAddress.IsEmpty() && !Definition.bDisableJira)
	{
		if (InForce || JiraIssues.Num() == 0)
		{
			QueryIssues(bInFailSilently);
			return true;
		}
	}

	return false;
}

void FJiraService::Reset()
{
	JiraIssues.Reset();
}

bool FJiraService::QueryIssues(bool bInFailSilently, bool bAllowTokenRefresh, const FString& InPageCursor, TSharedPtr<FIssuePages> InPages)
{
	TSharedPtr<ICredentialsService> CredentialsService = ServiceProvider.Pin()->GetService<ICredentialsService>();
	if(JiraRequest.IsValid() || Definition.bDisableJira || !CredentialsService->HasJiraCredentials())
	{
		return false;
	}

	FHttpModule& HttpModule = FModuleManager::GetModuleChecked<FHttpModule>("HTTP");
	JiraRequest = HttpModule.Get().CreateRequest();

	TSharedRef<FIssuePages> Pages = InPages.IsValid() ? InPages.ToSharedRef() : MakeShared<FIssuePages>();
	if (!InPages.IsValid())
	{
		Pages->Account = GetFetchAccount();
	}
	JiraRequest->OnProcessRequestComplete().BindLambda([this, bInFailSilently, bAllowTokenRefresh, InPageCursor, Pages](FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded) { QueryIssues_HttpRequestComplete(HttpRequest, HttpResponse, bSucceeded, bInFailSilently, bAllowTokenRefresh, InPageCursor, Pages); });

	// Newest first: capped fetches keep recent issues.
	FString Url;
	if (Definition.OAuthClientId.IsEmpty())
	{
		Url = FString::Format(TEXT("https://{0}/rest/api/2/search?maxResults={1}&jql=assignee={2}%20ORDER%20BY%20created%20DESC"), { Definition.ServerAddress, this->MaxResults, CredentialsService->GetUsername()});
		if (!InPageCursor.IsEmpty())
		{
			Url += TEXT("&startAt=") + InPageCursor;
		}
		JiraRequest->SetHeader(TEXT("Authorization"), TEXT("Basic ") + CredentialsService->GetEncodedLoginString());
	}
	else
	{
		Url = FString::Format(TEXT("https://api.atlassian.com/ex/jira/{0}/rest/api/2/search/jql?maxResults={1}&jql=assignee%20%3D%20currentUser%28%29%20%20AND%20type%20IN%20(Bug%2C%20Task%2C%20SubTask)%20ORDER%20BY%20created%20DESC&fields=key,description,summary,priority,status,issuetype,created"), { Definition.CloudID, MaxResults });
		if (!InPageCursor.IsEmpty())
		{
			Url += TEXT("&nextPageToken=") + FPlatformHttp::UrlEncode(InPageCursor);
		}
		JiraRequest->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + CredentialsService->GetJiraToken()->Access_Token);
	}

	JiraRequest->SetURL(Url);
	JiraRequest->SetVerb(TEXT("GET"));
	bOngoingRequest = true;
	UE_LOGF(LogSubmitToolDebug, Log, "Sending Jira request for tickets");
	JiraRequest->ProcessRequest();
	return true;
}

void FJiraService::QueryIssues_HttpRequestComplete(FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded, bool bFailSilently, bool bAllowTokenRefresh, const FString& InPageCursor, const TSharedRef<FIssuePages>& InPages)
{
	JiraRequest = nullptr;
	bOngoingRequest = false;
	TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	if (!Provider)
	{
		return;
	}
	TSharedPtr<ICredentialsService> CredentialsService = Provider->GetService<ICredentialsService>();

	if (!InPages->Account.Equals(GetFetchAccount()))
	{
		UE_LOGF(LogSubmitTool, Log, "Jira login changed during the issues fetch; fetching again for the new login.");
		if (!QueryIssues(bFailSilently))
		{
			OnJiraIssuesRetrievedCallback.ExecuteIfBound(CanQuery());
		}
		return;
	}

	if (!bSucceeded)
	{
		UE_LOGF(LogSubmitToolDebug, Error, "Unable to retrieve JIRA issues at the moment.");
		OnJiraIssuesRetrievedCallback.ExecuteIfBound(!InPageCursor.IsEmpty() && CanQuery());
		return;
	}

	if (HttpResponse.IsValid())
	{
		if (EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()))
		{
			UE_LOGF(LogSubmitToolDebug, Log, "Successfully connected to Jira");

			FString ResponseStr = HttpResponse->GetContentAsString();

			TSharedPtr<FJsonObject> RootJsonObject;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResponseStr);
			FJsonSerializer::Deserialize(Reader, RootJsonObject);

			bool bPageParsed = false;
			if (RootJsonObject.IsValid())
			{
				const TArray<TSharedPtr<FJsonValue>>* Issues;
				if (RootJsonObject->TryGetArrayField(TEXT("issues"), Issues))
				{
					UE_LOGF(LogSubmitToolDebug, Log, "Retrieved %d issues for username %ls", Issues->Num(), *CredentialsService->GetUsername());

					bPageParsed = true;
					++InPages->PageCount;

					for (const TSharedPtr<FJsonValue>& ArrVal : *Issues)
					{
						if (!ArrVal.IsValid())
						{
							continue;
						}

						const TSharedPtr<FJsonObject>* IssueObject;
						if (ArrVal->TryGetObject(IssueObject))
						{
							FJiraIssue Issue;
							if(ParseIssue(*IssueObject, Definition.ServerAddress, Issue))
							{
								if (!InPages->Issues.Contains(Issue.Key))
								{
									InPages->Issues.Add(Issue.Key, Issue);
								}
							}
							else
							{
								FString StringValue;
								TSharedRef<TJsonWriter<TCHAR>> JsonWriter = TJsonWriterFactory<>::Create(&StringValue);
								FJsonSerializer::Serialize(IssueObject->ToSharedRef(), JsonWriter);
								UE_LOGF(LogSubmitToolDebug, Log, "Failed to parse issue %ls", *StringValue);
							}
						}
						else
						{
							UE_LOGF(LogSubmitToolDebug, Log, "Failed to parse issue object");
						}
					}

					constexpr int32 MaxIssuePages = 20;
					FString NextPageCursor;
					if (TryGetNextPageCursor(RootJsonObject, Issues->Num(), NextPageCursor))
					{
						if (InPages->PageCount >= MaxIssuePages)
						{
							UE_LOGF(LogSubmitTool, Warning, "Stopped fetching Jira issues after %d pages, only the %d most recent are listed.", InPages->PageCount, InPages->Issues.Num());
						}
						else if (QueryIssues(bFailSilently, /*bAllowTokenRefresh=*/true, NextPageCursor, InPages))
						{
							return;
						}
						else
						{
							UE_LOGF(LogSubmitTool, Warning, "Could not request the next page of Jira issues; keeping the previous list.");
							OnJiraIssuesRetrievedCallback.ExecuteIfBound(CanQuery());
							return;
						}
					}

					JiraIssues = MoveTemp(InPages->Issues);
					SaveJiraIssues();
					BroadcastCredentialsStateIfChanged();
				}
			}

			if (!bPageParsed && !InPageCursor.IsEmpty())
			{
				UE_LOGF(LogSubmitTool, Warning, "Could not parse a page of Jira issues; keeping the previous list.");
				OnJiraIssuesRetrievedCallback.ExecuteIfBound(CanQuery());
				return;
			}
		}
		else
		{
			if (HttpResponse->GetResponseCode() == EHttpResponseCodes::Denied && !Definition.OAuthClientId.IsEmpty() && bAllowTokenRefresh)
			{
				UE_LOGF(LogSubmitToolDebug, Log, "Jira access token expired (401), attempting token refresh.");
				RequestTokenRefresh([this, bFailSilently, InPageCursor, InPages](bool bRefreshSucceeded)
				{
					if (bRefreshSucceeded)
					{
						// A fetch started during the refresh owns JiraRequest and reports for itself.
						if (!QueryIssues(bFailSilently, /*bAllowTokenRefresh=*/false, InPageCursor, InPages) && !JiraRequest.IsValid())
						{
							OnJiraIssuesRetrievedCallback.ExecuteIfBound(CanQuery());
						}
					}
					else
					{
						UE_LOGF(LogSubmitTool, Error, "Jira token refresh failed, re-authentication required.");
						InvalidateCredentials();
						OnJiraIssuesRetrievedCallback.ExecuteIfBound(false);
					}
				});
				return;
			}

			if (HttpResponse->GetResponseCode() == EHttpResponseCodes::TooManyRequests)
			{
				UE_LOGF(LogSubmitTool, Warning, "Jira request rate limited (429), please try again later.");
				OnJiraIssuesRetrievedCallback.ExecuteIfBound(!InPageCursor.IsEmpty() && CanQuery());
				return;
			}

			if (bFailSilently)
			{
				UE_LOGF(LogSubmitToolDebug, Error, "Suppressed Log: Jira Request failed with error code %d, please make sure you're logging with the right credentials. if your Okta password expired recently, make sure you log into JIRA via browser at least once.", HttpResponse->GetResponseCode());
			}
			else
			{
				UE_LOGF(LogSubmitTool, Error, "Jira Request failed with error code %d, please make sure you're logging with the right credentials. if your Okta password expired recently, make sure you log into JIRA via browser at least once.", HttpResponse->GetResponseCode());
			}
			// Except a 401, a later page failing keeps the credentials and the previous list.
			if (!InPageCursor.IsEmpty() && HttpResponse->GetResponseCode() != EHttpResponseCodes::Denied)
			{
				OnJiraIssuesRetrievedCallback.ExecuteIfBound(CanQuery());
				return;
			}
			CredentialsService->InvalidateCredentials();
			bLastBroadcastCredentialsState = false; // not broadcast (server error), but the next successful reconnect must be
		}
	}

	OnJiraIssuesRetrievedCallback.ExecuteIfBound(HttpResponse.IsValid() && EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()));
}

bool FJiraService::ParseIssue(const TSharedPtr<FJsonObject>& InJsonObject, const FString& InServerAddress, FJiraIssue& OutJiraIssue)
{
	if(InJsonObject.IsValid())
	{
		FString Key{ "" };
		FString Summary{ "" };
		FString Description{ "" };
		FString PriorityName{ "" };
		FString StatusName{ "" };
		FString StatusCategoryKey{ "" };
		FString IssueTypeName{ "" };

		InJsonObject->TryGetStringField(TEXT("key"), Key);

		const TSharedPtr<FJsonObject>* FieldsObject;
		if(InJsonObject->TryGetObjectField(TEXT("fields"), FieldsObject))
		{
			if(FieldsObject->IsValid())
			{
				FieldsObject->Get()->TryGetStringField(TEXT("description"), Description);
				FieldsObject->Get()->TryGetStringField(TEXT("summary"), Summary);

				const TSharedPtr<FJsonObject>* PriorityObject;
				if(FieldsObject->Get()->TryGetObjectField(TEXT("priority"), PriorityObject))
				{
					if(PriorityObject->IsValid())
					{
						PriorityObject->Get()->TryGetStringField(TEXT("name"), PriorityName);
					}
				}

				const TSharedPtr<FJsonObject>* StatusObject;
				if(FieldsObject->Get()->TryGetObjectField(TEXT("status"), StatusObject))
				{
					if(StatusObject->IsValid())
					{
						StatusObject->Get()->TryGetStringField(TEXT("name"), StatusName);

						const TSharedPtr<FJsonObject>* StatusCategoryObject;
						if(StatusObject->Get()->TryGetObjectField(TEXT("statusCategory"), StatusCategoryObject))
						{
							if(StatusCategoryObject->IsValid())
							{
								StatusCategoryObject->Get()->TryGetStringField(TEXT("key"), StatusCategoryKey);
							}
						}
					}
				}

				const TSharedPtr<FJsonObject>* IssueTypeObject;
				if(FieldsObject->Get()->TryGetObjectField(TEXT("issuetype"), IssueTypeObject))
				{
					if(IssueTypeObject->IsValid())
					{
						IssueTypeObject->Get()->TryGetStringField(TEXT("name"), IssueTypeName);
					}
				}
			}
		}

		if(!Key.IsEmpty())
		{
			const FString Link = TEXT("https://") + InServerAddress + TEXT("/browse/") + Key;
			OutJiraIssue = FJiraIssue(Key, Summary, Link, Description, PriorityName, StatusName, StatusCategoryKey, IssueTypeName);
			return true;
		}
	}
	return false;
}

constexpr int JiraIssuesDatVersion = 2;
void FJiraService::SaveJiraIssues() const
{
	FArchive* File = IFileManager::Get().CreateFileWriter(*GetJiraIssuesFilepath(), EFileWrite::FILEWRITE_EvenIfReadOnly);

	if (File != nullptr)
	{
		int32 Version = JiraIssuesDatVersion;
		*File << Version;

		int32 Size = this->JiraIssues.Num();
		*File << Size;

		for (TPair<FString, FJiraIssue> Issue : this->JiraIssues)
		{
			FJiraIssue::StaticStruct()->SerializeBin(*File, &Issue.Value);
		}

		File->Close();
		delete File;
		File = nullptr;
	}
	else
	{
		UE_LOGF(LogSubmitTool, Warning, "Could not create file '%ls'.", *GetJiraIssuesFilepath());
	}
}

void FJiraService::LoadJiraIssues()
{
	// do not load the issues if there is no credentials
	if (!ServiceProvider.Pin()->GetService<ICredentialsService>()->HasJiraCredentials())
	{
		return;
	}

	if (IFileManager::Get().FileExists(*GetJiraIssuesFilepath()))
	{
		FArchive* File = IFileManager::Get().CreateFileReader(*GetJiraIssuesFilepath());

		if (File != nullptr)
		{
			this->JiraIssues.Reset();

			int32 Version;
			*File << Version;

			// Check Versions here
			if (Version != JiraIssuesDatVersion)
			{
				UE_LOGF(LogSubmitToolDebug, Warning, "Unexpected Jira Issues Version, aborting issues loading.");
				File->Close();
				delete File;
				File = nullptr;
				return;
			}

			int32 Size = 0;
			*File << Size;

			for (int32 Idx = 0; Idx < Size; Idx++)
			{
				FJiraIssue Issue;
				FJiraIssue::StaticStruct()->SerializeBin(*File, &Issue);

				if (!this->JiraIssues.Contains(Issue.Key))
				{
					this->JiraIssues.Add(Issue.Key, Issue);
				}
			}

			File->Close();
			delete File;
			File = nullptr;
		}
		else
		{
			UE_LOGF(LogSubmitTool, Warning, "Could not read file '%ls'.", *GetJiraIssuesFilepath());
		}
	}
	else
	{
		UE_LOGF(LogSubmitToolDebug, Log, "File %ls does not exists, no issues loaded", *GetJiraIssuesFilepath())
	}
}

void FJiraService::ExchangeOAuthCode(TArray<FOnJiraLoginComplete> InWaiters)
{
	FHttpModule& HttpModule = FModuleManager::LoadModuleChecked<FHttpModule>("HTTP");
	FHttpRequestRef HttpRequest = HttpModule.Get().CreateRequest();

	HttpRequest->SetURL(TEXT("https://auth.atlassian.com/oauth/token"));

	HttpRequest->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	HttpRequest->SetVerb(TEXT("POST"));


	TSharedPtr<FJsonObject> RequestJson = MakeShared<FJsonObject>();

	RequestJson->SetStringField(TEXT("grant_type"), TEXT("authorization_code"));
	RequestJson->SetStringField(TEXT("client_id"), Definition.OAuthClientId);
	RequestJson->SetStringField(TEXT("client_secret"), Definition.OAuthClientSecret);
	RequestJson->SetStringField(TEXT("code"), AuthCode);
	RequestJson->SetStringField(TEXT("redirect_uri"), TEXT("http://127.0.0.1:8452/submittool/token"));

	FString BodyString;
	TSharedRef<TJsonWriter<TCHAR>> JsonWriter = TJsonWriterFactory<>::Create(&BodyString);
	FJsonSerializer::Serialize(RequestJson.ToSharedRef(), JsonWriter);
	HttpRequest->SetContentAsString(BodyString);

	HttpRequest->OnProcessRequestComplete().BindLambda([this, WeakThis = AsWeak(), Waiters = MoveTemp(InWaiters)](FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded) {
		TSharedPtr<FJiraService> This = WeakThis.Pin();
		TSharedPtr<FSubmitToolServiceProvider> Provider = This ? ServiceProvider.Pin() : nullptr;
		if (!Provider)
		{
			return;
		}
		AuthCode.Empty();

		if (!bSucceeded)
		{
			UE_LOGF(LogSubmitTool, Error, "Failed to exchange OAuth code for Token.");
			CompleteOAuth(Waiters, false, TEXT("the token exchange with Atlassian got no response"));
			return;
		}

		FString FailureReason;
		if (HttpResponse.IsValid())
		{
			if (EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()))
			{
				FString ResponseStr = HttpResponse->GetContentAsString();
				FJiraToken Token;
				if (FJsonObjectConverter::JsonObjectStringToUStruct<FJiraToken>(*ResponseStr, &Token))
				{
					Provider->GetService<ICredentialsService>()->SetJiraToken(MoveTemp(Token));
					++OAuthLoginCount;
					UE_LOGF(LogSubmitToolDebug, Log, "Obtained Jira Access Token correctly.");
					BroadcastCredentialsStateIfChanged();
					CompleteOAuth(Waiters, true);
					return;
				}
				else
				{
					UE_LOGF(LogSubmitTool, Error, "Failed to parse Jira OAuth Token.");
					UE_LOGF(LogSubmitToolDebug, Error, "%ls", *HttpResponse->GetContentAsString());
					FailureReason = TEXT("Atlassian returned an unreadable token");
				}
			}
			else
			{
				UE_LOGF(LogSubmitTool, Error, "Received failed %d jira response.", HttpResponse->GetResponseCode());
				UE_LOGF(LogSubmitToolDebug, Error, "%ls", *HttpResponse->GetContentAsString());
				FailureReason = FString::Printf(TEXT("Atlassian rejected the token exchange (HTTP %d)"), HttpResponse->GetResponseCode());
			}
		}
		else
		{
			UE_LOGF(LogSubmitTool, Error, "Invalid jira response.");
			FailureReason = TEXT("the token exchange with Atlassian got an invalid response");
		}

		CompleteOAuth(Waiters, false, FailureReason);
	});

	HttpRequest->ProcessRequest();
}

void FJiraService::RequestTokenRefresh(TFunction<void(bool)> InCallback)
{
	RefreshWaiters.Add(MoveTemp(InCallback));
	if (bRefreshInProgress)
	{
		return;
	}
	bRefreshInProgress = true;
	TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	if (!Provider)
	{
		CompleteTokenRefresh(false);
		return;
	}
	TSharedPtr<ICredentialsService> CredentialsService = Provider->GetService<ICredentialsService>();
	const TUniquePtr<FJiraToken>& Token = CredentialsService->GetJiraToken();

	if (!Token.IsValid() || Token->Refresh_Token.IsEmpty())
	{
		UE_LOGF(LogSubmitTool, Warning, "No Jira refresh token available, re-authentication required.");
		CompleteTokenRefresh(false);
		return;
	}

	FHttpModule& HttpModule = FModuleManager::LoadModuleChecked<FHttpModule>("HTTP");
	FHttpRequestRef HttpRequest = HttpModule.Get().CreateRequest();

	HttpRequest->SetURL(TEXT("https://auth.atlassian.com/oauth/token"));
	HttpRequest->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	HttpRequest->SetVerb(TEXT("POST"));

	TSharedPtr<FJsonObject> RequestJson = MakeShared<FJsonObject>();
	RequestJson->SetStringField(TEXT("grant_type"), TEXT("refresh_token"));
	RequestJson->SetStringField(TEXT("client_id"), Definition.OAuthClientId);
	RequestJson->SetStringField(TEXT("client_secret"), Definition.OAuthClientSecret);
	RequestJson->SetStringField(TEXT("refresh_token"), Token->Refresh_Token);

	FString BodyString;
	TSharedRef<TJsonWriter<TCHAR>> JsonWriter = TJsonWriterFactory<>::Create(&BodyString);
	FJsonSerializer::Serialize(RequestJson.ToSharedRef(), JsonWriter);
	HttpRequest->SetContentAsString(BodyString);

	// The refresh request is not tracked by a member, so guard against the service being destroyed before it completes.
	HttpRequest->OnProcessRequestComplete().BindLambda([WeakThis = AsWeak()](FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded)
	{
		TSharedPtr<FJiraService> This = WeakThis.Pin();
		TSharedPtr<FSubmitToolServiceProvider> Provider = This ? This->ServiceProvider.Pin() : nullptr;
		if (!Provider)
		{
			return;
		}

		bool bSuccess = false;
		if (!bSucceeded)
		{
			UE_LOGF(LogSubmitTool, Error, "Failed to refresh Jira OAuth token.");			
		}
		else
		{
			if (HttpResponse.IsValid())
			{
				if (EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()))
				{
					FJiraToken NewToken;
					if (FJsonObjectConverter::JsonObjectStringToUStruct<FJiraToken>(*HttpResponse->GetContentAsString(), &NewToken))
					{
						Provider->GetService<ICredentialsService>()->SetJiraToken(MoveTemp(NewToken));
						UE_LOGF(LogSubmitTool, Log, "Jira access token refreshed successfully.");
						bSuccess = true;
					}
					else
					{
						UE_LOGF(LogSubmitTool, Error, "Failed to parse refreshed Jira OAuth token.");
						UE_LOGF(LogSubmitToolDebug, Error, "%ls", *HttpResponse->GetContentAsString());
					}
				}
				else
				{
					UE_LOGF(LogSubmitTool, Error, "Jira token refresh failed with code %d.", HttpResponse->GetResponseCode());
					UE_LOGF(LogSubmitToolDebug, Error, "%ls", *HttpResponse->GetContentAsString());
				}
			}
		}

		This->CompleteTokenRefresh(bSuccess);
	});

	HttpRequest->ProcessRequest();
}

const FString FJiraService::GetJiraIssuesFilepath() const
{
	return FPaths::Combine(FSubmitToolCoreUtils::GetLocalAppDataPath(), TEXT("SubmitTool"), TEXT("jira.issues.dat"));
}

void FJiraService::GetIssueAndCreateServiceDeskRequest(const FString& Key, const FString& Description, const FString& SwarmURL, const FString& InCurrentStream, const TMap<FString, TSharedPtr<FIntegrationOptionBase>>& InIntegrationOptions, const FOnBooleanValueChanged OnComplete)
{
	TSharedPtr<ICredentialsService> CredentialsService = ServiceProvider.Pin()->GetService<ICredentialsService>();

	if(Key.IsEmpty() || Key.Equals(TEXT("none"), ESearchCase::IgnoreCase) || !CredentialsService->HasJiraCredentials())
	{
		CreateServiceDeskRequest(TSharedPtr<FJsonObject>(), Description, SwarmURL, InCurrentStream, InIntegrationOptions, OnComplete);
		return;
	}

	UE_LOGF(LogSubmitTool, Log, "Requesting Information for linked Jira issue %ls", *Key);
	
	FHttpModule& HttpModule = FModuleManager::LoadModuleChecked<FHttpModule>("HTTP");
	FHttpRequestRef HttpRequest = HttpModule.Get().CreateRequest();

	HttpRequest->OnProcessRequestComplete().BindLambda([=, this](FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded) {FJiraService::GetIssueAndCreateServiceDeskRequest_HttpRequestComplete(HttpRequest, HttpResponse, bSucceeded, Description, SwarmURL, InCurrentStream, InIntegrationOptions, OnComplete); });

	FString Url;
	if (Definition.OAuthClientId.IsEmpty())
	{
		Url = FString::Format(TEXT("https://{0}/rest/api/2/issue/{1}"), { Definition.ServerAddress, Key });
		HttpRequest->SetHeader(TEXT("Authorization"), TEXT("Basic ") + CredentialsService->GetEncodedLoginString());
	}
	else
	{
		Url = FString::Format(TEXT("https://api.atlassian.com/ex/jira/{0}/rest/api/2/issue/{1}"), { Definition.CloudID, Key });
		if (CredentialsService->GetJiraToken().IsValid())
		{
			HttpRequest->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + ServiceProvider.Pin()->GetService<ICredentialsService>()->GetJiraToken()->Access_Token);
		}
	}

	HttpRequest->SetURL(Url);
	HttpRequest->SetVerb(TEXT("GET"));

	HttpRequest->ProcessRequest();
}

void FJiraService::GetIssueAndCreateServiceDeskRequest_HttpRequestComplete(FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded, const FString& Description, const FString& SwarmURL, const FString& InCurrentStream, const TMap<FString, TSharedPtr<FIntegrationOptionBase>>& InIntegrationOptions, const FOnBooleanValueChanged OnComplete)
{
	TSharedPtr<FJsonObject> RootJsonObject;
	if (!bSucceeded)
	{
		if(HttpResponse.IsValid())
		{
			UE_LOGF(LogSubmitTool, Log, "Unable to retrieve Base JIRA issue information. Summary will be created with the current CL description instead. Failed with code %d", HttpResponse->GetResponseCode());
			UE_LOGF(LogSubmitToolDebug, Log, "Unable to retrieve JIRA issue information. Summary will be created with the current CL description instead. Failed with code %d\nResponse: %ls", HttpResponse->GetResponseCode(), *HttpResponse->GetContentAsString());
		}
		else
		{
			UE_LOGF(LogSubmitTool, Warning, "Unable to retrieve Base JIRA issue information. Unknown failure");
		}
	}
	else
	{
		if(HttpResponse.IsValid())
		{
			if(EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()))
			{
				FString ResponseStr = HttpResponse->GetContentAsString();
				UE_LOGF(LogSubmitToolDebug, Log, "Obtained information from Jira Issue %ls", *ResponseStr);

				TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResponseStr);
				FJsonSerializer::Deserialize(Reader, RootJsonObject);
			}
			else
			{
				UE_LOGF(LogSubmitTool, Warning, "Unable to retrieve Base JIRA issue information.");
				UE_LOGF(LogSubmitToolDebug, Warning, "Unable to retrieve Base JIRA issue information. Failed with code %d\nResponse: %ls", HttpResponse->GetResponseCode(), *HttpResponse->GetContentAsString());
			}
		}
	}

	// Call the function to actually create the service desk request with the required information
	CreateServiceDeskRequest(RootJsonObject, Description, SwarmURL, InCurrentStream, InIntegrationOptions, OnComplete);
}

void FJiraService::CreateServiceDeskRequest(TSharedPtr<FJsonObject> InBaseJiraJsonObject, const FString& Description, const FString& SwarmURL, const FString& InCurrentStream, const TMap<FString, TSharedPtr<FIntegrationOptionBase>>& InIntegrationOptions, const FOnBooleanValueChanged OnComplete)
{
	UE_LOGF(LogSubmitTool, Log, "Requesting creation of Jira ServiceDesk ticket...");
	FHttpModule& HttpModule = FModuleManager::LoadModuleChecked<FHttpModule>("HTTP");
	ServiceDeskRequest = HttpModule.Get().CreateRequest();

	ServiceDeskRequest->OnProcessRequestComplete().BindLambda([this, OnComplete](FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded) { CreateServiceDeskRequest_HttpRequestComplete(HttpRequest, HttpResponse, bSucceeded, OnComplete); });
	FString Url = FString::Format(TEXT("https://{0}/rest/servicedeskapi/request"), { Definition.ServerAddress });

	ServiceDeskRequest->SetURL(Url);
	ServiceDeskRequest->SetHeader(TEXT("Authorization"), FString::Format(TEXT("Basic {0}"), { Definition.ServiceDeskToken }));
	ServiceDeskRequest->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	ServiceDeskRequest->SetVerb(TEXT("POST"));
	
	TSharedPtr<FJsonObject> RequestJson = MakeShared<FJsonObject>();

	// These values should probably be put inside the .ini file
	RequestJson->SetNumberField(TEXT("serviceDeskId"), Definition.ServiceDeskID);
	RequestJson->SetNumberField(TEXT("requestTypeId"), Definition.RequestFormID);


	TSharedPtr<FJsonObject> RequestFieldValuesJson = MakeShared<FJsonObject>();

	if(InBaseJiraJsonObject.IsValid())
	{
		TSharedPtr<FJsonObject> BaseJiraFields = InBaseJiraJsonObject->GetObjectField(TEXT("fields"));
		RequestFieldValuesJson->SetStringField(TEXT("summary"), BaseJiraFields->GetStringField(TEXT("summary")));
	}
	else
	{
		FString Summary = Description.Left(50).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(""));
		RequestFieldValuesJson->SetStringField(TEXT("summary"), Summary);

	}

	RequestFieldValuesJson->SetStringField(TEXT("description"), Description);

	if(!SwarmURL.IsEmpty() && !Definition.SwarmUrlField.IsEmpty())
	{
		RequestFieldValuesJson->SetStringField(Definition.SwarmUrlField, SwarmURL);
	}

	if(!InCurrentStream.IsEmpty() && !Definition.StreamField.IsEmpty())
	{
		RequestFieldValuesJson->SetStringField(Definition.StreamField, InCurrentStream);
	}

	if(!Definition.PreflightField.IsEmpty())
	{		
		const FTag* PreflightTag = ServiceProvider.Pin()->GetService<ITagService>()->GetTagOfSubtype(TEXT("preflight"));
		if (PreflightTag != nullptr && PreflightTag->GetValues().Num() > 0)
		{
			FString PreflightTagValue = PreflightTag->GetValues()[0];

			if(!PreflightTagValue.IsEmpty())
			{
				if(!PreflightTagValue.Contains(TEXT("/job/")))
				{
					RequestFieldValuesJson->SetStringField(Definition.PreflightField, FString::Format(TEXT("{0}job/{1}"), { ServiceProvider.Pin()->GetService<IPreflightService>()->GetHordeServerAddress(), PreflightTagValue }));
				}
				else
				{
					RequestFieldValuesJson->SetStringField(Definition.PreflightField, PreflightTagValue);
				}
			}
		}
	}

	if (!Definition.JiraField.IsEmpty())
	{
		const FTag* JiraTag = ServiceProvider.Pin()->GetService<ITagService>()->GetTagOfType(TEXT("JiraIssue"));
		if (JiraTag != nullptr && JiraTag->GetValues().Num() > 0)
		{
			TArray<FString> URLs;
			for (const FString& TagValue : JiraTag->GetValues())
			{
				URLs.Add(FString::Format(TEXT("https://{0}/browse/{1}"), { Definition.ServerAddress, TagValue }));
			}

			RequestFieldValuesJson->SetStringField(Definition.JiraField, FString::Join(URLs, TEXT("\n")));
		}
	}

	FString Requestor = FConfiguration::Substitute(TEXT("$(USER)"));
	TSharedPtr<FUserData> LocalUserData = ServiceProvider.Pin()->GetService<ISTSourceControlService>()->GetUserDataFromCache(Requestor);
	if (LocalUserData.IsValid())
	{
		Requestor = LocalUserData.Get()->Email;
	}

	RequestFieldValuesJson->SetStringField(Definition.RequestorField, Requestor);

	for(const TPair<FString, TSharedPtr<FIntegrationOptionBase>>& Pair : InIntegrationOptions)
	{
		FString Value;
		if(!Pair.Value->GetJiraValue(Value))
		{
			continue;
		}

		TSharedPtr<FJsonObject> JiraObject = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> JiraArrayObject;
		JiraObject->SetStringField(TEXT("value"), Value);

		switch(Pair.Value->FieldDefinition.JiraType)
		{
		case EJiraFieldType::Object:
			RequestFieldValuesJson->SetObjectField(Pair.Value->FieldDefinition.Id, JiraObject);
			break;

		case EJiraFieldType::Array:
			const TArray<TSharedPtr<FJsonValue>>* ExistingJiraArrayObjectPtr;
			if(RequestFieldValuesJson->TryGetArrayField(Pair.Value->FieldDefinition.Id, ExistingJiraArrayObjectPtr))
			{
				JiraArrayObject = *ExistingJiraArrayObjectPtr;
			}

			JiraArrayObject.Add(MakeShared<FJsonValueObject>(JiraObject));
			RequestFieldValuesJson->SetArrayField(Pair.Value->FieldDefinition.Id, JiraArrayObject);
			break;

		case EJiraFieldType::String:
			RequestFieldValuesJson->SetStringField(Pair.Value->FieldDefinition.Id, Value);
			break;
		}
	}

	// JW: I think they decided that any jira tickets referenced in the changelist should be added as additional URLs
	RequestJson->SetObjectField(TEXT("requestFieldValues"), RequestFieldValuesJson);

	FString BodyString;
	TSharedRef<TJsonWriter<TCHAR>> JsonWriter = TJsonWriterFactory<>::Create(&BodyString);
	FJsonSerializer::Serialize(RequestJson.ToSharedRef(), JsonWriter);

	UE_LOGF(LogSubmitToolDebug, Log, "Create Jira request body:\n%ls", *BodyString);

	ServiceDeskRequest->SetContentAsString(BodyString);

	ServiceDeskRequest->ProcessRequest();
}

void FJiraService::CreateServiceDeskRequest_HttpRequestComplete(FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded, const FOnBooleanValueChanged OnComplete)
{
	if(!bSucceeded)
	{
		if(HttpResponse.IsValid())
		{
			UE_LOGF(LogSubmitTool, Error, "Unable to create JIRA service desk. Failed with code %d\nResponse: %ls", HttpResponse->GetResponseCode(), *HttpResponse->GetContentAsString());
		}
		else
		{
			UE_LOGF(LogSubmitTool, Error, "Unable to create JIRA service desk. Unknown failure");
		}
		OnComplete.ExecuteIfBound(false);
		return;
	}

	if (HttpResponse.IsValid())
	{
		if (EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()))
		{
			TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(HttpResponse->GetContentAsString());
			TSharedPtr<FJsonObject> JsonObj;
			if(!FJsonSerializer::Deserialize(Reader, JsonObj))
			{
				UE_LOGF(LogSubmitTool, Error, "Unable to deserialize swarm create response");
				OnComplete.ExecuteIfBound(false);
				return;
			}

			FString CreatedTicketId = JsonObj->GetStringField(TEXT("issueKey"));
			FString WebLink;
			const TSharedPtr<FJsonObject>* Links;
			if(JsonObj->TryGetObjectField(TEXT("_links"), Links))
			{
				WebLink = Links->Get()->GetStringField(TEXT("web"));
			}

			// If the service desk request was created successfully
			UE_LOGF(LogSubmitTool, Log, "Jira service desk ticket creation was successful: %ls %ls", *CreatedTicketId, *WebLink);
			UE_LOGF(LogSubmitToolDebug, Log, "Jira service desk ticket creation was successful\n%ls", *HttpResponse->GetContentAsString());
			ServiceProvider.Pin()->GetService<IDialogService>()->ShowInformationDialog(FText::FromString(TEXT("Integration Request Successful")), FText::FromString(TEXT("The Integration has sucessfully been requested!")));			
			OnComplete.ExecuteIfBound(true);
		}
		else
		{
			UE_LOGF(LogSubmitTool, Error, "Unable to create JIRA service desk. Failed with code %d\nResponse: %ls", HttpResponse->GetResponseCode(), *HttpResponse->GetContentAsString());
			ServiceProvider.Pin()->GetService<IDialogService>()->ShowInformationDialog(FText::FromString(TEXT("Integration Request FAILED")), FText::FromString(TEXT("Unable to create JIRA service desk ticket.\nPlease check the logs for more info.")));
			OnComplete.ExecuteIfBound(false);
		}
	}
	else
	{
		OnComplete.ExecuteIfBound(false);
	}
}

void FJqlQueryOperation::Cancel()
{
	if (bCancelled)
	{
		return;
	}
	bCancelled = true;
	OnComplete = nullptr;
	if (FHttpRequestPtr Request = MoveTemp(CurrentRequest))
	{
		Request->CancelRequest();
	}
}

void FJqlQueryOperation::Complete(const FJqlQueryResponse& InResponse)
{
	CurrentRequest.Reset();
	if (TFunction<void(const FJqlQueryResponse&)> Callback = MoveTemp(OnComplete))
	{
		Callback(InResponse);
	}
}

bool FJiraService::CanQuery() const
{
	TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	TSharedPtr<ICredentialsService> Credentials = Provider ? Provider->GetService<ICredentialsService>() : nullptr;
	return !Definition.bDisableJira && Credentials && Credentials->HasJiraCredentials()
		&& (Definition.OAuthClientId.IsEmpty() || Credentials->GetJiraToken().IsValid());
}

FString FJiraService::GetFetchAccount() const
{
	if (!Definition.OAuthClientId.IsEmpty())
	{
		return FString::Printf(TEXT("%u"), OAuthLoginCount);
	}
	// Basic auth logins go straight to the credentials service, so they are told apart by username.
	TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	TSharedPtr<ICredentialsService> Credentials = Provider ? Provider->GetService<ICredentialsService>() : nullptr;
	return Credentials ? Credentials->GetUsername() : FString();
}

bool FJiraService::CanRequestLogin() const
{
	// Basic auth has no login flow outside the Jira tag widget's credential fields.
	return !Definition.bDisableJira && !Definition.OAuthClientId.IsEmpty();
}

void FJiraService::RequestLogin(FOnJiraLoginComplete InOnComplete)
{
	if (!CanRequestLogin())
	{
		if (InOnComplete)
		{
			InOnComplete(false, TEXT("Jira OAuth is not configured or Jira is disabled"));
		}
		return;
	}

	ObtainOAuth([this, OnComplete = MoveTemp(InOnComplete)](bool bInSuccess, const FString& InFailureReason)
	{
		if (bInSuccess)
		{
			FetchJiraTickets(true);
		}
		if (OnComplete)
		{
			OnComplete(bInSuccess, InFailureReason);
		}
	});
}

FString FJiraService::BuildSearchUrl(const FJiraParameters& InParameters, const FString& InJql, int32 InMaxResults, const TArray<FString>& InFields)
{
	FString BaseUrl = InParameters.OAuthClientId.IsEmpty()
		? FString::Format(TEXT("https://{0}/rest/api/2/search"), { InParameters.ServerAddress })
		: FString::Format(TEXT("https://api.atlassian.com/ex/jira/{0}/rest/api/2/search/jql"), { InParameters.CloudID });
	return FString::Format(TEXT("{0}?maxResults={1}&jql={2}&fields={3}"), { BaseUrl, InMaxResults, FPlatformHttp::UrlEncode(InJql), FString::Join(InFields, TEXT(",")) });
}

TSharedPtr<FJqlQueryOperation> FJiraService::QueryJql(const FString& InJql, int32 InMaxResults, const TArray<FString>& InFields, TFunction<void(const FJqlQueryResponse&)> InOnComplete)
{
	TSharedRef<FJqlQueryOperation> Op = MakeShared<FJqlQueryOperation>();
	Op->OnComplete = MoveTemp(InOnComplete);
	if (FDateTime::UtcNow() < JqlCooldownUntil)
	{
		Op->Complete(FJqlQueryResponse::MakeError(TEXT("rate limited")));
	}
	else
	{
		SendJqlRequest(Op, InJql, InMaxResults, InFields, true);
	}
	return Op;
}

void FJiraService::SendJqlRequest(const TSharedRef<FJqlQueryOperation>& InOp, const FString& InJql, int32 InMaxResults, const TArray<FString>& InFields, bool bInAllowTokenRefresh)
{
	if (InOp->IsCancelled())
	{
		return;
	}
	if (!CanQuery())
	{
		InOp->Complete({ EJqlQueryResult::NoCredentials });
		return;
	}
	TSharedPtr<ICredentialsService> Credentials = ServiceProvider.Pin()->GetService<ICredentialsService>();

	FHttpRequestRef Request = FHttpModule::Get().CreateRequest();
	InOp->CurrentRequest = Request;
	// Ask for one extra issue so a full page can be told apart from exactly InMaxResults issues on servers that omit isLast.
	Request->SetURL(BuildSearchUrl(Definition, InJql, InMaxResults + 1, InFields));
	Request->SetVerb(TEXT("GET"));
	Request->SetHeader(TEXT("Authorization"), Definition.OAuthClientId.IsEmpty()
		? TEXT("Basic ") + Credentials->GetEncodedLoginString()
		: TEXT("Bearer ") + Credentials->GetJiraToken()->Access_Token);

	// The service may be destroyed before the response arrives; the operation outlives both and is the only thing that calls back.
	Request->OnProcessRequestComplete().BindLambda([WeakThis = AsWeak(), Op = InOp, InJql, InMaxResults, InFields, bInAllowTokenRefresh](FHttpRequestPtr, FHttpResponsePtr HttpResponse, bool bSucceeded)
	{
		TSharedPtr<FJiraService> This = WeakThis.Pin();
		if (Op->IsCancelled())
		{
			return;
		}
		if (!This)
		{
			Op->Complete({ EJqlQueryResult::Cancelled });
			return;
		}
		Op->CurrentRequest.Reset();
		if (!bSucceeded || !HttpResponse)
		{
			Op->Complete(FJqlQueryResponse::MakeError(TEXT("network error")));
			return;
		}

		const int32 Code = HttpResponse->GetResponseCode();
		if (Code == EHttpResponseCodes::Denied && !This->Definition.OAuthClientId.IsEmpty() && bInAllowTokenRefresh)
		{
			This->RequestTokenRefresh([WeakThis, Op, InJql, InMaxResults, InFields](bool bRefreshed)
			{
				TSharedPtr<FJiraService> This = WeakThis.Pin();
				if (Op->IsCancelled())
				{
					return;
				}
				if (!This)
				{
					Op->Complete({ EJqlQueryResult::Cancelled });
				}
				else if (bRefreshed)
				{
					This->SendJqlRequest(Op, InJql, InMaxResults, InFields, false);
				}
				else
				{
					// Invalidate first: a listener that cancels on the lost login never gets this error.
					This->InvalidateCredentials();
					Op->Complete(FJqlQueryResponse::MakeError(TEXT("authentication failed")));
				}
			});
			return;
		}
		if (Code == EHttpResponseCodes::TooManyRequests)
		{
			int32 RetryAfter = 60;
			int32 HeaderSeconds = 0;
			if (LexTryParseString(HeaderSeconds, *HttpResponse->GetHeader(TEXT("Retry-After"))))
			{
				RetryAfter = FMath::Clamp(HeaderSeconds, 10, 600);
			}
			This->JqlCooldownUntil = FDateTime::UtcNow() + FTimespan::FromSeconds(RetryAfter);
			UE_LOGF(LogSubmitTool, Warning, "Jira JQL request rate limited (429); retry in %d seconds.", RetryAfter);
			Op->Complete(FJqlQueryResponse::MakeError(TEXT("rate limited")));
			return;
		}
		if (!EHttpResponseCodes::IsOk(Code))
		{
			UE_LOGF(LogSubmitToolDebug, Log, "Jira JQL request failed with code %d: %ls", Code, *HttpResponse->GetContentAsString());
			Op->Complete(FJqlQueryResponse::MakeError(DescribeHttpError(Code, HttpResponse->GetContentAsString())));
			return;
		}

		FJqlQueryResponse Response;
		ClassifySearchResponse(HttpResponse->GetContentAsString(), InMaxResults, This->Definition.ServerAddress, Response);
		Op->Complete(Response);
	});
	Request->ProcessRequest();
}

FString FJiraService::DescribeHttpError(int32 InCode, const FString& InBody)
{
	FString Description = FString::Printf(TEXT("HTTP %d"), InCode);
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Messages = nullptr;
	if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InBody), Root) && Root && Root->TryGetArrayField(TEXT("errorMessages"), Messages) && !Messages->IsEmpty())
	{
		FString Message;
		if ((*Messages)[0].IsValid() && (*Messages)[0]->TryGetString(Message) && !Message.IsEmpty())
		{
			Description += TEXT(": ") + Message.Left(200);
		}
	}
	return Description;
}

bool FJiraService::ClassifySearchResponse(const FString& InBody, int32 InMaxResults, const FString& InServerAddress, FJqlQueryResponse& OutResponse)
{
	OutResponse = FJqlQueryResponse::MakeError(TEXT("bad response"));
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Issues = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InBody), Root) || !Root || !Root->TryGetArrayField(TEXT("issues"), Issues))
	{
		return false;
	}

	TArray<FJiraIssue> ParsedIssues;
	for (const TSharedPtr<FJsonValue>& Value : *Issues)
	{
		const TSharedPtr<FJsonObject>* Object;
		FJiraIssue Issue;
		if (!Value || !Value->TryGetObject(Object) || !ParseIssue(*Object, InServerAddress, Issue))
		{
			return false;
		}
		ParsedIssues.Add(MoveTemp(Issue));
	}

	// The enhanced search endpoint reports isLast; the legacy endpoint does not, so fall back to the page size.
	bool bIsLast = ParsedIssues.Num() <= InMaxResults;
	if (Root->HasField(TEXT("isLast")) && (!Root->HasTypedField<EJson::Boolean>(TEXT("isLast")) || !Root->TryGetBoolField(TEXT("isLast"), bIsLast)))
	{
		return false;
	}
	ParsedIssues.SetNum(FMath::Min(ParsedIssues.Num(), InMaxResults));

	OutResponse.Result = EJqlQueryResult::Success;
	OutResponse.Error.Empty();
	OutResponse.Issues = MoveTemp(ParsedIssues);
	OutResponse.bTruncated = !bIsLast;
	return true;
}

bool FJiraService::TryGetNextPageCursor(const TSharedPtr<FJsonObject>& InRoot, int32 InIssueCount, FString& OutCursor)
{
	OutCursor.Empty();
	if (!InRoot.IsValid())
	{
		return false;
	}

	if (InRoot->TryGetStringField(TEXT("nextPageToken"), OutCursor))
	{
		bool bIsLast = false;
		InRoot->TryGetBoolField(TEXT("isLast"), bIsLast);
		if (!bIsLast && !OutCursor.IsEmpty() && InIssueCount > 0)
		{
			return true;
		}
		OutCursor.Empty();
		return false;
	}

	int32 StartAt = 0;
	int32 Total = 0;
	if (InIssueCount > 0 && InRoot->TryGetNumberField(TEXT("startAt"), StartAt) && InRoot->TryGetNumberField(TEXT("total"), Total) && StartAt + InIssueCount < Total)
	{
		OutCursor = LexToString(StartAt + InIssueCount);
		return true;
	}
	return false;
}

void FJiraService::CompleteTokenRefresh(bool bInSuccess)
{
	bRefreshInProgress = false;
	TArray<TFunction<void(bool)>> Waiters = MoveTemp(RefreshWaiters);
	RefreshWaiters.Reset();
	for (TFunction<void(bool)>& Waiter : Waiters)
	{
		Waiter(bInSuccess);
	}
}

void FJiraService::CompleteOAuth(TArray<FOnJiraLoginComplete> InWaiters, bool bInSuccess, const FString& InFailureReason)
{
	for (FOnJiraLoginComplete& Waiter : InWaiters)
	{
		Waiter(bInSuccess, InFailureReason);
	}
}

void FJiraService::InvalidateCredentials()
{
	if (TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin())
	{
		Provider->GetService<ICredentialsService>()->InvalidateCredentials();
		BroadcastCredentialsStateIfChanged();
	}
}

void FJiraService::BroadcastCredentialsStateIfChanged()
{
	const bool bAvailable = CanQuery();
	if (bAvailable != bLastBroadcastCredentialsState)
	{
		bLastBroadcastCredentialsState = bAvailable;
		JiraCredentialsStateChanged.Broadcast(bAvailable);
	}
}
