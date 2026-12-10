// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JiraQueryValidator.h"

#include "AnalyticsEventAttribute.h"
#include "CommandLine/CmdLineParameters.h"
#include "HAL/PlatformTime.h"
#include "Logic/Services/Interfaces/ICredentialsService.h"
#include "Logic/Services/Interfaces/IDialogService.h"
#include "Logic/Services/Interfaces/ITasksService.h"
#include "Logic/Validators/ValidatorFactory.h"
#include "Logging/SubmitToolLog.h"
#include "Misc/StringOutputDevice.h"
#include "Models/ModelInterface.h"
#include "View/SubmitToolStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "JiraQueryValidator"

REGISTER_VALIDATOR_TYPE(SubmitToolParseConstants::JiraQueryValidator, FJiraQueryValidator)

FJiraQueryValidator::FJiraQueryValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition)
: FValidatorBase(InNameId, InParameters, InServiceProvider, InDefinition)
{
	ParseDefinition(InDefinition);
}

FJiraQueryValidator::~FJiraQueryValidator()
{
	CloseLoginPrompt();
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
	if (ActiveOp.IsValid() || (CachedResponse.IsSet() && !bBypassCache))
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
	bJiraUnavailable = false;
	BindAddressedIssuesTag(InTags);

	if (LoginFailureReason.IsSet())
	{
		const FString Reason = LoginFailureReason.GetValue();
		LoginFailureReason.Reset();
		FailJiraUnavailable(Reason);
		return true;
	}

	if (bForceRequery)
	{
		// Keep the cached response until the new one arrives so a failed refresh can fall back to it.
		bForceRequery = false;
		bBypassCache = true;
		CancelActiveQuery();
	}

	if (CachedResponse.IsSet() && !bBypassCache)
	{
		UE_LOGF(LogValidators, Log, "[%ls] Re-evaluating the Jira result cached for this session (use the refresh button to query again).", *GetValidatorName());
		LastResponse = CachedResponse.GetValue();
		EvaluateIssues();
		return true;
	}

	if (!GetQuerySource())
	{
		EvaluateCachedOrSkip(TEXT("Jira service unavailable"));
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
		bBypassCache = false;
		CloseLoginPrompt();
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
			OnJiraNotConnected();
			return;

		case EJqlQueryResult::Error:
			EvaluateCachedOrSkip(InResponse.Error);
			return;

		case EJqlQueryResult::Success:
			break;
	}

	LastResponse = InResponse;
	EvaluateIssues();
}

void FJiraQueryValidator::OnJiraNotConnected()
{
	if (NeedsLogin())
	{
		SetQueued();
		return;
	}

	TSharedPtr<IJqlQuerySource> Source = GetQuerySource();
	const bool bCanJiraLogin = Source && Source->CanRequestLogin();
	if (bCanJiraLogin && IsHeadless())
	{
		// Headless never prompts; the hint has to reach the events file, which only carries LogFailure messages.
		if (GetTypedDefinition<FJiraQueryValidatorDefinition>()->bRequireJiraLogin)
		{
			FailJiraUnavailable(TEXT("Jira is not connected; run SubmitTool -jira-login (affects runs started afterwards)"));
			return;
		}
		LogFailure(FString::Printf(TEXT("[%s] Jira is not connected; check not performed. Run SubmitTool -jira-login to enable it (affects runs started afterwards)."), *GetValidatorName()), /*bForceWarning=*/true);
		Skip();
		return;
	}

	const TCHAR* JiraLoginHint = bCanJiraLogin ? TEXT(" (or run SubmitTool -jira-login for runs started afterwards)") : TEXT("");
	UE_LOGF(LogValidators, Log, "[%ls] Jira is not connected; check not performed. Connect Jira from the Jira tag search to enable it%ls.", *GetValidatorName(), JiraLoginHint);
	UE_LOGF(LogValidatorsResult, Log, "[%ls] Jira is not connected; check not performed. Connect Jira from the Jira tag search to enable it%ls.", *GetValidatorName(), JiraLoginHint);
	Skip();
}

