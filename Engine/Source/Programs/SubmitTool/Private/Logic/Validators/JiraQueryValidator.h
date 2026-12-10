// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logic/Validators/ValidatorBase.h"
#include "Logic/Services/Interfaces/IJqlQuerySource.h"

enum class EDialogFactoryResult : size_t;
class SWindow;

namespace SubmitToolParseConstants
{
	const FString JiraQueryValidator = TEXT("JiraQueryValidator");
}

/// Runs a JQL query as the current Jira user and warns when it returns any issues.
/// Account-level check that queries Jira once per session: the successful response is cached and later runs only re-apply the filtering below.
/// Issues whose key is referenced by the CL's AddressedIssuesTagId tag (default #jira) do not fail the validator
/// Skipped when Jira is unavailable, unless bRequireJiraLogin says otherwise (see its doc).
class FJiraQueryValidator : public FValidatorBase
{
public:
	FJiraQueryValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition);
	virtual ~FJiraQueryValidator();

	virtual void ParseDefinition(const FString& InDefinition) override;
	virtual bool Activate() override;
	virtual bool Validate(const FString& InCLDescription, const TArray<FSCFileRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags) override;
	virtual void Tick(float InDeltaTime) override;
	virtual const FString& GetValidatorTypeName() const override { return SubmitToolParseConstants::JiraQueryValidator; }
	virtual bool GetShowPopupWhenFailed() const override;
	virtual const FString GetPopupMessageWhenFailedText() const override;
	virtual const TArray<FAnalyticsEventAttribute> GetTelemetryAttributes() const override;
	virtual void SetQueued(bool InbForceRun = false) override;
	/// With bRequireJiraLogin and no Jira credentials, stays queued while asking the user to log in.
	virtual bool CanStartTask() const override;
	virtual FString GetQueuedStatusDetail() const override;
	/// Refresh button that re-queries Jira, e.g. after the user resolved a matching issue there.
	virtual TSharedPtr<SWidget> GetValidatorUI() const override;

protected:
	/// Deliberately keeps the in-flight query alive: cancelling a run (description edit, requeue) must not waste the HTTP request.
	virtual void StopInternalValidations() override {}
	virtual TSharedPtr<IJqlQuerySource> GetQuerySource() const;
	virtual bool IsHeadless() const;
	virtual bool IsTestMode() const;
	virtual double GetCurrentTimeSeconds() const;

	/// Issues the JQL request unless one is pending or a response is already cached. Called from Activate to warm the cache and from Validate.
	void StartQuery();
	void CancelActiveQuery();
	void OnQueryComplete(const FJqlQueryResponse& InResponse);
	/// Queues to ask for a login when allowed, otherwise skips or fails as the run mode requires.
	void OnJiraNotConnected();
	void OnCredentialsChanged(bool bInAvailable);
	/// Whether the refresh button can queue a run: enabled, applicable, idle and not headless.
	bool CanRefresh() const;
	/// Queues a forced run through the validation task graph, which bypasses the cached response (see SetQueued).
	void RequestRefresh() const;
	void SkipWithWarning(const FString& InReason);
	/// For a query that errored or timed out: re-evaluates the cached response when there is one (a failed refresh), otherwise skips with a warning.
	void EvaluateCachedOrSkip(const FString& InReason);
	bool ShouldRequestLogin() const;
	bool NeedsLogin() const;
	void PromptForLogin() const;
	void OnLoginPromptAnswered(EDialogFactoryResult InResult);
	void OnLoginComplete(bool bInSuccess, const FString& InFailureReason);
	void EndLoginWithFailure(const FString& InReason) const;
	/// Ends the login attempt and dismisses its prompt if still open.
	void CloseLoginPrompt() const;
	bool HasLoginTimedOut() const;
	void FailJiraUnavailable(const FString& InReason);
	FString FormatIssue(const FJiraIssue& InIssue, const FString& InTemplate) const;
	FString GetIssueUrlTextblock(const FJiraIssue& InIssue) const;

	/// Locates the AddressedIssuesTagId tag among the CL tags for this run.
	void BindAddressedIssuesTag(const TArray<const FTag*>& InTags);
	/// Issue keys currently referenced by the addressed-issues tag (empty when the tag is absent, disabled or not configured).
	TArray<FString> GetAddressedIssueKeys() const;
	static bool IsAddressedBy(const FJiraIssue& InIssue, const TArray<FString>& InTagValues);
	/// Splits LastResponse.Issues into outstanding/addressed against the current tag values and finishes the validation accordingly.
	void EvaluateIssues();

	/// Query in flight, if any. Outlives a cancelled run (see StopInternalValidations); reset on completion, timeout, credentials change and destruction.
	TSharedPtr<FJqlQueryOperation> ActiveOp;
	/// Last successful response for this session. Runs re-evaluate it instead of querying Jira; a forced run bypasses it
	/// until the new response arrives, and a credentials change clears it.
	TOptional<FJqlQueryResponse> CachedResponse;
	/// Set by a forced SetQueued; the next Validate cancels any query in flight and sets bBypassCache.
	bool bForceRequery = false;
	/// Runs query Jira instead of using CachedResponse. Cleared only by a successful response or by falling back to the cache
	/// on an error/timeout while running. A refresh abandoned any other way (run cancelled, login declined/failed, not connected)
	/// keeps it set, so the next run queries Jira again, as when the forced run used to drop the cache.
	bool bBypassCache = false;
	/// Response evaluated by the current/last run. Empty Issues unless it succeeded with matches.
	FJqlQueryResponse LastResponse;
	/// LastResponse.Issues not referenced by the CL.
	TArray<FJiraIssue> OutstandingIssues;
	/// LastResponse.Issues referenced by the CL's addressed-issues tag.
	TArray<FJiraIssue> AddressedIssues;
	const FTag* AddressedIssuesTag = nullptr;
	/// Set while a prompt or browser login is outstanding; callbacks hold it weakly so late ones are ignored.
	/// The login-wait members are mutable because CanStartTask, which is const, starts the wait.
	mutable TSharedPtr<bool> LoginAttempt;
	mutable TWeakPtr<SWindow> LoginPromptWindow;
	/// Start of the current wait (prompt shown, then browser login started). Not accumulated from Tick, which does not run while queued.
	mutable double LoginStartTime = 0.0;
	mutable bool bLoginInBrowser = false;
	/// Why the login did not happen; the next run fails with it and clears it.
	mutable TOptional<FString> LoginFailureReason;
	/// Selects JiraUnavailablePopupMessage.
	bool bJiraUnavailable = false;
	FDelegateHandle CredentialsChangedHandle;
	TWeakPtr<IJqlQuerySource> BoundSource;
};
