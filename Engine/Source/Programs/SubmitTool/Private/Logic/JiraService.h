// Copyright Epic Games, Inc. All Rights Reserved.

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
	void ObtainOAuth(TFunction<void(bool)> InCallback);

	bool FetchJiraTickets(bool InForce = false, bool bInFailSilently = false);
	void Reset();

	virtual TSharedPtr<FJqlQueryOperation> QueryJql(const FString& InJql, int32 InMaxResults, const TArray<FString>& InFields, TFunction<void(const FJqlQueryResponse&)> InOnComplete) override;
	virtual FOnJiraCredentialsStateChanged& OnJiraCredentialsStateChanged() override { return JiraCredentialsStateChanged; }
	static FString BuildSearchUrl(const FJiraParameters& InParameters, const FString& InJql, int32 InMaxResults, const TArray<FString>& InFields);
	/// Parses a Jira search envelope. Returns false (and an Error response) unless `issues` is an array of keyed issue objects.
	static bool ClassifySearchResponse(const FString& InBody, int32 InMaxResults, const FString& InServerAddress, FJqlQueryResponse& OutResponse);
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
	void QueryIssues(bool bInFailSilently = false, bool bAllowTokenRefresh = true);
	void QueryIssues_HttpRequestComplete(FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded, bool bFailSilently, bool bAllowTokenRefresh);
	void RequestTokenRefresh(TFunction<void(bool)> InCallback);
	void CompleteTokenRefresh(bool bInSuccess);
	void SendJqlRequest(const TSharedRef<FJqlQueryOperation>& InOp, const FString& InJql, int32 InMaxResults, const TArray<FString>& InFields, bool bInAllowTokenRefresh);
	bool CanQuery() const;
	void InvalidateCredentials();
	/// Notifies IJqlQuerySource listeners only when Jira availability actually flips, not on every successful fetch.
	void BroadcastCredentialsStateIfChanged();

	const FString GetJiraIssuesFilepath() const;

	void SaveJiraIssues() const;
	void LoadJiraIssues();
	
	void ExchangeOAuthCode(TFunction<void(bool)> InCallback);

	void CreateServiceDeskRequest_HttpRequestComplete(FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded, const FOnBooleanValueChanged OnComplete);
	void GetIssueAndCreateServiceDeskRequest_HttpRequestComplete(FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded, const FString& Description, const FString& SwarmURL, const FString& InCurrentStream, const TMap<FString, TSharedPtr<FIntegrationOptionBase>>& InIntegrationOptions, const FOnBooleanValueChanged OnComplete);

private:
	FDateTime JqlCooldownUntil = FDateTime::MinValue();
	FOnJiraCredentialsStateChanged JiraCredentialsStateChanged;
	bool bLastBroadcastCredentialsState = false;
	bool bRefreshInProgress = false;
	TArray<TFunction<void(bool)>> RefreshWaiters;

	FGuid UserId = FGuid::NewGuid();
	FString AuthCode;
	const FJiraParameters Definition;
	FHttpRequestPtr JiraRequest = nullptr;
	FHttpRequestPtr ServiceDeskRequest = nullptr;
	const int32 MaxResults;
	TMap<FString, FJiraIssue> JiraIssues;

	TUniquePtr<FHttpServerListener> HttpServerListener;
	bool bWaitingOAuth = false;

	TWeakPtr<FSubmitToolServiceProvider> ServiceProvider;
};

Expose_TNameOf(FJiraService);