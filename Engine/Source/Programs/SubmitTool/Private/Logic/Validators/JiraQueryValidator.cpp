// Copyright Epic Games, Inc. All Rights Reserved.

#include "JiraQueryValidator.h"

#include "AnalyticsEventAttribute.h"
#include "CommandLine/CmdLineParameters.h"
#include "Logic/TasksService.h"
#include "Logic/Validators/ValidatorFactory.h"
#include "Logging/SubmitToolLog.h"
#include "Misc/StringOutputDevice.h"
#include "Models/ModelInterface.h"

REGISTER_VALIDATOR_TYPE(SubmitToolParseConstants::JiraQueryValidator, FJiraQueryValidator)

FJiraQueryValidator::FJiraQueryValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition)
: FValidatorBase(InNameId, InParameters, InServiceProvider, InDefinition)
{
	ParseDefinition(InDefinition);
}

FJiraQueryValidator::~FJiraQueryValidator()
{
	CancelActiveQuery();
	if (TSharedPtr<IJqlQuerySource> Source = BoundSource.Pin())
	{
		Source->OnJiraCredentialsStateChanged().Remove(CredentialsChangedHandle);
	}
}

void FJiraQueryValidator::ParseDefinition(const FString& InDefinition)
{
	FStringOutputDevice Errors;
	Definition = MakeUnique<FJiraQueryValidatorDefinition>();
	FJiraQueryValidatorDefinition* ModifiableDefinition = const_cast<FJiraQueryValidatorDefinition*>(GetTypedDefinition<FJiraQueryValidatorDefinition>());
	FJiraQueryValidatorDefinition::StaticStruct()->ImportText(*InDefinition, ModifiableDefinition, nullptr, 0, &Errors, FJiraQueryValidatorDefinition::StaticStruct()->GetName());
	if (!Errors.IsEmpty())
	{
		UE_LOGF(LogSubmitTool, Error, "[%ls] Error loading parameter file %ls", *GetValidatorName(), *Errors);
		FModelInterface::SetErrorState();
	}
}

bool FJiraQueryValidator::Activate()
{
	TSharedPtr<IJqlQuerySource> Source = GetQuerySource();
	bIsValidSetup = FValidatorBase::Activate() && Source.IsValid() && !GetTypedDefinition<FJiraQueryValidatorDefinition>()->Jql.IsEmpty();
	if (bIsValidSetup && !CredentialsChangedHandle.IsValid())
	{
		BoundSource = Source;
		CredentialsChangedHandle = Source->OnJiraCredentialsStateChanged().AddRaw(this, &FJiraQueryValidator::OnCredentialsChanged);
	}
	return bIsValidSetup;
}

bool FJiraQueryValidator::Validate(const FString& InCLDescription, const TArray<FSCFileRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags)
{
	LastResponse = FJqlQueryResponse();
	if (IsHeadless())
	{
		UE_LOGF(LogValidators, Log, "[%ls] Running headless (-validate); Jira query check not performed.", *GetValidatorName());
		Skip();
		return true;
	}

	TSharedPtr<IJqlQuerySource> Source = GetQuerySource();
	if (!Source)
	{
		SkipWithWarning(TEXT("Jira service unavailable"));
		return true;
	}

	const FJiraQueryValidatorDefinition* QueryDefinition = GetTypedDefinition<FJiraQueryValidatorDefinition>();
	CancelActiveQuery();
	// The callback captures raw this; Cancel() (called from the destructor and StopInternalValidations) clears it before this can dangle.
	// QueryJql may complete synchronously, so only keep the operation if we are still waiting on it.
	TSharedPtr<FJqlQueryOperation> Operation = Source->QueryJql(QueryDefinition->Jql, QueryDefinition->MaxResults, { TEXT("key"), TEXT("summary"), TEXT("status"), TEXT("issuetype"), TEXT("priority") },
																[this](const FJqlQueryResponse& InResponse) { OnQueryComplete(InResponse); });
	if (State == EValidationStates::Running)
	{
		ActiveOp = Operation;
	}
	return true;
}

void FJiraQueryValidator::OnQueryComplete(const FJqlQueryResponse& InResponse)
{
	ActiveOp.Reset();
	if (State != EValidationStates::Running)
	{
		return;
	}

	switch (InResponse.Result)
	{
		case EJqlQueryResult::Cancelled:
			return;

		case EJqlQueryResult::NoCredentials:
			UE_LOGF(LogValidators, Log, "[%ls] Jira is not connected; check not performed. Connect Jira from the Jira tag search to enable it.", *GetValidatorName());
			UE_LOGF(LogValidatorsResult, Log, "[%ls] Jira is not connected; check not performed. Connect Jira from the Jira tag search to enable it.", *GetValidatorName());
			Skip();
			return;

		case EJqlQueryResult::Error:
			SkipWithWarning(InResponse.Error);
			return;

		case EJqlQueryResult::Success:
			break;
	}

	LastResponse = InResponse;
	const FJiraQueryValidatorDefinition* QueryDefinition = GetTypedDefinition<FJiraQueryValidatorDefinition>();
	if (LastResponse.Issues.IsEmpty())
	{
		UE_LOGF(LogValidators, Log, "[%ls] %ls", *GetValidatorName(), *QueryDefinition->NoIssuesMessage);
		UE_LOGF(LogValidatorsResult, Log, "[%ls] %ls", *GetValidatorName(), *QueryDefinition->NoIssuesMessage);
		ValidationFinished(true);
		return;
	}

	LogFailure(FString::Printf(TEXT("[%s] %s"), *GetValidatorName(), *QueryDefinition->IssuesFoundMessage.Replace(TEXT("$(IssueCountText)"), *GetIssueCountText())));
	for (const FJiraIssue& Issue : LastResponse.Issues)
	{
		LogFailure(FString::Printf(TEXT("[%s] %s"), *GetValidatorName(), *FormatIssue(Issue)));
	}
	ValidationFinished(false);
}

