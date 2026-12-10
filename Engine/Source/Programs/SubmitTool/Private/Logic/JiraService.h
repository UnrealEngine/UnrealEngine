// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Logic/CredentialsService.h"
#include "Models/JiraIssue.h"
#include "Models/IntegrationOptions.h"
#include "Interfaces/IHttpRequest.h"
#include "Framework/SlateDelegates.h"
#include "Logic/Services/Interfaces/IJqlQuerySource.h"

DECLARE_DELEGATE_OneParam(FOnJiraIssuesRetrieved, bool /*bValidResponse*/)

enum EJiraServerRequest
{
	AuthorizationCode,
	AccessToken

};

struct FJiraParameters;
class FJsonObject;
class FJsonValue;
class FSubmitToolServiceProvider;

class FJiraService final : public IJqlQuerySource, public TSharedFromThis<FJiraService>
{
public:
	FJiraService() = delete;
	FJiraService(const FJiraParameters& InJiraSettings, const int32 InMaxResults, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider);
	~FJiraService();

	bool FetchJiraTickets(bool InForce = false, bool bInFailSilently = false);
	void Reset();

	virtual TSharedPtr<FJqlQueryOperation> QueryJql(const FString& InJql, int32 InMaxResults, const TArray<FString>& InFields, TFunction<void(const FJqlQueryResponse&)> InOnComplete) override;
	virtual FOnJiraCredentialsStateChanged& OnJiraCredentialsStateChanged() override { return JiraCredentialsStateChanged; }
	virtual bool CanRequestLogin() const override;
	virtual void RequestLogin(FOnJiraLoginComplete InOnComplete = nullptr) override;
	/// The Atlassian consent page for the current login attempt.
	FString BuildAuthorizeUrl() const;
	/// Answers the OAuth redirect: 200 only with InExpectedState and a code.
	static TUniquePtr<FHttpServerResponse> MakeOAuthCallbackResponse(const FHttpServerRequest& InRequest, const FString& InExpectedState, bool& bOutStateMatched);
	static FString BuildSearchUrl(const FJiraParameters& InParameters, const FString& InJql, int32 InMaxResults, const TArray<FString>& InFields);
	/// Parses a Jira search envelope. Returns false (and an Error response) unless `issues` is an array of keyed issue objects.
	static bool ClassifySearchResponse(const FString& InBody, int32 InMaxResults, const FString& InServerAddress, FJqlQueryResponse& OutResponse);
	/// Reads a search page's paging fields: nextPageToken/isLast (cloud) or startAt/total (on-prem). Returns true with the next page's cursor when one exists.
	static bool TryGetNextPageCursor(const TSharedPtr<FJsonObject>& InRoot, int32 InIssueCount, FString& OutCursor);
	/// "HTTP <code>", followed by the first Jira errorMessages[] entry when the body carries one.
	static FString DescribeHttpError(int32 InCode, const FString& InBody);
	static bool ParseIssue(const TSharedPtr<FJsonObject>& InJsonObject, const FString& InServerAddress, FJiraIssue& OutJiraIssue);

	const TMap<FString, FJiraIssue>& GetIssues() { return this->JiraIssues; }

	FOnJiraIssuesRetrieved OnJiraIssuesRetrievedCallback;

	bool bOngoingRequest = false;
	bool IsBlockingRequestRunning()
	{
		return ServiceDeskRequest.IsValid() && ServiceDeskRequest->GetStatus() == EHttpRequestStatus::Processing;
	}

	void GetIssueAndCreateServiceDeskRequest(const FString& Key, const FString& Description, const FString& SwarmURL, const FString& InCurrentStream, const TMap<FString, TSharedPtr<FIntegrationOptionBase>>& InIntegrationOptions, const FOnBooleanValueChanged OnComplete);
	void CreateServiceDeskRequest(TSharedPtr<FJsonObject> InBaseJiraJsonObject, const FString& Description, const FString& SwarmURL, const FString& InCurrentStream, const TMap<FString, TSharedPtr<FIntegrationOptionBase>>& InIntegrationOptions, const FOnBooleanValueChanged OnComplete);
private:
	/// Pages collected by one fetch, carried through its request chain so overlapping fetches don't share them.
	struct FIssuePages
	{
		TMap<FString, FJiraIssue> Issues;
		int32 PageCount = 0;
		/// GetFetchAccount() when the fetch started.
		FString Account;
	};

	/// A null InPages starts a new fetch. Returns false if no request was sent.
	bool QueryIssues(bool bInFailSilently = false, bool bAllowTokenRefresh = true, const FString& InPageCursor = FString(), TSharedPtr<FIssuePages> InPages = nullptr);
	void QueryIssues_HttpRequestComplete(FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded, bool bFailSilently, bool bAllowTokenRefresh, const FString& InPageCursor, const TSharedRef<FIssuePages>& InPages);
	void RequestTokenRefresh(TFunction<void(bool)> InCallback);
	void CompleteTokenRefresh(bool bInSuccess);
	void SendJqlRequest(const TSharedRef<FJqlQueryOperation>& InOp, const FString& InJql, int32 InMaxResults, const TArray<FString>& InFields, bool bInAllowTokenRefresh);
	bool CanQuery() const;
	void InvalidateCredentials();
	/// Changes when a different login is in use (not on a token refresh).
	FString GetFetchAccount() const;
	/// Notifies IJqlQuerySource listeners only when Jira availability actually flips, not on every successful fetch.
	void BroadcastCredentialsStateIfChanged();

	const FString GetJiraIssuesFilepath() const;

	void SaveJiraIssues() const;
	void LoadJiraIssues();
	
	void ObtainOAuth(FOnJiraLoginComplete InCallback);
	void ExchangeOAuthCode(TArray<FOnJiraLoginComplete> InWaiters);
	static void CompleteOAuth(TArray<FOnJiraLoginComplete> InWaiters, bool bInSuccess, const FString& InFailureReason = FString());

	void CreateServiceDeskRequest_HttpRequestComplete(FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded, const FOnBooleanValueChanged OnComplete);
	void GetIssueAndCreateServiceDeskRequest_HttpRequestComplete(FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded, const FString& Description, const FString& SwarmURL, const FString& InCurrentStream, const TMap<FString, TSharedPtr<FIntegrationOptionBase>>& InIntegrationOptions, const FOnBooleanValueChanged OnComplete);

private:
	FDateTime JqlCooldownUntil = FDateTime::MinValue();
	FOnJiraCredentialsStateChanged JiraCredentialsStateChanged;
	bool bLastBroadcastCredentialsState = false;
	bool bRefreshInProgress = false;
	TArray<TFunction<void(bool)>> RefreshWaiters;

	/** The OAuth state sent with the authorization request; the redirect must return it. */
	FString OAuthState;
	FString AuthCode;
	const FJiraParameters Definition;
	FHttpRequestPtr JiraRequest = nullptr;
	FHttpRequestPtr ServiceDeskRequest = nullptr;
	const int32 MaxResults;
	TMap<FString, FJiraIssue> JiraIssues;

	TUniquePtr<FHttpServerListener> HttpServerListener;
	/// Callers waiting for the next matching OAuth redirect.
	TArray<FOnJiraLoginComplete> OAuthWaiters;
	uint32 OAuthLoginCount = 0;

	TWeakPtr<FSubmitToolServiceProvider> ServiceProvider;
};

Expose_TNameOf(FJiraService);