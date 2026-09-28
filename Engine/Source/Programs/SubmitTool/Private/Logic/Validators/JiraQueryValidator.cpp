// Copyright Epic Games, Inc. All Rights Reserved.

#include "JiraQueryValidator.h"

#include "AnalyticsEventAttribute.h"
#include "CommandLine/CmdLineParameters.h"
#include "Logic/Services/Interfaces/ITasksService.h"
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
	// Not while Running: StartValidation re-activates an invalid setup after entering Running but before Validate binds the
	// tags, and a synchronous completion here would evaluate against stale tags and finish the run early.
	if (bIsValidSetup && !IsHeadless() && State != EValidationStates::Running)
	{
		// Changelist validators are not queued at CL load while every tag is empty, which is how most users start. Warm the
		// cache now so the first run, typically at their first #jira edit, evaluates instantly instead of waiting on Jira.
		StartQuery();
	}
	return bIsValidSetup;
}

void FJiraQueryValidator::StartQuery()
{
	if (ActiveOp.IsValid() || CachedResponse.IsSet())
	{
		return;
	}
	TSharedPtr<IJqlQuerySource> Source = GetQuerySource();
	if (!Source)
	{
		return;
	}

	const FJiraQueryValidatorDefinition* QueryDefinition = GetTypedDefinition<FJiraQueryValidatorDefinition>();
	// The callback captures raw this; the destructor cancels the operation before this can dangle.
	// QueryJql may complete synchronously (Complete() consumes OnComplete), in which case OnQueryComplete already ran and there is nothing to wait on.
	TSharedPtr<FJqlQueryOperation> Operation = Source->QueryJql(QueryDefinition->Jql, QueryDefinition->MaxResults, { TEXT("key"), TEXT("summary"), TEXT("status"), TEXT("issuetype"), TEXT("priority") },
																[this](const FJqlQueryResponse& InResponse) { OnQueryComplete(InResponse); });
	if (Operation.IsValid() && Operation->OnComplete)
	{
		ActiveOp = Operation;
	}
}

bool FJiraQueryValidator::Validate(const FString& InCLDescription, const TArray<FSCFileRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags)
{
	LastResponse = FJqlQueryResponse();
	OutstandingIssues.Reset();
	AddressedIssues.Reset();
	BindAddressedIssuesTag(InTags);
	if (IsHeadless())
	{
		UE_LOGF(LogValidators, Log, "[%ls] Running headless (-validate); Jira query check not performed.", *GetValidatorName());
		Skip();
		return true;
	}

	if (bForceRequery)
	{
		bForceRequery = false;
		CachedResponse.Reset();
		CancelActiveQuery();
	}

	if (CachedResponse.IsSet())
	{
		UE_LOGF(LogValidators, Log, "[%ls] Re-evaluating the Jira result cached for this session (force run to query again).", *GetValidatorName());
		LastResponse = CachedResponse.GetValue();
		EvaluateIssues();
		return true;
	}

	if (!GetQuerySource())
	{
		SkipWithWarning(TEXT("Jira service unavailable"));
		return true;
	}

	if (ActiveOp.IsValid())
	{
		// Started by Activate or by a run that was cancelled while it was pending; attach to it rather than issuing a second request.
		UE_LOGF(LogValidators, Log, "[%ls] Waiting for the Jira query already in flight.", *GetValidatorName());
		return true;
	}

	StartQuery();
	return true;
}

void FJiraQueryValidator::OnQueryComplete(const FJqlQueryResponse& InResponse)
{
	ActiveOp.Reset();
	if (InResponse.Result == EJqlQueryResult::Success)
	{
		// Cache even when the run that started the query was cancelled meanwhile: the next run evaluates it without a new request.
		CachedResponse = InResponse;
	}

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
	EvaluateIssues();
}