void FJiraQueryValidator::SkipWithWarning(const FString& InReason)
{
	LogFailure(FString::Printf(TEXT("[%s] Could not query Jira (%s); check not performed this run."), *GetValidatorName(), *InReason), /*bForceWarning=*/true);
	Skip();
}

void FJiraQueryValidator::OnCredentialsChanged(bool bInAvailable)
{
	if (!IsEnabled() || State == EValidationStates::Not_Applicable)
	{
		return;
	}
	if (State == EValidationStates::Running)
	{
		CancelActiveQuery();
		UE_LOGF(LogValidators, Log, "[%ls] Jira credentials changed during the query; check cancelled.", *GetValidatorName());
		Skip();
	}

	// Jira just became available (possibly as a different account): run the check again. A disconnect leaves the last
	// result in place. The tickets it describes still exist and the next login re-runs the query anyway.
	if (bInAvailable)
	{
		TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
		if (TSharedPtr<FTasksService> Tasks = Provider ? Provider->GetService<FTasksService>(TEXT("ValidationService")) : nullptr)
		{
			Tasks->QueueSingle(GetValidatorNameId(), /*bForceRun=*/true);
		}
	}
}

void FJiraQueryValidator::Tick(float InDeltaTime)
{
	// Deliberately bypasses FValidatorBase::Tick: a Jira timeout must resolve to Skipped, not the popup-eligible Timeout state.
	RunTime += InDeltaTime;
	if (Definition->TimeoutLimit > 0 && RunTime >= Definition->TimeoutLimit && State == EValidationStates::Running)
	{
		CancelActiveQuery();
		SkipWithWarning(TEXT("timeout"));
	}
}

bool FJiraQueryValidator::GetShowPopupWhenFailed() const
{
	return IsEnabled() && !Definition->PopupMessageWhenFailed.IsEmpty() && State == EValidationStates::Failed && !LastResponse.Issues.IsEmpty();
}

const FString FJiraQueryValidator::GetPopupMessageWhenFailedText() const
{
	TArray<FString> IssueUrls;
	for (const FJiraIssue& Issue : LastResponse.Issues)
	{
		IssueUrls.Add(GetIssueUrlTextblock(Issue));
	}
	return Definition->PopupMessageWhenFailed
		.Replace(TEXT("$(JiraIssueUrls)"), *FString::Join(IssueUrls, TEXT(" - ")))
		.Replace(TEXT("$(JiraIssueCountText)"), *GetIssueCountText());
}

FString FJiraQueryValidator::GetIssueCountText() const
{
	return LastResponse.bTruncated ? FString::Printf(TEXT("more than %d"), LastResponse.Issues.Num()) : FString::FromInt(LastResponse.Issues.Num());
}

FString FJiraQueryValidator::FormatIssue(const FJiraIssue& InIssue) const
{
	return GetTypedDefinition<FJiraQueryValidatorDefinition>()->IssueMessage
		.Replace(TEXT("$(IssueKey)"), *InIssue.Key)
		.Replace(TEXT("$(IssueSummary)"), *InIssue.Summary)
		.Replace(TEXT("$(IssueStatus)"), *InIssue.Status)
		.Replace(TEXT("$(IssueUrl)"), *InIssue.Link);
}

FString FJiraQueryValidator::GetIssueUrlTextblock(const FJiraIssue& InIssue) const
{
	return FString::Printf(TEXT("<a id=\"browser\" style=\"Hyperlink\" href=\"%s\">%s</>"), *InIssue.Link, *InIssue.Key);
}

void FJiraQueryValidator::CancelActiveQuery()
{
	if (ActiveOp)
	{
		ActiveOp->Cancel();
		ActiveOp.Reset();
	}
}

TSharedPtr<IJqlQuerySource> FJiraQueryValidator::GetQuerySource() const
{
	TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	return Provider ? Provider->GetService<IJqlQuerySource>() : nullptr;
}

bool FJiraQueryValidator::IsHeadless() const
{
	return FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate);
}

const TArray<FAnalyticsEventAttribute> FJiraQueryValidator::GetTelemetryAttributes() const
{
	TArray<FString> IssueKeys;
	for (const FJiraIssue& Issue : LastResponse.Issues)
	{
		IssueKeys.Add(Issue.Key);
	}
	TArray<FAnalyticsEventAttribute> Attributes = FValidatorBase::GetTelemetryAttributes();
	Attributes.Append(MakeAnalyticsEventAttributeArray(
		TEXT("IssueCount"), IssueKeys.Num(),
		TEXT("IssueKeys"), FString::Join(IssueKeys, TEXT(","))));
	return Attributes;
}