void FJiraQueryValidator::SetQueued(bool InbForceRun)
{
	// FValidatorBase::StartValidation consumes its own bForceRun before Validate runs, so remember the request here.
	bForceRequery |= InbForceRun;
	LoginFailureReason.Reset();
	if (LoginAttempt.IsValid() && HasLoginTimedOut())
	{
		CloseLoginPrompt();
	}
	FValidatorBase::SetQueued(InbForceRun);
}

bool FJiraQueryValidator::CanStartTask() const
{
	if (!FValidatorBase::CanStartTask())
	{
		return false;
	}
	if (LoginFailureReason.IsSet() || !NeedsLogin())
	{
		return true;
	}

	if (!LoginAttempt.IsValid())
	{
		PromptForLogin();
	}
	else if (HasLoginTimedOut())
	{
		const float LoginTimeout = GetTypedDefinition<FJiraQueryValidatorDefinition>()->JiraLoginTimeoutSeconds;
		EndLoginWithFailure(bLoginInBrowser
			? FString::Printf(TEXT("the Jira login did not complete within %.0f seconds"), LoginTimeout)
			: FString::Printf(TEXT("the Jira login prompt was not answered within %.0f seconds"), LoginTimeout));
	}
	return LoginFailureReason.IsSet();
}

FString FJiraQueryValidator::GetQueuedStatusDetail() const
{
	return LoginAttempt.IsValid() ? FString(TEXT("Waiting for Jira login")) : FString();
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
	LogFailure(FString::Printf(TEXT("[%s] %s"), *GetValidatorName(), *QueryDefinition->IssuesFoundMessage));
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

bool FJiraQueryValidator::ShouldRequestLogin() const
{
	// -test-mode's null dialog service auto-picks the first button, which would open a browser.
	TSharedPtr<IJqlQuerySource> Source = GetQuerySource();
	return GetTypedDefinition<FJiraQueryValidatorDefinition>()->bRequireJiraLogin && Source && Source->CanRequestLogin()
		&& !IsHeadless() && !IsTestMode();
}

bool FJiraQueryValidator::NeedsLogin() const
{
	// A cached result needs no login, unless a refresh is bypassing it.
	if (!IsEnabled() || (CachedResponse.IsSet() && !bBypassCache) || !ShouldRequestLogin())
	{
		return false;
	}
	TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	TSharedPtr<ICredentialsService> Credentials = Provider ? Provider->GetService<ICredentialsService>() : nullptr;
	return Credentials && !Credentials->HasJiraCredentials();
}

void FJiraQueryValidator::PromptForLogin() const
{
	TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	TSharedPtr<IDialogService> Dialogs = Provider ? Provider->GetService<IDialogService>() : nullptr;
	if (!Dialogs)
	{
		LoginFailureReason = TEXT("the Jira login prompt is unavailable");
		return;
	}

	CloseLoginPrompt();
	LoginAttempt = MakeShared<bool>(true);
	LoginStartTime = GetCurrentTimeSeconds();
	bLoginInBrowser = false;
	UE_LOGF(LogValidators, Log, "[%ls] Jira is not connected; asking to log in.", *GetValidatorName());
	LoginPromptWindow = Dialogs->ShowDialogAsync(
		FText::FromString(GetValidatorName() + TEXT(" - Jira login required")),
		FText::FromString(TEXT("This check needs to query Jira, but you are not logged in.\nLog in to Jira in your browser to run it; otherwise the check fails.")),
		{ TEXT("Log in to Jira"), TEXT("Not now") },
		[WeakAttempt = TWeakPtr<bool>(LoginAttempt), MutableThis = const_cast<FJiraQueryValidator*>(this)](EDialogFactoryResult InResult)
		{
			if (WeakAttempt.IsValid())
			{
				MutableThis->OnLoginPromptAnswered(InResult);
			}
		});
}

void FJiraQueryValidator::OnLoginPromptAnswered(EDialogFactoryResult InResult)
{
	LoginPromptWindow.Reset();
	TSharedPtr<IJqlQuerySource> Source = GetQuerySource();
	if (InResult != EDialogFactoryResult::FirstButton || !Source)
	{
		EndLoginWithFailure(Source ? TEXT("the Jira login was declined") : TEXT("the Jira service is unavailable"));
		return;
	}

	// Started even if the validator was cancelled meanwhile: the login's credentials broadcast queues it again.
	UE_LOGF(LogValidators, Log, "[%ls] Waiting for the Jira login in the browser.", *GetValidatorName());
	LoginStartTime = GetCurrentTimeSeconds();
	bLoginInBrowser = true;
	Source->RequestLogin([this, WeakAttempt = TWeakPtr<bool>(LoginAttempt)](bool bInSuccess, const FString& InFailureReason)
	{
		if (WeakAttempt.IsValid())
		{
			OnLoginComplete(bInSuccess, InFailureReason);
		}
	});
}

void FJiraQueryValidator::OnLoginComplete(bool bInSuccess, const FString& InFailureReason)
{
	if (bInSuccess)
	{
		CloseLoginPrompt();
		return;
	}
	EndLoginWithFailure(InFailureReason.IsEmpty() ? FString(TEXT("the Jira login failed")) : FString::Printf(TEXT("the Jira login failed: %s"), *InFailureReason));
}

void FJiraQueryValidator::EndLoginWithFailure(const FString& InReason) const
{
	CloseLoginPrompt();
	if (State == EValidationStates::Queued)
	{
		LoginFailureReason = InReason;
	}
}

void FJiraQueryValidator::CloseLoginPrompt() const
{
	// Reset first so the ClosedWithX reported by destroying the window is ignored.
	LoginAttempt.Reset();
	if (TSharedPtr<SWindow> Window = LoginPromptWindow.Pin())
	{
		Window->RequestDestroyWindow();
	}
	LoginPromptWindow.Reset();
}

bool FJiraQueryValidator::HasLoginTimedOut() const
{
	const float LoginTimeout = GetTypedDefinition<FJiraQueryValidatorDefinition>()->JiraLoginTimeoutSeconds;
	return LoginTimeout > 0 && GetCurrentTimeSeconds() - LoginStartTime >= LoginTimeout;
}

void FJiraQueryValidator::FailJiraUnavailable(const FString& InReason)
{
	bJiraUnavailable = true;
	LogFailure(FString::Printf(TEXT("[%s] Could not query Jira: %s."), *GetValidatorName(), *InReason));
	ValidationFinished(false);
}

void FJiraQueryValidator::OnCredentialsChanged(bool bInAvailable)
{
	// The cached result and any pending query belong to the previous account, whatever state the validator is in.
	CachedResponse.Reset();
	CancelActiveQuery();
	if (bInAvailable)
	{
		CloseLoginPrompt();
	}
	if (!IsEnabled() || State == EValidationStates::Not_Applicable)
	{
		return;
	}
	if (State == EValidationStates::Running)
	{
		if (!bInAvailable)
		{
			OnJiraNotConnected();
			return;
		}
		UE_LOGF(LogValidators, Log, "[%ls] Jira credentials changed during the query; check cancelled.", *GetValidatorName());
		Skip();
	}

	// Jira just became available (possibly as a different account): run the check again. A disconnect leaves the last
	// result in place. The tickets it describes still exist and the next login re-runs the query anyway.
	if (bInAvailable)
	{
		RequestRefresh();
	}
}

bool FJiraQueryValidator::CanRefresh() const
{
	return IsEnabled() && State != EValidationStates::Not_Applicable && !GetIsRunningOrQueued() && !IsHeadless();
}

void FJiraQueryValidator::RequestRefresh() const
{
	TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
	if (TSharedPtr<ITasksService> Tasks = Provider ? Provider->GetService<ITasksService>(TEXT("ValidationService")) : nullptr)
	{
		Tasks->QueueSingle(GetValidatorNameId(), /*bForceRun=*/true);
	}
}

TSharedPtr<SWidget> FJiraQueryValidator::GetValidatorUI() const
{
	// Same footprint as the other validator row buttons (see FPreflightValidator::GetValidatorUI).
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.0f, 0.0f, 2.0f, 0.0f)
		[
			SNew(SBox)
			.MinDesiredWidth(22)
			.MaxDesiredWidth(35)
			.MinDesiredHeight(20)
			[
				SNew(SButton)
				.ContentPadding(-5)
				.IsEnabled_Lambda([this] { return FModelInterface::GetInputEnabled() && CanRefresh(); })
				.IsFocusable(true)
				.ToolTipText(LOCTEXT("RefreshTooltip", "Query Jira again. Results are cached for this session, so use this after updating the matching issues in Jira."))
				.OnClicked_Lambda([this]()
				{
					RequestRefresh();
					return FReply::Handled();
				})
				[
					SNew(SBox)
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Center)
					.MaxDesiredHeight(12)
					.MaxDesiredWidth(12)
					[
						SNew(SImage)
						.Image(FSubmitToolStyle::Get().GetBrush("AppIcon.Refresh"))
					]
				]
			]
		];
}