void FJiraQueryValidator::SetQueued(bool InbForceRun)
{
	// FValidatorBase::StartValidation consumes its own bForceRun before Validate runs, so remember the request here.
	bForceRequery |= InbForceRun;
	FValidatorBase::SetQueued(InbForceRun);
}

void FJiraQueryValidator::EvaluateIssues()
{
	const FJiraQueryValidatorDefinition* QueryDefinition = GetTypedDefinition<FJiraQueryValidatorDefinition>();
	const TArray<FString> TagValues = GetAddressedIssueKeys();
	OutstandingIssues.Reset();
	AddressedIssues.Reset();
	for (const FJiraIssue& Issue : LastResponse.Issues)
	{
		(IsAddressedBy(Issue, TagValues) ? AddressedIssues : OutstandingIssues).Add(Issue);
	}

	for (const FJiraIssue& Issue : AddressedIssues)
	{
		const FString Message = FormatIssue(Issue, QueryDefinition->AddressedIssueMessage).Replace(TEXT("$(TagId)"), *QueryDefinition->AddressedIssuesTagId);
		UE_LOGF(LogValidators, Log, "[%ls] %ls", *GetValidatorName(), *Message);
		UE_LOGF(LogValidatorsResult, Log, "[%ls] %ls", *GetValidatorName(), *Message);
	}

	if (OutstandingIssues.IsEmpty() && !LastResponse.bTruncated)
	{
		UE_LOGF(LogValidators, Log, "[%ls] %ls", *GetValidatorName(), *QueryDefinition->NoIssuesMessage);
		UE_LOGF(LogValidatorsResult, Log, "[%ls] %ls", *GetValidatorName(), *QueryDefinition->NoIssuesMessage);
		ValidationFinished(true);
		return;
	}

	if (LastResponse.bTruncated)
	{
		// Issues past the first page were never seen, so they cannot be matched against the tag. A truncated page therefore
		// never passes, even when every returned issue is addressed.
		LogFailure(FString::Printf(TEXT("[%s] Jira returned more than %d matching issue(s); those beyond the first page could not be checked against the %s tag."), *GetValidatorName(), LastResponse.Issues.Num(), *QueryDefinition->AddressedIssuesTagId));
	}
	LogFailure(FString::Printf(TEXT("[%s] %s"), *GetValidatorName(), *QueryDefinition->IssuesFoundMessage.Replace(TEXT("$(IssueCountText)"), *GetIssueCountText())));
	for (const FJiraIssue& Issue : OutstandingIssues)
	{
		LogFailure(FString::Printf(TEXT("[%s] %s"), *GetValidatorName(), *FormatIssue(Issue, QueryDefinition->IssueMessage)));
	}
	ValidationFinished(false);
}

void FJiraQueryValidator::BindAddressedIssuesTag(const TArray<const FTag*>& InTags)
{
	const FString& TagId = GetTypedDefinition<FJiraQueryValidatorDefinition>()->AddressedIssuesTagId;
	AddressedIssuesTag = nullptr;
	if (TagId.IsEmpty())
	{
		return;
	}

	const FTag* const* Found = InTags.FindByPredicate([&TagId](const FTag* InTag) { return InTag != nullptr && InTag->Definition.GetTagId().Equals(TagId, ESearchCase::IgnoreCase); });
	AddressedIssuesTag = Found ? *Found : nullptr;
	if (AddressedIssuesTag == nullptr)
	{
		UE_LOGF(LogValidators, Verbose, "[%ls] Tag %ls is not configured; every matching issue is reported.", *GetValidatorName(), *TagId);
	}
}

bool FJiraQueryValidator::IsAddressedBy(const FJiraIssue& InIssue, const TArray<FString>& InTagValues)
{
	return InTagValues.ContainsByPredicate([&InIssue](const FString& InValue) { return InValue.Equals(InIssue.Key, ESearchCase::IgnoreCase); });
}

