// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Interfaces/IHttpRequest.h"
#include "Logic/Services/Interfaces/ISubmitToolService.h"
#include "Models/JiraIssue.h"

enum class EJqlQueryResult : uint8
{
	Success,
	NoCredentials,
	Cancelled,
	Error
};

struct FJqlQueryResponse
{
	EJqlQueryResult Result{ EJqlQueryResult::Error };
	TArray<FJiraIssue> Issues;
	bool bTruncated = false;
	FString Error;

	static FJqlQueryResponse MakeError(const FString& InError)
	{
		FJqlQueryResponse Response;
		Response.Error = InError;
		return Response;
	}
};

/// Handle for one in-flight JQL query. Cancel() drops the completion callback, so a cancelled operation never calls back.
class FJqlQueryOperation : public TSharedFromThis<FJqlQueryOperation>
{
public:
	void Cancel();
	bool IsCancelled() const { return bCancelled; }
	void Complete(const FJqlQueryResponse& InResponse);

	FHttpRequestPtr CurrentRequest;
	TFunction<void(const FJqlQueryResponse&)> OnComplete;

private:
	bool bCancelled = false;
};

/// InFailureReason is empty on success.
using FOnJiraLoginComplete = TFunction<void(bool bInSuccess, const FString& InFailureReason)>;

class IJqlQuerySource : public ISubmitToolService
{
public:
	virtual ~IJqlQuerySource() = default;
	virtual TSharedPtr<FJqlQueryOperation> QueryJql(const FString& InJql, int32 InMaxResults, const TArray<FString>& InFields, TFunction<void(const FJqlQueryResponse&)> InOnComplete) = 0;
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnJiraCredentialsStateChanged, bool /*bAvailable*/);
	virtual FOnJiraCredentialsStateChanged& OnJiraCredentialsStateChanged() = 0;
	/// True when SubmitTool can start an interactive Jira login itself (OAuth configured and Jira enabled).
	virtual bool CanRequestLogin() const = 0;
	/// Starts the interactive login. InOnComplete (optional) gets false synchronously if the login cannot start, else late or never.
	virtual void RequestLogin(FOnJiraLoginComplete InOnComplete = nullptr) = 0;
};

Expose_TNameOf(IJqlQuerySource);