void FJiraQueryValidator::Tick(float InDeltaTime)
{
	// Deliberately bypasses FValidatorBase::Tick: a Jira timeout must resolve to Skipped, not the popup-eligible Timeout state.
	RunTime += InDeltaTime;
	if (Definition->TimeoutLimit > 0 && RunTime >= Definition->TimeoutLimit && State == EValidationStates::Running)
	{
		CancelActiveQuery();
		EvaluateCachedOrSkip(TEXT("timeout"));
	}
}

void FJiraQueryValidator::EvaluateCachedOrSkip(const FString& InReason)
{
	if (!CachedResponse.IsSet())
	{
		SkipWithWarning(InReason);
		return;
	}

	// A cached response only reaches here while bBypassCache is set (it otherwise short-circuits Validate): a refresh, or a
	// later run after a refresh was abandoned (see bBypassCache). Later runs go back to the cache; the refresh button can be used again.
	bBypassCache = false;
	UE_LOGF(LogValidators, Warning, "[%ls] Jira refresh failed (%ls); using the previous result.", *GetValidatorName(), *InReason);
	UE_LOGF(LogValidatorsResult, Warning, "[%ls] Jira refresh failed (%ls); using the previous result.", *GetValidatorName(), *InReason);
	LastResponse = CachedResponse.GetValue();
	EvaluateIssues();
}