TArray<FString> FJiraQueryValidator::GetAddressedIssueKeys() const
{
	TArray<FString> Keys;
	if (AddressedIssuesTag != nullptr)
	{
		for (const FString& Value : AddressedIssuesTag->GetValues())
		{
			const FString Trimmed = Value.TrimStartAndEnd();
			if (!Trimmed.IsEmpty())
			{
				Keys.Add(Trimmed);
			}
		}
	}
	return Keys;
}

void FJiraQueryValidator::SkipWithWarning(const FString& InReason)
{
	LogFailure(FString::Printf(TEXT("[%s] Could not query Jira (%s); check not performed this run."), *GetValidatorName(), *InReason), /*bForceWarning=*/true);
	Skip();
}

void FJiraQueryValidator::OnCredentialsChanged(bool bInAvailable)
{
	// The cached result and any pending query belong to the previous account, whatever state the validator is in.
	CachedResponse.Reset();
	CancelActiveQuery();
	if (!IsEnabled() || State == EValidationStates::Not_Applicable)
	{
		return;
	}
	if (State == EValidationStates::Running)
	{
		UE_LOGF(LogValidators, Log, "[%ls] Jira credentials changed during the query; check cancelled.", *GetValidatorName());
		Skip();
	}

	// Jira just became available (possibly as a different account): run the check again. A disconnect leaves the last
	// result in place. The tickets it describes still exist and the next login re-runs the query anyway.
	if (bInAvailable)
	{
		TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
		if (TSharedPtr<ITasksService> Tasks = Provider ? Provider->GetService<ITasksService>(TEXT("ValidationService")) : nullptr)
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
	return IsEnabled() && !Definition->PopupMessageWhenFailed.IsEmpty() && State == EValidationStates::Failed && (!OutstandingIssues.IsEmpty() || LastResponse.bTruncated);
}

const FString FJiraQueryValidator::GetPopupMessageWhenFailedText() const
{
	TArray<FString> IssueUrls;
	for (const FJiraIssue& Issue : OutstandingIssues)
	{
		IssueUrls.Add(GetIssueUrlTextblock(Issue));
	}
	if (LastResponse.bTruncated)
	{
		IssueUrls.Add(TEXT("and more not returned by Jira"));
	}
	return Definition->PopupMessageWhenFailed
		.Replace(TEXT("$(JiraIssueUrls)"), *FString::Join(IssueUrls, TEXT(" - ")))
		.Replace(TEXT("$(JiraIssueCountText)"), *GetIssueCountText());
}

FString FJiraQueryValidator::GetIssueCountText() const
{
	// Truncation only proves more *matching* issues exist; after tag filtering, the outstanding count shown is a lower bound.
	// With nothing outstanding on the page the unseen issues are still at least one, and the tag is very unlikely to
	// reference an issue that was not returned, so report that one rather than passing.
	return LastResponse.bTruncated ? FString::Printf(TEXT("at least %d"), FMath::Max(OutstandingIssues.Num(), 1)) : FString::FromInt(OutstandingIssues.Num());
}

FString FJiraQueryValidator::FormatIssue(const FJiraIssue& InIssue, const FString& InTemplate) const
{
	return InTemplate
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
	for (const FJiraIssue& Issue : OutstandingIssues)
	{
		IssueKeys.Add(Issue.Key);
	}
	TArray<FString> AddressedIssueKeys;
	for (const FJiraIssue& Issue : AddressedIssues)
	{
		AddressedIssueKeys.Add(Issue.Key);
	}
	TArray<FAnalyticsEventAttribute> Attributes = FValidatorBase::GetTelemetryAttributes();
	Attributes.Append(MakeAnalyticsEventAttributeArray(
		TEXT("IssueCount"), IssueKeys.Num(),
		TEXT("IssueKeys"), FString::Join(IssueKeys, TEXT(",")),
		TEXT("AddressedIssueCount"), AddressedIssueKeys.Num(),
		TEXT("AddressedIssueKeys"), FString::Join(AddressedIssueKeys, TEXT(","))));
	return Attributes;
}
