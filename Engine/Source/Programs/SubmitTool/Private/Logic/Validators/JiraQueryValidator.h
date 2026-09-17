// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logic/Validators/ValidatorBase.h"
#include "Logic/Services/Interfaces/IJqlQuerySource.h"

namespace SubmitToolParseConstants
{
	const FString JiraQueryValidator = TEXT("JiraQueryValidator");
}

/// Runs a JQL query as the current Jira user and warns when it returns any issues.
/// Account-level check: configure with TaskArea=Session so it applies regardless of CL files and runs once per session.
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

protected:
	virtual void StopInternalValidations() override { CancelActiveQuery(); }
	virtual TSharedPtr<IJqlQuerySource> GetQuerySource() const;
	virtual bool IsHeadless() const;

	void CancelActiveQuery();
	void OnQueryComplete(const FJqlQueryResponse& InResponse);
	void OnCredentialsChanged(bool bInAvailable);
	void SkipWithWarning(const FString& InReason);
	FString GetIssueCountText() const;
	FString FormatIssue(const FJiraIssue& InIssue) const;
	FString GetIssueUrlTextblock(const FJiraIssue& InIssue) const;

	TSharedPtr<FJqlQueryOperation> ActiveOp;
	/// Result of the last completed query; empty Issues unless it succeeded with matches. Drives the popup and telemetry.
	FJqlQueryResponse LastResponse;
	FDelegateHandle CredentialsChangedHandle;
	TWeakPtr<IJqlQuerySource> BoundSource;
};