bool FJiraQueryValidator::GetShowPopupWhenFailed() const
{
	if (!IsEnabled() || State != EValidationStates::Failed)
	{
		return false;
	}
	if (bJiraUnavailable)
	{
		return !GetTypedDefinition<FJiraQueryValidatorDefinition>()->JiraUnavailablePopupMessage.IsEmpty();
	}
	return !Definition->PopupMessageWhenFailed.IsEmpty() && (!OutstandingIssues.IsEmpty() || LastResponse.bTruncated);
}

const FString FJiraQueryValidator::GetPopupMessageWhenFailedText() const
{
	if (bJiraUnavailable)
	{
		return GetTypedDefinition<FJiraQueryValidatorDefinition>()->JiraUnavailablePopupMessage;
	}

	TArray<FString> IssueUrls;
	for (const FJiraIssue& Issue : OutstandingIssues)
	{
		IssueUrls.Add(GetIssueUrlTextblock(Issue));
	}
	if (LastResponse.bTruncated)
	{
		IssueUrls.Add(TEXT("and more not returned by Jira"));
	}
	return Definition->PopupMessageWhenFailed.Replace(TEXT("$(JiraIssueUrls)"), *FString::Join(IssueUrls, TEXT(" - ")));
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

bool FJiraQueryValidator::IsTestMode() const
{
	return FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::TestMode);
}

double FJiraQueryValidator::GetCurrentTimeSeconds() const
{
	return FPlatformTime::Seconds();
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
		TEXT("AddressedIssueKeys"), FString::Join(AddressedIssueKeys, TEXT(",")),
		TEXT("JiraUnavailable"), bJiraUnavailable));
	return Attributes;
}

#undef LOCTEXT_NAMESPACE
