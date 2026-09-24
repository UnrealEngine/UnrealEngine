// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logic/Validators/ValidatorBase.h"
#include "Logic/Services/Interfaces/IJqlQuerySource.h"

namespace SubmitToolParseConstants
{
	const FString JiraQueryValidator = TEXT("JiraQueryValidator");
}

/// Runs a JQL query as the current Jira user and warns when it returns any issues.
/// Account-level check that queries Jira once per session: the successful response is cached and later runs only re-apply the filtering below.
/// Issues whose key is referenced by the CL's AddressedIssuesTagId tag (default #jira) do not fail the validator
/// Skipped (never failed) when Jira is unavailable.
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

protected:
	/// Deliberately keeps the in-flight query alive: cancelling a run (description edit, requeue) must not waste the HTTP request.
	virtual void StopInternalValidations() override {}
	virtual TSharedPtr<IJqlQuerySource> GetQuerySource() const;
	virtual bool IsHeadless() const;

	/// Issues the JQL request unless one is pending or a response is already cached. Called from Activate to warm the cache and from Validate.
	void StartQuery();
	void CancelActiveQuery();
	void OnQueryComplete(const FJqlQueryResponse& InResponse);
	void OnCredentialsChanged(bool bInAvailable);
	void SkipWithWarning(const FString& InReason);
	FString GetIssueCountText() const;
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
	/// Last successful response for this session. Runs re-evaluate it instead of querying Jira until a forced run or a credentials change clears it.
	TOptional<FJqlQueryResponse> CachedResponse;
	/// Set by a forced SetQueued; the next Validate drops the cache and queries again.
	bool bForceRequery = false;
	/// Response evaluated by the current/last run. Empty Issues unless it succeeded with matches.
	FJqlQueryResponse LastResponse;
	/// LastResponse.Issues not referenced by the CL.
	TArray<FJiraIssue> OutstandingIssues;
	/// LastResponse.Issues referenced by the CL's addressed-issues tag.
	TArray<FJiraIssue> AddressedIssues;
	const FTag* AddressedIssuesTag = nullptr;
	FDelegateHandle CredentialsChangedHandle;
	TWeakPtr<IJqlQuerySource> BoundSource;
};
