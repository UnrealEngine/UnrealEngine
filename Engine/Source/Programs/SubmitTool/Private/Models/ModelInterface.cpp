// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModelInterface.h"
#include "Logic/ChangelistService.h"
#include "Logic/SwarmService.h"
#include "Lore/CrowdReviewService.h"
#include "Lore/LoreAttributes.h"
#include "Lore/LoreChangelistService.h"
#include "Lore/SubmitToolLore.h"
#include "Logic/TagService.h"
#include "Logic/P4LockdownService.h"
#include "Logic/CredentialsService.h"
#include "Algo/Compare.h"
#include "Algo/Transform.h"
#include "Models/SubmitToolUserPrefs.h"
#include "Logic/JiraService.h"
#include "Logic/PreflightService.h"
#include "Framework/Application/SlateApplication.h"
#include "Version/AppVersion.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Containers/Ticker.h"
#include "Configuration/Configuration.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Async/Async.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringOutputDevice.h"
#include "Logic/Services/Interfaces/ITelemetryService.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "CommandLine/CmdLineParameters.h"
#include "Logic/Validators/ValidatorFactory.h"
#include "Logic/Services/CacheDataService.h"
#include "Logic/Services/SourceControl/SubmitToolPerforce.h"
#include "Logic/Services/DialogService.h"
#include "SubmitToolCoreUtils.h"
#include "View/Widgets/FailedValidationsDialog.h"

constexpr float ShutdownSCCDrainSeconds = 2.f;
constexpr float ShutdownSCCDrainPollTime = 0.1f;

ESubmitToolAppState FModelInterface::SubmitToolState = ESubmitToolAppState::Initializing;
FOnStateChanged FModelInterface::OnStateChanged;

FModelInterface::FModelInterface(FSubmitToolParameters&& InParameters, const TSharedPtr<ISTSourceControlService>& InSourceControlService) :
	Parameters(MoveTemp(InParameters)),
	bIsLoreMode(InSourceControlService.IsValid() && InSourceControlService->GetProviderName() == FSubmitToolLore::ProviderName),
	SourceControlService(InSourceControlService)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FModelInterface::FModelInterface);

	// initialize call backs
	CLReadyCallback = FOnChangeListReadyDelegate::CreateRaw(this, &FModelInterface::OnChangelistReady);
	CLRefreshCallback = FOnChangelistRefreshDelegate::CreateRaw(this, &FModelInterface::OnChangelistRefresh);

	ServiceProvider = MakeShared<FSubmitToolServiceProvider>();
	// Initialize services
	if (Parameters.GeneralParameters.CacheFile.IsEmpty())
	{
		ServiceProvider->RegisterService<ICacheDataService>(MakeShared<FNoOpCacheDataService>());
	}
	else
	{
		ServiceProvider->RegisterService<ICacheDataService>(MakeShared<FCacheDataService>(Parameters.GeneralParameters));
	}

	TArray<FString> DynamicLockdown;
	FCmdLineParameters::Get().GetValueArray(FSubmitToolCmdLine::EnableLocks, DynamicLockdown);
	FixedLockdownIds.Append(MoveTemp(DynamicLockdown));

	if (bIsLoreMode)
	{
		// A headless run must not depend on the last GUI click, so it reads the command line and config only.
		const bool bHeadless = FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate);
		const bool bCommitOnly = bHeadless && FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::CommitOnly);
		const FSubmitToolUserPrefs* UserPrefs = bHeadless ? nullptr : FSubmitToolUserPrefs::GetIfInitialized();
		LoreReviewChoice = FLoreReviewChoiceResolver::Resolve(bCommitOnly ? TOptional<bool>(false) : FLoreReviewChoiceResolver::ReadCommandLine(FCmdLineParameters::Get()),
			UserPrefs != nullptr ? UserPrefs->LoreCreateReviewOnSubmit : ESubmitToolPrefChoice::Unset,
			Parameters.LoreParameters.bCreateReviewOnSubmit);
		UE_LOGF(LogSubmitToolDebug, Log, "Lore: change request after push: %ls (from %ls).", LoreReviewChoice.bCreateReview ? TEXT("on") : TEXT("off"), FLoreReviewChoiceResolver::GetSourceName(LoreReviewChoice.Source));
		bLorePushOnSubmit = bHeadless ? !bCommitOnly : (LoreReviewChoice.bCreateReview || UserPrefs == nullptr || UserPrefs->LorePushOnSubmit != ESubmitToolPrefChoice::Off);
	}

	// Auto-submit-on-validation is a GUI affordance. In headless -validate the submit path is
	// driven explicitly by HeadlessValidateLoop (with its -accept-failed gate), so the GUI
	// checkbox path is disabled whenever -validate is present.
	bSubmitOnSuccessfulValidation = FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::AutoSubmit)
		&& !FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate);

	SourceControlService->InitializeParameters(Parameters);
	ServiceProvider->RegisterService<ISTSourceControlService>(SourceControlService.ToSharedRef());
	ValidationService = MakeShared<FTasksService>(Parameters.Validators, TEXT("SubmitTool.StandAlone.Validator"), ServiceProvider);
	ServiceProvider->RegisterService<FTasksService>(ValidationService.ToSharedRef(), TEXT("ValidationService"));
	PresubmitOperationsService = MakeShared<FTasksService>(Parameters.PresubmitOperations, TEXT("SubmitTool.StandAlone.PresubmitOperation"), ServiceProvider);
	ServiceProvider->RegisterService<FTasksService>(PresubmitOperationsService.ToSharedRef(), TEXT("PresubmitOperationsService"));
	CredentialsService = MakeShared<FCredentialsService>(Parameters);
	ServiceProvider->RegisterService<ICredentialsService>(CredentialsService.ToSharedRef());
	ChangelistService = CreateChangelistService();
	ServiceProvider->RegisterService<IChangelistService>(ChangelistService.ToSharedRef());
	P4LockdownService = MakeShared<FP4LockdownService>(Parameters.P4LockdownParameters, ServiceProvider);
	ServiceProvider->RegisterService<ILockdownService>(P4LockdownService.ToSharedRef());
	TagService = MakeShared<FTagService>(Parameters, ChangelistService);
	ServiceProvider->RegisterService<ITagService>(TagService.ToSharedRef());
	SwarmService = CreateReviewService();
	ServiceProvider->RegisterService<IReviewService>(SwarmService.ToSharedRef());
	if (bIsLoreMode)
	{
		FString RootDir;
		FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::RootDir, RootDir);
		ServiceProvider->RegisterService<FLoreAttributeService>(MakeShared<FLoreAttributeService>(Parameters, RootDir));
	}
	PreflightService = MakeShared<FPreflightService>(Parameters.HordeParameters, this, ServiceProvider);
	ServiceProvider->RegisterService<IPreflightService>(PreflightService.ToSharedRef());
	JiraService = MakeShared<FJiraService>(Parameters.JiraParameters, 512, ServiceProvider);
	ServiceProvider->RegisterService<FJiraService>(JiraService.ToSharedRef());
	ServiceProvider->RegisterService<IJqlQuerySource>(JiraService.ToSharedRef());
	IntegrationService = MakeShared<FIntegrationService>(Parameters.IntegrationParameters, ServiceProvider);
	ServiceProvider->RegisterService<FIntegrationService>(IntegrationService.ToSharedRef());
	UpdateService = MakeShared<FUpdateService>(Parameters.HordeParameters, Parameters.AutoUpdateParameters, ServiceProvider);
	ServiceProvider->RegisterService<FUpdateService>(UpdateService.ToSharedRef());
	if (FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::TestMode)
		|| FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate))
	{
		// No Slate application under -validate, so a real modal window cannot be shown.
		TMap<FString, FString> Answers;
		FString AnswersFile;
		if (FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::AnswersFile, AnswersFile))
		{
			FString AnswersError;
			if (!FNullDialogService::LoadAnswers(AnswersFile, Answers, AnswersError))
			{
				UE_LOGF(LogSubmitTool, Error, "-%ls: %ls", *FSubmitToolCmdLine::AnswersFile, *AnswersError);
				SetErrorState();
			}
		}
		ServiceProvider->RegisterService<IDialogService>(MakeShared<FNullDialogService>(FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::RequestInput), MoveTemp(Answers)));
	}
	else
	{
		ServiceProvider->RegisterService<IDialogService>(MakeShared<FDialogService>());
	}

	ParseTasksConfig(Parameters.Validators, ValidationService.ToSharedRef());
	ParseTasksConfig(Parameters.PresubmitOperations, PresubmitOperationsService.ToSharedRef());

	OnValidationStateUpdatedHandle = ValidationService->OnTasksRunResultUpdated.Add(FOnTaskRunStateChanged::FDelegate::CreateLambda([this](bool bIsValid) {
		ReevaluateSubmitToolTag();
		if (bIsValid)
		{
			bool bOptionalFailures = false;
			for (const TWeakPtr<const FValidatorBase>& Validator : ValidationService->GetTasks())
			{
				if (!Validator.Pin()->GetIsRunningOrQueued() && !Validator.Pin()->GetHasPassed())
				{
					bOptionalFailures = true;
				}
			}

			if (EvaluateControlledLockdownAllowed())
			{
				UE_LOGF(LogSubmitTool, Log, "The required local validation has succeeded, you're ALLOWED TO SUBMIT.")
			}

			if (ValidationService->GetIsAnyTaskRunningOrQueued())
			{
				UE_LOGF(LogSubmitTool, Warning, "You still have optional validations running you might want to consider waiting for them to finish.")
			}

			if (bOptionalFailures)
			{
				UE_LOGF(LogSubmitTool, Warning, "You have optional validations that have failed, you can still proceed with the submission if you consider that these failures are not relevant. Please make sure this is the case.")
			}
		}
		}));

	OnSingleValidationFinishedHandle = ValidationService->OnSingleTaskFinished.AddLambda([this](const FValidatorBase& InTask) {
		ReevaluateSubmitToolTag();

		if (bPreflightQueued && CanLaunchPreflight())
		{
			bPreflightQueued = false;
			PreflightService->RequestPreflight();
		}
		});

	OnValidationFinishedHandle = ValidationService->OnTasksQueueFinished.Add(FOnTaskFinished::FDelegate::CreateLambda([this](bool bIsValid)
		{
			const TSharedPtr<SDockTab> Tab = MainTab.Pin();
			const TSharedPtr<SWindow> TabWindow = Tab.IsValid() ? Tab->GetParentWindow() : nullptr;
			if (TabWindow.IsValid() && !TabWindow->HasAnyUserFocusOrFocusedDescendants())
			{
				TabWindow->DrawAttention(FWindowDrawAttentionParameters());
			}

			if (bIsValid)
			{
				if (!bPreflightQueued && bSubmitOnSuccessfulValidation && CanAutoSubmit() && !IsIntegrationRequired())
				{
					bool bAllSucceedIncludingOptional = true;
					for (const TWeakPtr<const FValidatorBase>& Validator : ValidationService->GetTasks())
					{
						if (Validator.IsValid() && !Validator.Pin()->GetHasPassed())
						{
							bAllSucceedIncludingOptional = false;
						}
					}


					if (bAllSucceedIncludingOptional)
					{
						UE_LOGF(LogSubmitTool, Log, "User has opted in to automatically submit on validation successful. Proceeding with submission...");
						StartSubmitProcess(true);
					}
					else
					{
						UE_LOGF(LogSubmitTool, Warning, "User has opted in to automatically submit on validation successful but not all validations succeeded. Fix optional validation errors or submit manually if you want to bypass them.");
						ServiceProvider->GetService<IDialogService>()->ShowInformationDialog(FText::FromString(TEXT("Auto-Submit Cancelled")), FText::FromString(TEXT("Submit tool couldn't auto submit because there were optional validations that failed.\n\nFix these errors or manually submit if you are certain that you should ignore them.")));
						bSubmitOnSuccessfulValidation = false;
					}
				}
			}

		}));

	OnPresubmitFinishedHandle = PresubmitOperationsService->OnTasksQueueFinished.Add(FOnTaskFinished::FDelegate::CreateRaw(this, &FModelInterface::OnPresubmitOperationsComplete));

	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FModelInterface::Tick));
	OnAppStateChangedHandle = OnStateChanged.AddRaw(this, &FModelInterface::OnAppStateChanged);
}

TSharedRef<IChangelistService> FModelInterface::CreateChangelistService()
{
	// A function rather than a MakeShared in the constructor: the choice depends on the workspace, and
	// the callbacks it binds are members of this class.
	if (bIsLoreMode)
	{
		// The root comes from -root-dir, as for the Lore source control service, so no cast of the registered
		// ISTSourceControlService is needed.
		FString RootDir;
		FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::RootDir, RootDir);
		TSharedRef<FLoreChangelistService> LoreChangelistService = MakeShared<FLoreChangelistService>(Parameters, RootDir, ServiceProvider, CLReadyCallback, CLRefreshCallback);
		// Headless pushes an existing revision only when it was validated with -revision.
		LoreChangelistService->SetAllowPushWithoutChanges(!FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate));
		return LoreChangelistService;
	}

	return MakeShared<FChangelistService>(Parameters.GeneralParameters, ServiceProvider, CLReadyCallback, CLRefreshCallback);
}

FString FModelInterface::GetLoreCommittedRevision() const
{
	return bIsLoreMode && ChangelistService.IsValid() ? StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->GetCommittedRevision() : FString();
}

FString FModelInterface::GetLoreUnpushedRevision() const
{
	return bIsLoreMode && ChangelistService.IsValid() ? StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->GetUnpushedRevision() : FString();
}

bool FModelInterface::IsLorePushOnly() const
{
	return bIsLoreMode && ChangelistService.IsValid() && StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->IsPushOnly();
}

bool FModelInterface::IsLorePushWithoutChanges() const
{
	return IsLorePushOnly() && !StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->IsValidatingRevision();
}

bool FModelInterface::IsLoreReviewOnly() const
{
	return bIsLoreMode && ChangelistService.IsValid() && StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->IsReviewOnly();
}

bool FModelInterface::IsLoreReviewWithoutValidation() const
{
	return bIsLoreMode && ChangelistService.IsValid() && StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->IsReviewOnlyWithoutValidation();
}

bool FModelInterface::IsLoreNothingToCommitOrPush() const
{
	return bIsLoreMode && ChangelistService.IsValid() && StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->HasNothingToCommitOrPush();
}

bool FModelInterface::GetLoreCreateReviewForSubmit() const
{
	// Headless keeps -no-create-review a refusal there: the caller asked for no change request.
	return LoreReviewChoice.bCreateReview || (IsLoreReviewOnly() && !FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate));
}

bool FModelInterface::CanAutoSubmit() const
{
	return !IsLorePushWithoutChanges() && !IsLoreReviewWithoutValidation();
}

void FModelInterface::StartLorePush()
{
	if (!IsLorePushWithoutChanges() || SubmitToolState != ESubmitToolAppState::WaitingUserInput || bStartingSubmit)
	{
		UE_LOGF(LogSubmitTool, Warning, "Lore: there is nothing to push from the current state; ignoring the push request.");
		return;
	}

	const TSharedPtr<FLoreChangelistService> LoreChangelistService = StaticCastSharedPtr<FLoreChangelistService>(ChangelistService);
	LoreChangelistService->SetCreateReviewOnSubmit(GetLoreCreateReviewForSubmit());
	LoreChangelistService->SetPushOnSubmit(true);
	if (!CheckLoreSubmitAllowed())
	{
		return;
	}
	// Closes the tag selectors, which could otherwise edit the description the change request takes.
	if (PrepareSubmitCallBack.IsBound())
	{
		PrepareSubmitCallBack.Broadcast();
	}

	// Nothing is pending, so presubmit operations and tags have nothing to act on.
	ChangeState(ESubmitToolAppState::Submitting);
	if (SubmitToolState != ESubmitToolAppState::Submitting)
	{
		return;
	}
	ChangelistService->Submit(FString(), [this](const FSCCommand& InCmd) { OnSubmitOperationComplete(InCmd); });
}

bool FModelInterface::CheckLoreSubmitAllowed()
{
	const TSharedPtr<FLoreChangelistService> LoreChangelistService = StaticCastSharedPtr<FLoreChangelistService>(ChangelistService);
	LastLoreSubmitRefusal = LoreChangelistService->GetSubmitRefusalReason();
	if (LastLoreSubmitRefusal.IsEmpty())
	{
		return true;
	}

	const bool bReviewOnly = LoreChangelistService->IsReviewOnly();
	const bool bPushOnly = !bReviewOnly && LoreChangelistService->IsPushOnly();
	const TCHAR* Action = bReviewOnly ? TEXT("create or update the change request of") : bPushOnly ? TEXT("push") : bLorePushOnSubmit ? TEXT("commit and push") : TEXT("commit");
	UE_LOGF(LogSubmitTool, Error, "Lore: refusing to %ls: %ls.", Action, *LastLoreSubmitRefusal);
	const TCHAR* Title = bReviewOnly ? TEXT("Change Request Refused") : bPushOnly ? TEXT("Push Refused") : bLorePushOnSubmit ? TEXT("Commit and Push Refused") : TEXT("Commit Refused");
	ServiceProvider->GetService<IDialogService>()->ShowInformationDialog(FText::FromString(Title),
		FText::FromString(FString::Printf(TEXT("SubmitTool will not %s %s: %s."), Action, bReviewOnly || bPushOnly ? TEXT("this branch") : TEXT("these changes"), *LastLoreSubmitRefusal)));
	return false;
}

FString FModelInterface::GetStreamRoot() const
{
	// Lore depot paths start with the official branch's depot root (or DepotPathPrefix), not with the branch name.
	if (bIsLoreMode && ChangelistService.IsValid())
	{
		const FString Prefix = StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->GetDepotPathPrefix();
		if (!Prefix.IsEmpty())
		{
			return FLoreOfficialBranchResolver::ToStreamRoot(Prefix);
		}
	}
	return GetCurrentStream();
}

bool FModelInterface::IsLoreSubmitInFlight() const
{
	return bIsLoreMode && ChangelistService.IsValid() && StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->IsSubmitInFlight();
}

bool FModelInterface::IsLoreRefreshInFlight() const
{
	return bIsLoreMode && ChangelistService.IsValid() && StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->IsStatusInFlight();
}

void FModelInterface::RestoreLoreDraftDescription()
{
	if (!bIsLoreMode || !ChangelistService.IsValid())
	{
		return;
	}
	bLoreDraftRestoreRequested = true;
	if (SubmitToolState != ESubmitToolAppState::Initializing)
	{
		ApplyLoreDraftDescription();
	}
}

void FModelInterface::ApplyLoreDraftDescription()
{
	bLoreDraftRestoreRequested = false;
	const FString Draft = StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->RestoreDraftDescription();
	// A -description-file wins over the draft.
	if (!Draft.IsEmpty() && ChangelistService->GetCLDescription().IsEmpty())
	{
		SetCLDescription(FText::FromString(Draft));
	}
}

void FModelInterface::SetLoreCreateReview(bool bInCreateReview)
{
	if (!bIsLoreMode)
	{
		return;
	}

	LoreReviewChoice.bCreateReview = bInCreateReview;
	LoreReviewChoice.Source = ELoreReviewChoiceSource::UserPrefs;
	if (FSubmitToolUserPrefs* UserPrefs = FSubmitToolUserPrefs::GetIfInitialized())
	{
		UserPrefs->LoreCreateReviewOnSubmit = FLoreReviewChoiceResolver::ToUserPref(bInCreateReview);
	}
	UE_LOGF(LogSubmitToolDebug, Log, "Lore: change request after push: %ls for the next submit.", bInCreateReview ? TEXT("on") : TEXT("off"));

	// The startup lookup is skipped while creation is off; the review tag needs it once creation is on.
	if (bInCreateReview && IsSwarmReviewPending() && !SwarmService->IsReviewFetchInFlight() && !IsLoreSubmitInFlight())
	{
		RefreshSwarmReview();
	}
}

ELoreSubmitMode FModelInterface::GetLoreSubmitMode() const
{
	if (!bLorePushOnSubmit)
	{
		return ELoreSubmitMode::Commit;
	}
	return LoreReviewChoice.bCreateReview ? ELoreSubmitMode::CommitPushAndReview : ELoreSubmitMode::CommitAndPush;
}

void FModelInterface::SetLoreSubmitMode(ELoreSubmitMode InMode)
{
	if (!bIsLoreMode)
	{
		return;
	}

	bLorePushOnSubmit = InMode != ELoreSubmitMode::Commit;
	if (FSubmitToolUserPrefs* UserPrefs = FSubmitToolUserPrefs::GetIfInitialized())
	{
		UserPrefs->LorePushOnSubmit = FLoreReviewChoiceResolver::ToUserPref(bLorePushOnSubmit);
	}
	UE_LOGF(LogSubmitToolDebug, Log, "Lore: the next submit %ls.", InMode == ELoreSubmitMode::Commit ? TEXT("commits only") : TEXT("commits and pushes"));
	SetLoreCreateReview(InMode == ELoreSubmitMode::CommitPushAndReview);
}

FLoreOfficialBranch FModelInterface::GetLoreOfficialBranch() const
{
	return bIsLoreMode && ChangelistService.IsValid() ? StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->GetOfficialBranch() : FLoreOfficialBranch();
}

FLoreOfficialBranch FModelInterface::WaitForLoreOfficialBranch(double InTimeoutSeconds) const
{
	FLoreOfficialBranch Official;
	if (bIsLoreMode && ChangelistService.IsValid())
	{
		StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->WaitForOfficialBranch(InTimeoutSeconds, Official);
	}
	return Official;
}

TSharedRef<IReviewService> FModelInterface::CreateReviewService()
{
	if (bIsLoreMode)
	{
		TSharedRef<FCrowdReviewService> CrowdReviewService = MakeShared<FCrowdReviewService>(Parameters.LoreParameters, ServiceProvider);
		// Read lazily: the changelist service reads the branch chain after this service exists. Weak, so
		// a review service that outlives the model reads no parent instead of a destroyed model.
		CrowdReviewService->SetParentBranchSource([WeakProvider = TWeakPtr<FSubmitToolServiceProvider>(ServiceProvider)]()
		{
			const TSharedPtr<FSubmitToolServiceProvider> Provider = WeakProvider.Pin();
			const TSharedPtr<IChangelistService> Changelist = Provider.IsValid() ? Provider->GetService<IChangelistService>() : nullptr;
			return Changelist.IsValid() ? StaticCastSharedPtr<FLoreChangelistService>(Changelist)->GetOfficialBranch().ParentBranch : FString();
		});
		FString RootDir;
		FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::RootDir, RootDir);
		CrowdReviewService->SetUserDirectory(FSubmitToolLore::FindUserDirectory(RootDir));
		return CrowdReviewService;
	}

	return MakeShared<FSwarmService>(ServiceProvider);
}

FModelInterface::~FModelInterface()
{
	OnStateChanged.Remove(OnAppStateChangedHandle);

	// Both ticker delegates bind raw this.
	FTSTicker::RemoveTicker(TickHandle);
	FTSTicker::RemoveTicker(ValidateTickHandle);

	// Ahead of the ServiceProvider.Reset() below.
	SourceControlService->StopCompletionCallbacks();

	PrepareSubmitCallBack.Clear();
	FileRefreshedCallback.Clear();
	SubmitFinishedCallback.Clear();
	ValidationService->OnTasksRunResultUpdated.Remove(OnValidationStateUpdatedHandle);
	ValidationService->OnTasksQueueFinished.Remove(OnValidationFinishedHandle);
	ValidationService->OnSingleTaskFinished.Remove(OnSingleValidationFinishedHandle);
	PresubmitOperationsService->OnTasksQueueFinished.Remove(OnPresubmitFinishedHandle);


	for (const TWeakPtr<const FValidatorBase>& Task : ValidationService->GetTasks())
	{
		if (Task.IsValid())
		{
			const_cast<FValidatorBase*>(Task.Pin().Get())->OnLockdownIdsChanged.RemoveAll(this);
		}
	}

	ServiceProvider.Reset();
}

void FModelInterface::Dispose() const
{
	ChangelistService->CancelP4Operations();

	if (DescGenProcess != nullptr && DescGenProcess->IsRunning())
	{
		DescGenProcess->Stop();
	}

	if (GetInputEnabled())
	{
		ChangelistService->UpdateP4CLDescriptionSynchronously();
	}

	for (const TPair<FString, TSharedPtr<FIntegrationOptionBase>>& IntegrationOption : ServiceProvider->GetService<FIntegrationService>()->GetIntegrationOptions())
	{
		FString Value;
		if (IntegrationOption.Value->GetJiraValue(Value) && !Value.IsEmpty())
		{
			ServiceProvider->GetService<ICacheDataService>()->SetIntegrationFieldValue(GetCLID(), IntegrationOption.Key, Value);
		}
	}

	ServiceProvider->GetService<ICacheDataService>()->SaveCacheToDisk();
	ValidationService->StopTasks();
}

void FModelInterface::WaitForSCCDrain() const
{
	if (!SourceControlService->IsBusy())
	{
		return;
	}

	const double Deadline = FPlatformTime::Seconds() + ShutdownSCCDrainSeconds;

	UE_LOGF(LogSubmitToolP4, Log, "Waiting up to %.1fs for in-flight source control commands to finish.", ShutdownSCCDrainSeconds);

	while (SourceControlService->IsBusy())
	{
		if (FPlatformTime::Seconds() >= Deadline)
		{
			UE_LOGF(LogSubmitToolP4, Warning, "Gave up after %.1fs waiting for in-flight source control commands, closing connections anyway.", ShutdownSCCDrainSeconds);
			return;
		}

		FPlatformProcess::Sleep(ShutdownSCCDrainPollTime);
	}
}

void FModelInterface::ParseTasksConfig(const TMap<FString, FString>& InTasksConfig, TSharedRef<FTasksService> InOutTaskService)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FModelInterface::ParseTasksConfig);
	TArray<TSharedRef<FValidatorBase>> Tasks;
	TArray<FName> DisabledIds;

	for (const TPair<FString, FString>& DefinitionPair : InTasksConfig)
	{
		FValidatorDefinition TaskDefinition;
		FStringOutputDevice Errors;
		FValidatorDefinition::StaticStruct()->ImportText(*DefinitionPair.Value, &TaskDefinition, nullptr, 0, &Errors, FValidatorDefinition::StaticStruct()->GetName());

		if (!Errors.IsEmpty())
		{
			UE_LOGF(LogSubmitTool, Error, "Error loading parameter file %ls", *Errors);
			FModelInterface::SetErrorState();
			continue;
		}

		if (TaskDefinition.bIsDisabled)
		{
			UE_LOGF(LogSubmitToolDebug, Log, "Task %ls was disabled by configuration", *DefinitionPair.Key);
			DisabledIds.Add(FName(DefinitionPair.Key));
			continue;
		}

		if (TaskDefinition.Type.TrimStartAndEnd().IsEmpty())
		{
			UE_LOGF(LogSubmitTool, Error, "Task %ls didn't have a Type.", *DefinitionPair.Key);
			continue;
		}

		TSharedPtr<FValidatorBase> Task = FValidatorFactory::Get().Create(TaskDefinition.Type, FName(DefinitionPair.Key), Parameters, ServiceProvider.ToSharedRef(), DefinitionPair.Value);

		if (Task == nullptr)
		{
			UE_LOGF(LogSubmitTool, Error, "[%ls] is not a recognized validator type.", *DefinitionPair.Key);
			continue;
		}

		Task->OnLockdownIdsChanged.AddRaw(this, &FModelInterface::DynamicValidatorLockdownRefreshed);
		Tasks.Add(Task.ToSharedRef());
	}

	InOutTaskService->SetDisabledTaskIds(MoveTemp(DisabledIds));
	InOutTaskService->InitializeTasks(Tasks);
}

void FModelInterface::GenerateCLDescription()
{
	if (!Parameters.GeneralParameters.DescriptionGenProcess.IsEmpty() && (DescGenProcess == nullptr || !DescGenProcess->IsRunning()))
	{
		GeneratedDescription.Empty();

		FOnOutputLine LineHandler = FOnOutputLine::CreateLambda([this](FString InOutput, const EProcessOutputType& InType)
		{
			if (InType == EProcessOutputType::ProcessError || InType == EProcessOutputType::STDErr)
			{
				UE_LOGF(LogSubmitTool, Error, "[Description Generation]: %ls", *InOutput);
			}
			else
			{

				if (InOutput.StartsWith(Parameters.GeneralParameters.DescriptionGenParsing))
				{
					UE_LOGF(LogSubmitToolDebug, Log, "[Description Generation]: %ls", *InOutput);
					FString Content = InOutput.RightChop(Parameters.GeneralParameters.DescriptionGenParsing.Len());

					// Try to parse as JSON for multi-line support
					TSharedPtr<FJsonObject> JsonObject;
					TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Content);
					if (FJsonSerializer::Deserialize(Reader, JsonObject) && JsonObject.IsValid())
					{
						FString DescriptionValue;
						if (JsonObject->TryGetStringField(TEXT("description"), DescriptionValue))
						{
							GeneratedDescription = DescriptionValue;
						}
					}
					else
					{
						// Fallback to plain text for backwards compatibility
						GeneratedDescription = Content;
					}
				}
				else
				{
					UE_LOGF(LogSubmitTool, Log, "[Description Generation]: %ls", *InOutput);
				}
			}
		});

		FOnCompleted CompleteHandler = FOnCompleted::CreateLambda([this](const int& InExitCode)
		{
			if (TSharedPtr<ITelemetryService> TelemetryService = ServiceProvider->GetService<ITelemetryService>())
			{
				TelemetryService->CustomEvent(TEXT("SubmitTool.StandAlone.GenerateDescription.Complete"),
					MakeAnalyticsEventAttributeArray(
						TEXT("ExitCode"), InExitCode
					)
				);
			}

			if(InExitCode == 0 && !GeneratedDescription.IsEmpty())
			{
				ChangelistService->SetCLDescription(GeneratedDescription);
				TagService->ReApplyTags();
				ValidateCLDescription();
			}
			else
			{
				UE_LOGF(LogSubmitTool, Error, "[Description Generation]: Process exited with code %d", InExitCode);
			}
		});

		DescGenProcess = MakeUnique<FProcessWrapper>(TEXT("Description Gen Proc"), FConfiguration::Substitute(Parameters.GeneralParameters.DescriptionGenProcess), FConfiguration::Substitute(Parameters.GeneralParameters.DescriptionGenArgs), CompleteHandler, LineHandler);
		DescGenProcess->Start();
	}
}

void FModelInterface::SetCLDescription(const FText& newDescription, bool DoNotInvalidate)
{
	if (ChangelistService->SetCLDescription(newDescription.ToString()))
	{
		TagService->ParseCLDescription();

		if (!DoNotInvalidate)
		{
			ValidationService->InvalidateForChanges(ETaskArea::Changelist);
		}
	}
}

void FModelInterface::SendDescriptionToP4() const
{
	if (GetInputEnabled())
	{
		if (IsP4OperationRunning())
		{
			UE_LOGF(LogSubmitToolP4, Log, "Attempted to send description to P4, but another operation is already running");
			return;
		}

		ChangelistService->UpdateP4CLDescription();
	}
}

bool FModelInterface::CanLaunchPreflight() const
{
	// Validators which are validating files gate a preflight; changelist (description, valid tags) validators do not.
	return GetPreflightReadiness(*ValidationService) == EPreflightReadiness::Ready;
}

void FModelInterface::EvaluateDisabledValidatorsTag()
{
	bool bUpdateDescription = false;

	FString DescriptionCopy = ChangelistService->GetCLDescription();
	const FString DisabledTag = TEXT("#DisabledValidations ");

	bUpdateDescription = RemoveTagFromDescription(DisabledTag, DescriptionCopy);

	TStringBuilder<256> DisabledValidatorsString;
	for (const TWeakPtr<const FValidatorBase>& Validator : ValidationService->GetTasks())
	{
		if (Validator.Pin()->Definition->bIsDisabled)
		{
			if (DisabledValidatorsString.Len() != 0)
			{
				DisabledValidatorsString << TEXT(", ");
			}

			DisabledValidatorsString << Validator.Pin()->GetValidatorNameId();
		}
	}

	if (DisabledValidatorsString.Len() != 0)
	{
		DisabledValidatorsString.InsertAt(0, DisabledTag);
		const FString FinalString = DisabledValidatorsString.ToString();
		UE_LOGF(LogSubmitToolDebug, Log, "Added Disabled validators tag %ls", *FinalString);
		DescriptionCopy.Append(TEXT("\n") + FinalString);
		bUpdateDescription = true;
	}


	if (bUpdateDescription)
	{
		TSharedPtr<SWidget> PinnedDescriptionBox = DescriptionBox.Pin();
		if (PinnedDescriptionBox != nullptr && PinnedDescriptionBox->HasKeyboardFocus())
		{
			FSlateApplication::Get().ClearKeyboardFocus();
		}

		ChangelistService->SetCLDescription(DescriptionCopy, true);
		TagService->ParseCLDescription();
	}
}


int32 FModelInterface::FindWholeTag(const FString& InDescription, const FString& InTag)
{
	for (int32 Index = InDescription.Find(InTag, ESearchCase::IgnoreCase); Index != INDEX_NONE; Index = InDescription.Find(InTag, ESearchCase::IgnoreCase, ESearchDir::FromStart, Index + 1))
	{
		const int32 End = Index + InTag.Len();
		if ((Index == 0 || FChar::IsWhitespace(InDescription[Index - 1])) && (End == InDescription.Len() || FChar::IsWhitespace(InDescription[End])))
		{
			return Index;
		}
	}

	return INDEX_NONE;
}

void FModelInterface::ApplyResolutionTags(const TArray<FString>& InTags)
{
	FString DescriptionCopy = ChangelistService->GetCLDescription();
	bool bUpdateDescription = false;

	TagsAddedForSubmit.Reset();
	for (const FString& Tag : InTags)
	{
		if (!Tag.IsEmpty() && FindWholeTag(DescriptionCopy, Tag) == INDEX_NONE)
		{
			UE_LOGF(LogSubmitToolDebug, Log, "Added resolution tag %ls", *Tag);
			DescriptionCopy.Append(TEXT("\n") + Tag);
			TagsAddedForSubmit.Add(Tag);
			bUpdateDescription = true;
		}
	}

	if (bUpdateDescription)
	{
		ChangelistService->SetCLDescription(DescriptionCopy, true);
		TagService->ParseCLDescription();
	}
}

void FModelInterface::OnAppStateChanged(const ESubmitToolAppState InFrom, const ESubmitToolAppState InTo)
{
	// The next attempt asks again, so a submit that did not finish takes back the tags its choices added.
	if (InFrom == ESubmitToolAppState::Submitting && InTo != ESubmitToolAppState::Finished)
	{
		RemoveTagsAddedForSubmit();
	}
}

void FModelInterface::RemoveTagsAddedForSubmit()
{
	FString DescriptionCopy = ChangelistService->GetCLDescription();
	bool bUpdateDescription = false;
	for (const FString& Tag : TagsAddedForSubmit)
	{
		const int32 Index = FindWholeTag(DescriptionCopy, Tag);
		if (Index != INDEX_NONE)
		{
			UE_LOGF(LogSubmitToolDebug, Log, "Removed resolution tag %ls, the submit did not go through", *Tag);
			const bool bOwnLine = Index > 0 && DescriptionCopy[Index - 1] == TCHAR('\n');
			DescriptionCopy.RemoveAt(bOwnLine ? Index - 1 : Index, bOwnLine ? Tag.Len() + 1 : Tag.Len());
			bUpdateDescription = true;
		}
	}
	TagsAddedForSubmit.Reset();

	if (bUpdateDescription)
	{
		ChangelistService->SetCLDescription(DescriptionCopy, true);
		TagService->ParseCLDescription();
	}
}

void FModelInterface::EvaluateFailedValidatorsTag(const TSet<FName>& InRecordedFailures)
{
	bool bUpdateDescription = false;

	FString DescriptionCopy = ChangelistService->GetCLDescription();
	const FString FailedTag = TEXT("#FailedValidations ");

	bUpdateDescription = RemoveTagFromDescription(FailedTag, DescriptionCopy);

	TStringBuilder<256> FailedValidatorsString;
	for (const TWeakPtr<const FValidatorBase>& Validator : ValidationService->GetTasks())
	{
		TSharedPtr<const FValidatorBase> ValidatorPtr = Validator.Pin();

		if (ValidatorPtr != nullptr &&
		((ValidatorPtr->Definition->bRegisterFailureInCLDescription && !ValidatorPtr->GetHasPassed() && !ValidatorPtr->Definition->bIsDisabled)
			|| InRecordedFailures.Contains(ValidatorPtr->GetValidatorNameId())))
		{
			if (FailedValidatorsString.Len() != 0)
			{
				FailedValidatorsString << TEXT(", ");
			}

			FailedValidatorsString << Validator.Pin()->GetValidatorNameId();
		}
	}

	if (FailedValidatorsString.Len() != 0)
	{
		FailedValidatorsString.InsertAt(0, FailedTag);
		const FString FinalString = FailedValidatorsString.ToString();
		UE_LOGF(LogSubmitToolDebug, Log, "Added Failed validators tag %ls", *FinalString);
		DescriptionCopy.Append(TEXT("\n") + FinalString);
		bUpdateDescription = true;
	}


	if (bUpdateDescription)
	{
		TSharedPtr<SWidget> PinnedDescriptionBox = DescriptionBox.Pin();
		if (PinnedDescriptionBox != nullptr && PinnedDescriptionBox->HasKeyboardFocus())
		{
			FSlateApplication::Get().ClearKeyboardFocus();
		}
		ChangelistService->SetCLDescription(DescriptionCopy, true);
		TagService->ParseCLDescription();
	}
}

void FModelInterface::ReevaluateSubmitToolTag()
{
	UpdateSubmitToolTag(ValidationService->GetIsRunSuccessful());
}

void FModelInterface::UpdateSubmitToolTag(bool InbAdd)
{
	// add a special tag to the CL description
	FString SubmitToolTag = FString::Format(TEXT("#submittool {0}"), { FAppVersion::GetVersion() });
	FString DescriptionCopy = ChangelistService->GetCLDescription();

	if (InbAdd)
	{
		if (!HasSubmitToolTag())
		{
			TSharedPtr<SWidget> PinnedDescriptionBox = DescriptionBox.Pin();
			if (PinnedDescriptionBox != nullptr && PinnedDescriptionBox->HasKeyboardFocus())
			{
				FSlateApplication::Get().ClearKeyboardFocus();
			}
			UE_LOGF(LogSubmitToolDebug, Log, "Added Submit Tool tag");
			DescriptionCopy.Append(TEXT("\n") + SubmitToolTag);
			ChangelistService->SetCLDescription(DescriptionCopy, true);
			TagService->ParseCLDescription();
		}
	}
	else if (HasSubmitToolTag())
	{
		const FString VersionlessTag = TEXT("#submittool ");

		if (RemoveTagFromDescription(VersionlessTag, DescriptionCopy))
		{
			ChangelistService->SetCLDescription(DescriptionCopy, true);
			TagService->ParseCLDescription();
		}
	}
}


bool FModelInterface::HasSubmitToolTag() const
{
	// Only Checking that it has a submit tool tag, regardless of version.
	return ChangelistService->GetCLDescription().Find(TEXT("#submittool ")) != INDEX_NONE;
}


void FModelInterface::UpdateCLFromP4Async() const
{
	if (GetInputEnabled() || SubmitToolState == ESubmitToolAppState::Errored)
	{
		ChangelistService->FetchChangelistDataAsync();
	}
}

bool FModelInterface::GetInputEnabled()
{
	return SubmitToolState == ESubmitToolAppState::WaitingUserInput;
}

void FModelInterface::RequestPreflight(bool bForceStart)
{
	if (bForceStart || CanLaunchPreflight())
	{
		bPreflightQueued = false;
		PreflightService->RequestPreflight();
	}
	else
	{
		bPreflightQueued = true;
	}
}

void FModelInterface::ShowSwarmReview()
{
	if (HasSwarmReview() && SwarmService.IsValid())
	{
		FString Url;
		if (SwarmService->GetCurrentReviewUrl(Url))
		{
			if (bIsLoreMode)
			{
				UE_LOGF(LogSubmitTool, Log, "Lore: opening the change request: %ls", *Url);
			}
			else
			{
				UE_LOGF(LogSubmitTool, Log, "Swarm: Opening Swarm Review with URL: \"%ls\"", *Url);
			}

			FPlatformProcess::LaunchURL(*Url, nullptr, nullptr);
		}
	}
}

void FModelInterface::RequestSwarmReview(const TArray<FString>& InReviewers)
{
	SwarmReviewRequestError.Reset();
	bSwarmReviewRequestInFlight = false;
	if (IsSwarmReviewPending())
	{
		// Swarm hasn't told us yet whether this changelist already has a review; creating one now risks a duplicate.
		UE_LOGF(LogSubmitTool, Warning, "Swarm: Still waiting on Swarm to report the review for this changelist, review request ignored");
		SwarmReviewRequestError = TEXT("Swarm had not yet reported whether the changelist has a review, so none was requested.");
		return;
	}

	if (!SwarmService.IsValid())
	{
		SwarmReviewRequestError = TEXT("Swarm is not configured for this SubmitTool, so no review was requested.");
		UE_LOGF(LogSubmitTool, Error, "Swarm: %ls", *SwarmReviewRequestError);
		return;
	}

	if (!HasSwarmReview())
	{
		// A Lore change request compares pushed branches, so it comes from Commit, Push and Create CR, which pushes first.
		if (bIsLoreMode)
		{
			UE_LOGF(LogSubmitTool, Warning, "Lore: the review button does not create change requests; use Commit, Push and Create CR from the Commit button's menu.");
			SwarmReviewRequestError = TEXT("A Lore change request is created by Commit, Push and Create CR, not by a review request.");
			return;
		}

		bSwarmReviewRequestInFlight = true;
		if (!HasShelvedFiles())
		{
			ChangelistService->CreateShelvedFiles([this, InReviewers](const FSCCommand& InCmd)
				{
					if (InCmd.bSuccess && HasShelvedFiles())
					{
						RequestSwarmReview(InReviewers);
					}
					else
					{
						UE_LOGF(LogSubmitTool, Error, "Failed to shelve files, Swarm Review request is cancelled");
						SwarmReviewRequestError = TEXT("The changelist could not be shelved, so no review was requested.");
						bSwarmReviewRequestInFlight = false;
					}
				});

			return;
		}

		// Shelf exists: if it no longer matches local files, offer to refresh it before creating the review.
		ChangelistService->EnsureShelfIsCurrent([this, InReviewers](bool bShelfReady)
			{
				if (bShelfReady)
				{
					SwarmService->CreateReview(InReviewers, OnCreateReviewComplete::CreateRaw(this, &FModelInterface::OnSwarmCreateCompleted));
				}
				else
				{
					UE_LOGF(LogSubmitTool, Error, "Shelf is not ready, Swarm Review request is cancelled");
					SwarmReviewRequestError = TEXT("The shelf could not be brought up to date, so no review was requested.");
					bSwarmReviewRequestInFlight = false;
				}
			});
	}
}

void FModelInterface::UpdateSwarmReviewDescription()
{
	if (HasSwarmReview() && SwarmService.IsValid())
	{
		UE_LOGF(LogSubmitTool, Log, "Swarm: Updating Swarm Review description with the current changelist description");

		SwarmService->UpdateReviewDescription(TDelegate<void(bool)>(), ChangelistService->GetCLDescription());
	}
}

bool FModelInterface::DoesShelfFileListDiffer(const TArray<FSCFileRef>& InShelvedFiles, const TArray<FSCFileRef>& InLocalFiles)
{
	if (InShelvedFiles.Num() != InLocalFiles.Num())
	{
		return true;
	}

	// Both lists are already sorted by depot path at their source (FChangelistData::Parse and
	// FChangelistService::ParseShelvedFilesFromP4), so we can compare positionally without re-sorting.
	return !Algo::Compare(InLocalFiles, InShelvedFiles,
		[](const FSCFileRef& A, const FSCFileRef& B)
		{
			return A->GetDepotPath().Equals(B->GetDepotPath(), ESearchCase::IgnoreCase) && A->GetState() == B->GetState();
		});
}

void FModelInterface::StartSubmitProcess(bool bSkipShelfDialog)
{
	// Auto-submit can call this again when a validator finishes during a submit, including while this call's prompts are open.
	if (SubmitToolState == ESubmitToolAppState::Submitting || bStartingSubmit)
	{
		UE_LOGF(LogSubmitTool, Warning, "CL %ls is already being submitted. Ignoring the new submit request.", *GetCLID());
		return;
	}
	bStartingSubmit = true;
	ON_SCOPE_EXIT
	{
		bStartingSubmit = false;
	};
	LastLoreSubmitRefusal.Reset();

	PresubmitOperationsService->ResetStates();

	// Check if any last minute file changes have come in that invalidated any validators.
	CheckForFileEdits();
	if (IsCLValid())
	{
		// Refused before the Submitting state so a headless run reports NOT_SUBMITTED, not a failed submit.
		if (bIsLoreMode)
		{
			const TSharedPtr<FLoreChangelistService> LoreChangelistService = StaticCastSharedPtr<FLoreChangelistService>(ChangelistService);
			// Taken now, before the refusal check reads them: the menu can change while presubmit operations run, and that must not change this submit.
			LoreChangelistService->SetCreateReviewOnSubmit(GetLoreCreateReviewForSubmit());
			LoreChangelistService->SetPushOnSubmit(bLorePushOnSubmit);
			if (!CheckLoreSubmitAllowed())
			{
				return;
			}
		}

		if (PrepareSubmitCallBack.IsBound())
		{
			PrepareSubmitCallBack.Broadcast();
		}

		if (!EvaluateControlledLockdownAllowed())
		{
			return;
		}

		TArray<FString> ResolutionTags;
		TSet<FName> RecordedFailures;

		TArray<TSharedPtr<const FValidatorBase>> NeedingDecision;
		for (const TWeakPtr<const FValidatorBase>& Validator : ValidationService->GetTasks())
		{
			TSharedPtr<const FValidatorBase> ValidatorPtr = Validator.Pin();
			if (ValidatorPtr != nullptr && ValidatorPtr->NeedsSubmitDecision())
			{
				NeedingDecision.Add(ValidatorPtr);
			}
		}

		// Compared once the last prompt has closed: files edited while any prompt is open invalidate validators.
		TArray<EValidationStates> StatesShown;
		for (const TSharedPtr<const FValidatorBase>& Validator : NeedingDecision)
		{
			StatesShown.Add(Validator->GetState());
		}

		if (!NeedingDecision.IsEmpty())
		{
			TMap<FName, FName> ChosenOptions;

			// With no Slate application the window cannot be built or answered; headless runs read -accept-failed instead.
			if (FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::TestMode))
			{
				// Test mode answers dialogs through FNullDialogService, which accepts; the window would wait for input.
				for (const TSharedPtr<const FValidatorBase>& Validator : NeedingDecision)
				{
					const TArray<FFailureResolutionOption> Options = Validator->GetFailureResolutionOptions();
					if (!Options.IsEmpty())
					{
						UE_LOGF(LogSubmitTool, Display, "[NullDialog] '%ls' needs a decision, taking its first option.", *Validator->GetValidatorName());
						ChosenOptions.Add(Validator->GetValidatorNameId(), Options[0].Id);
					}
				}
			}
			else if (FSlateApplication::IsInitialized())
			{
				FFailedValidationsDialogResult DialogResult = SFailedValidationsDialog::ShowModal(NeedingDecision);
				if (!DialogResult.bConfirmed)
				{
					UE_LOGF(LogSubmitTool, Log, "Submission canceled from the failed validations window");
					if (DialogResult.ActionAfterCancel)
					{
						DialogResult.ActionAfterCancel();
					}
					return;
				}

				ChosenOptions = MoveTemp(DialogResult.ChosenOptions);
			}
			else
			{
				// NeedingDecision was built above, after CheckForFileEdits, so this checks the current set rather than the one the caller saw.
				TArray<FString> AcceptedFailures;
				FCmdLineParameters::Get().GetValueArray(FSubmitToolCmdLine::AcceptFailed, AcceptedFailures);

				for (const TSharedPtr<const FValidatorBase>& Validator : NeedingDecision)
				{
					const TArray<FFailureResolutionOption> Options = Validator->GetFailureResolutionOptions();
					if (Options.IsEmpty() || (!AcceptedFailures.Contains(Validator->GetValidatorName()) && !AcceptedFailures.Contains(Validator->GetValidatorNameId().ToString())))
					{
						UE_LOGF(LogSubmitTool, Error, "Submission blocked: '%ls' needs a decision and is not in -accept-failed.", *Validator->GetValidatorName());
						return;
					}

					ChosenOptions.Add(Validator->GetValidatorNameId(), Options[0].Id);
				}

				UE_LOGF(LogSubmitTool, Display, "Proceeding past the failed validations; every listed validator is in -accept-failed and takes its first option.");
			}

			// Applied with the other description tags further down, once nothing else can abort the submit.
			for (const TSharedPtr<const FValidatorBase>& Validator : NeedingDecision)
			{
				const FName* ChosenOption = ChosenOptions.Find(Validator->GetValidatorNameId());
				for (const FFailureResolutionOption& Option : Validator->GetFailureResolutionOptions())
				{
					if (ChosenOption != nullptr && Option.Id == *ChosenOption)
					{
						ResolutionTags.Append(Option.TagsToAdd);
						if (Option.bRecordAsFailedValidation)
						{
							RecordedFailures.Add(Validator->GetValidatorNameId());
						}
					}
				}
			}
		}

		if (Parameters.IncompatibleFilesParams.IncompatibleFileGroups.Num() > 0)
		{
			const TArray<FSCFileRef>& FilesInCL = ChangelistService->GetFilesInCL();

			for (const FIncompatibleFilesGroup& FileGroup : Parameters.IncompatibleFilesParams.IncompatibleFileGroups)
			{
				TArray<size_t, TInlineAllocator<8>> Indexes;
				const FString StreamRoot = GetStreamRoot();

				for (const FSCFileRef& File : FilesInCL)
				{
					for (size_t i = 0; i < FileGroup.FileGroups.Num(); ++i)
					{
						const FString ReplacedPath = FileGroup.FileGroups[i].Replace(TEXT("$(StreamRoot)"), *StreamRoot);
						if (ReplacedPath.Equals(TEXT("*")) || File->GetDepotPath().Contains(ReplacedPath, ESearchCase::IgnoreCase))
						{
							if (!Indexes.Contains(i))
							{
								Indexes.Add(i);
							}
							break;
						}
					}
				}

				if (Indexes.Num() > 1)
				{
					const FText TextTitle = FText::FromString(FileGroup.Title);
					const FText TextDescription = FText::FromString(FileGroup.GetMessage().Replace(TEXT("$(StreamRoot)"), *StreamRoot));

					if (FileGroup.bIsError)
					{
						ServiceProvider->GetService<IDialogService>()->ShowInformationDialog(TextTitle, TextDescription);
						UE_LOGF(LogSubmitTool, Log, "Submission canceled due to incompatible files");
						return;
					}
					else if (!FSlateApplication::IsInitialized())
					{
						// Headless has no operator to confirm this submit-time prompt, and FNullDialogService
						// would silently answer "Submit". Fail closed unless the caller accepted the group.
						TArray<FString> AcceptedGroups;
						FCmdLineParameters::Get().GetValueArray(FSubmitToolCmdLine::AcceptIncompatibleFiles, AcceptedGroups);
						if (!AcceptedGroups.Contains(FileGroup.Title))
						{
							UE_LOGF(LogSubmitTool, Warning, "Headless -auto-submit: incompatible files in '%ls' require operator confirmation and the group is not in -%ls; not submitting.", *FileGroup.Title, *FSubmitToolCmdLine::AcceptIncompatibleFiles);
							return;
						}

						UE_LOGF(LogSubmitTool, Display, "Headless -auto-submit: proceeding past incompatible files in '%ls'; the group is in -%ls.", *FileGroup.Title, *FSubmitToolCmdLine::AcceptIncompatibleFiles);
					}
					else
					{
						if (ServiceProvider->GetService<IDialogService>()->ShowDialog(TextTitle, TextDescription, TArray<FString>{TEXT("Submit"), TEXT("Cancel")}) != EDialogFactoryResult::FirstButton)
						{
							UE_LOGF(LogSubmitTool, Log, "Submission canceled by user");
							return;
						}
					}
				}
			}
		}

		if (HasShelvedFiles())
		{
			const TArray<FSCFileRef>& ShelvedFiles = ChangelistService->GetShelvedFilesInCL();
			const TArray<FSCFileRef>& LocalFiles = ChangelistService->GetFilesInCL();
			const bool bShelfDiffers = DoesShelfFileListDiffer(ShelvedFiles, LocalFiles);

			// A dry run restores the shelf from the local files, which would lose a shelf that differs from them.
			if (bShelfDiffers && FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::DryRun))
			{
				const FString Reason = FString::Printf(TEXT("The shelf of CL %s is out of date: its files differ from the files open in the CL. Refresh the shelf, then run the dry run again; the shelf was left untouched."), *GetCLID());
				UE_LOGF(LogSubmitTool, Error, "Dry run refused: %ls", *Reason);
				SubmitFinishedCallback.Broadcast(FSubmitResult{ ESubmitOutcome::Failed, { Reason } });
				return;
			}

			if (!bSkipShelfDialog)
			{
				if (bShelfDiffers)
				{
					const FText TextTitle = NSLOCTEXT("SourceControl.SubmitWindow", "ShelveConflictTitle", "Shelve - Local conflict");

					const size_t MaxFilesToList = 5;
					TArray<FString> ShelvedList;
					TArray<FString> LocalList;
					for (size_t i = 0; i < MaxFilesToList; ++i)
					{
						if (i < ShelvedFiles.Num())
						{
							ShelvedList.Add(ShelvedFiles[i]->GetDepotPath());
						}

						if (i < LocalFiles.Num())
						{
							LocalList.Add(LocalFiles[i]->GetDepotPath());
						}
					}
					FString LocalListString = FSubmitToolCoreUtils::StringBuilderJoin<1024>(LocalList, TEXT("\n - "));
					if (LocalFiles.Num() > MaxFilesToList)
					{
						LocalListString = FString::Printf(TEXT("%s\n - And %zu other files"), *LocalListString, LocalFiles.Num() - MaxFilesToList);
					}

					FString ShelveListString = FSubmitToolCoreUtils::StringBuilderJoin<1024>(ShelvedList, TEXT("\n - "));
					if (ShelvedFiles.Num() > MaxFilesToList)
					{
						ShelveListString = FString::Printf(TEXT("%s\n - And %zu other files"), *ShelveListString, ShelvedFiles.Num() - MaxFilesToList);
					}

					const FString Description =
						FString::Printf(TEXT("The shelve filelist does not match the local filelist, due to p4 restrictions submit tool can only submit local content do you want to continue with the submit?\nLocal Files:\n - %s\n\nShelved Files:\n - %s"),
							*LocalListString,
							*ShelveListString);
					if (ServiceProvider->GetService<IDialogService>()->ShowDialog(TextTitle, FText::FromString(Description), TArray<FString>{TEXT("Delete Shelve and Submit"), TEXT("Cancel")}) != EDialogFactoryResult::Confirm)
					{
						UE_LOGF(LogSubmitTool, Log, "Submission canceled by user");
						return;
					}
				}
			}
		}

		CheckForFileEdits();
		bool bDecisionsOutdated = ValidationService->GetTasks().ContainsByPredicate([&NeedingDecision](const TWeakPtr<const FValidatorBase>& InValidator)
		{
			const TSharedPtr<const FValidatorBase> ValidatorPtr = InValidator.Pin();
			return ValidatorPtr != nullptr && ValidatorPtr->NeedsSubmitDecision() && !NeedingDecision.Contains(ValidatorPtr);
		});
		for (int32 Index = 0; Index < NeedingDecision.Num() && !bDecisionsOutdated; ++Index)
		{
			bDecisionsOutdated = NeedingDecision[Index]->GetState() != StatesShown[Index];
		}
		if (!IsCLValid() || bDecisionsOutdated)
		{
			UE_LOGF(LogSubmitTool, Warning, "Submission canceled: validations changed while the submit prompts were open.");
			ServiceProvider->GetService<IDialogService>()->ShowInformationDialog(FText::FromString(TEXT("Submission canceled")), FText::FromString(TEXT("Validation results changed while the submit prompts were open, for example because a file was edited. Review the validators and submit again.")));
			return;
		}

		// After the decline paths above: Dispose() flushes the description to P4 from WaitingUserInput.
		ApplyResolutionTags(ResolutionTags);
		if (!FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::DryRun))
		{
			EvaluateFailedValidatorsTag(RecordedFailures);
			EvaluateDisabledValidatorsTag();
			UpdateSubmitToolTag(true);
		}

		const ESubmitToolAppState PreviousState = SubmitToolState;
		ChangeState(ESubmitToolAppState::Submitting, IsIntegrationRequired() && LockdownStatus.bIsAllowlisted);
		if (SubmitToolState != ESubmitToolAppState::Submitting)
		{
			UE_LOGF(LogSubmitTool, Warning, "Cannot submit CL %ls from state '%ls'. Aborting submit.", *GetCLID(), *StaticEnum<ESubmitToolAppState>()->GetNameStringByValue(static_cast<int64>(PreviousState)));
			// No Submitting transition happened, so OnAppStateChanged will not take this attempt's tags back.
			RemoveTagsAddedForSubmit();
			return;
		}

		if (HasShelvedFiles())
		{
			ChangelistService->DeleteShelvedFiles(
				[this](const FSCCommand& InCmd) {
					// A changelist refresh that lands while the delete is in flight can move the state off Submitting.
					if (SubmitToolState != ESubmitToolAppState::Submitting)
					{
						UE_LOGF(LogSubmitTool, Warning, "CL %ls changed while its shelf was being deleted. Aborting submit.", *GetCLID());
						bShelfDeletedForSubmit = InCmd.bSuccess;
						RestoreShelfAfterFailedSubmit();
					}
					else if (InCmd.bSuccess)
					{
						bShelfDeletedForSubmit = true;
						Submit();
					}
					else
					{
						ChangeState(ESubmitToolAppState::WaitingUserInput);
					}
				}
			);
		}
		else
		{
			Submit();
		}
	}
	else
	{
		UE_LOGF(LogSubmitTool, Warning, "Attempted to submit, but all validators have not passed. Aborting submit.");
	}
}

void FModelInterface::RequestIntegration()
{
	if (IsCLValid() && EvaluateControlledLockdownAllowed())
	{
		EvaluateFailedValidatorsTag();
		EvaluateDisabledValidatorsTag();
		UpdateSubmitToolTag(true);
		IntegrationService->RequestIntegration(FOnBooleanValueChanged::CreateLambda([this](bool bSuccess)
			{
				if (bSuccess)
				{
					ChangeState(ESubmitToolAppState::Finished);
				}
			}));
	}
}
void FModelInterface::RefreshStateBasedOnFiles()
{
	TArray<FSCFileRef> LocalFiles = ChangelistService->GetFilesInCL();
	ValidationService->RefreshTasksApplicability();

	if (LocalFiles.IsEmpty())
	{
		const TArray<FSCFileRef>& ShelvedFiles = ChangelistService->GetShelvedFilesInCL();
		if (ShelvedFiles.IsEmpty() && (IsLorePushWithoutChanges() || IsLoreReviewWithoutValidation()))
		{
			// No files are left to be in a lockdown; the last file set's would still steer the main button.
			LockdownStatus = FSubmitToolLockdownData();
			TitleMessage.Reset();
			bIsControlledLock = false;
			if (bSubmitOnSuccessfulValidation)
			{
				UE_LOGF(LogSubmitTool, Warning, "Lore: auto-submit is off, there is no revision to validate.");
			}
		}
		if (ShelvedFiles.IsEmpty() && IsLorePushWithoutChanges())
		{
			UE_LOGF(LogSubmitTool, Display, "Lore: there are no pending files, and the remote does not hold the local head of branch '%ls'; Push publishes the branch.",
				*StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->GetBranchName());
			ChangeState(ESubmitToolAppState::WaitingUserInput);
		}
		else if (ShelvedFiles.IsEmpty() && IsLoreReviewWithoutValidation())
		{
			UE_LOGF(LogSubmitTool, Display, "Lore: there is nothing to commit or push, and no file of branch '%ls' changed since its last validated revision; once the description passes validation, Create or Update CR sends it as the change request.",
				*StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->GetBranchName());
			ChangeState(ESubmitToolAppState::WaitingUserInput);
		}
		else if (ShelvedFiles.IsEmpty())
		{
			const FString LoreReason = bIsLoreMode ? StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->GetSubmitRefusalReason() : FString();
			if (LoreReason.IsEmpty())
			{
				UE_LOGF(LogSubmitTool, Error, "There are no files in CL %ls, SUBMIT IS DISABLED", *ChangelistService->GetCLID());
			}
			else
			{
				UE_LOGF(LogSubmitTool, Error, "Lore: %ls. SUBMIT IS DISABLED", *LoreReason);
			}
			ChangeState(ESubmitToolAppState::Errored);
		}
		else
		{
			if (!HasSubmitToolTag())
			{
				UE_LOGF(LogSubmitTool, Warning, "This CL hasn't been validated and there are no local files. You need to unshelve and run validations.");
				ChangeState(ESubmitToolAppState::Errored);
			}
			else
			{
				// Copy the shelved file depot paths on the main thread since they are not safe to reference from other threads
				UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, ShelvedFilesDepotPaths = ChangelistService->GetShelvedFilesInCL()] {
					FSubmitToolLockdownData LockdownData = P4LockdownService->ArePathsInLockdown(ShelvedFilesDepotPaths, FixedLockdownIds);
					UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, LockdownData = MoveTemp(LockdownData)]() mutable
					{
						LockdownStatus = MoveTemp(LockdownData);
						TitleMessage = FSubmitToolCoreUtils::StringBuilderJoin(LockdownStatus.GroupMessages, TEXT("\n"));
						if (LockdownStatus.LockdownType == ELockdownType::Hardcore)
						{
							UE_LOGF(LogSubmitTool, Log, "There are no local files in CL %ls, Submit is disabled but you can still request an Integration with your shelved files", *ChangelistService->GetCLID());
							ChangeState(ESubmitToolAppState::WaitingUserInput);
						}
						else
						{
							UE_LOGF(LogSubmitTool, Error, "There are no files in CL %ls, SUBMIT IS DISABLED", *ChangelistService->GetCLID());
							ChangeState(ESubmitToolAppState::Errored);
						}
					}, LowLevelTasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);
				});
			}
		}
	}
	else
	{
		const TArray<FSCCStream*>& Streams = SourceControlService->GetClientStreams();
		if (!Streams.IsEmpty())
		{
			FString StreamsMsg = FString::JoinBy(Streams, TEXT(" -> "), [](const FSCCStream* InStr) { return InStr->Name; });
			for (const FSCFileRef& File : ChangelistService->GetFilesInCL())
			{
				bool bMappedToView = false;

				for (const FSCCStream* Str : Streams)
				{
					if (File->GetDepotPath().StartsWith(Str->Name))
					{
						bMappedToView = true;
						break;
					}

					for (const FString& ImportStream : Str->AdditionalImportPaths)
					{
						if (File->GetDepotPath().StartsWith(ImportStream))
						{
							bMappedToView = true;
							break;
						}
					}
				}

				if (!bMappedToView)
				{
					UE_LOGF(LogSubmitTool, Warning, "File %ls is not in the stream that the workspace is set to: %ls", *File->GetDepotPath(), *StreamsMsg);
				}
			}
		}

		// Copy the file depot paths on the main thread since they are not safe to reference from other threads
		UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, FilesDepotPaths = ChangelistService->GetFilesInCL()] {
			FSubmitToolLockdownData LockdownData = P4LockdownService->ArePathsInLockdown(FilesDepotPaths, FixedLockdownIds);
			UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, LockdownData = MoveTemp(LockdownData)]() mutable
			{
				LockdownStatus = MoveTemp(LockdownData);
				TitleMessage = FSubmitToolCoreUtils::StringBuilderJoin(LockdownStatus.GroupMessages, TEXT("\n"));
				ChangeState(ESubmitToolAppState::WaitingUserInput);
			}, LowLevelTasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);
		});
	}
}

void FModelInterface::OnChangelistReady(bool bIsValid)
{
	if (bIsValid && bLoreDraftRestoreRequested)
	{
		ApplyLoreDraftDescription();
	}

	if (SubmitToolState == ESubmitToolAppState::Initializing)
	{
		if (bIsValid)
		{
			UE_LOGF(LogSubmitTool, Log, "Retrieved information for CL %ls", *ChangelistService->GetCLID());
			// Preflight info is keyed by a Perforce changelist; a Lore change has none to look up.
			if (!bIsLoreMode)
			{
				PreflightService->FetchPreflightInfo(true);
			}

			TagService->ParseCLDescription();
			// No change request service traffic at all while change request creation is off.
			if (!bIsLoreMode || GetLoreCreateReviewForSubmit())
			{
				SwarmService->FetchReview(OnGetReviewComplete::CreateRaw(this, &FModelInterface::OnGetUsersFromSwarmCompleted));
			}

			RefreshStateBasedOnFiles();
			// With no revision to validate, the description validators still run.
			if (!ChangelistService->GetFilesInCL().IsEmpty() || IsLoreReviewWithoutValidation())
			{
				UpdateSubmitToolTag(false);
				ValidationService->CheckForTagSkips();

				// The description is all there is to validate then, so it is validated even without tag values.
				ETaskArea ValidateArea = IsLoreReviewWithoutValidation() ? ETaskArea::Everything : ~ETaskArea::Changelist;
				for (const FTag* Tag : TagService->GetTagsArray())
				{
					if (Tag->GetValues().Num() != 0)
					{
						ValidateArea = ETaskArea::Everything;
						break;
					}
				}

				// Headless -validate drives validation itself, exactly once; this UI auto-kickoff would
				// queue every validator a second time (duplicate stream events, double re-shelve), so
				// exclude it like test-mode.
				if (!UpdateService->CheckForNewVersion()
					&& !FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::TestMode)
					&& !FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate))
				{
					// Delay auto-queuing of validators to allow the UI to be initialized
					FTSTicker::RemoveTicker(ValidateTickHandle);
					ValidateTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, ValidateArea](float) { ValidateByArea(ValidateArea); return false; }), 0.1f);
				}
			}

			FileRefreshedCallback.Broadcast();
		}
		else
		{
			UE_LOGF(LogSubmitTool, Error, "Couldn't retrieve information for CL %ls", *ChangelistService->GetCLID());
			ChangeState(ESubmitToolAppState::Errored);
		}
	}
}

void FModelInterface::OnChangelistRefresh(ETaskArea InChangeType)
{
	// If we're waiting for a shelf, check again here to detect same file number but different content when files were refreshed in P4V
	if (!ChangelistService->IsShelfReady())
	{
		ChangelistService->CheckShelfIsUpToDate(nullptr);
	}

	if (InChangeType != ETaskArea::None)
	{
		if ((InChangeType & ETaskArea::Changelist) == ETaskArea::Changelist)
		{
			TagService->ParseCLDescription();
		}

		if ((InChangeType & (ETaskArea::LocalFiles | ETaskArea::ShelvedFiles)) != ETaskArea::None)
		{
			// Do state refresh before broadcasting events
			RefreshStateBasedOnFiles();
		}

		if ((InChangeType & ETaskArea::LocalFiles) == ETaskArea::LocalFiles)
		{
			FileRefreshedCallback.Broadcast();
		}

		ValidationService->InvalidateForChanges(InChangeType);
	}
}

void FModelInterface::Submit()
{
	if (PresubmitOperationsService->AreTasksPendingQueue())
	{
		// This will call submit again when it's done
		PresubmitOperationsService->CheckForTagSkips();
		if (PresubmitOperationsService->QueueAll())
		{
			return;
		}
	}

	auto AddendumAccumulator = [](const TArray<FString>& InAddendums, const FString& InDescription, FString& InOutAccumulated) {
		for (const FString& Str : InAddendums)
		{
			if (!InDescription.Contains(Str, ESearchCase::IgnoreCase))
			{
				InOutAccumulated += (TEXT("\n") + Str);
			}
		}
		};

	const FString& CLDescription = GetCLDescription();
	FString Addendums;
	AddendumAccumulator(ValidationService->GetAddendums(), CLDescription, Addendums);
	AddendumAccumulator(PresubmitOperationsService->GetAddendums(), CLDescription, Addendums);
	AddendumAccumulator(Parameters.GeneralParameters.AutomaticChangelistTags, CLDescription, Addendums);
	Addendums = FConfiguration::Substitute(Addendums);

	if (FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::DryRun))
	{
		UE_LOGF(LogSubmitTool, Display, "Dry run: not submitting CL %ls; the description would gain:%ls", *GetCLID(), Addendums.IsEmpty() ? TEXT(" nothing") : *Addendums);
		RestoreShelfAfterFailedSubmit([this](bool bRestored)
			{
				ChangeState(ESubmitToolAppState::WaitingUserInput);
				SubmitFinishedCallback.Broadcast(FSubmitResult{ ESubmitOutcome::DryRun, bRestored ? TArray<FString>{} : TArray<FString>{ TEXT("The shelf deleted before submitting could not be restored.") }, !bRestored });
			});
		return;
	}

	ChangelistService->Submit(Addendums, 
		[this](const FSCCommand& InCmd) {
			OnSubmitOperationComplete(InCmd);
		}		
	);
}

void FModelInterface::OnPresubmitOperationsComplete(bool bInSuccess)
{
	// A changelist refresh while presubmit ran can move the state off Submitting, which also took back this attempt's resolution tags.
	if (bInSuccess && SubmitToolState != ESubmitToolAppState::Submitting)
	{
		UE_LOGF(LogSubmitTool, Warning, "CL %ls changed while presubmit operations were running. Aborting submit.", *GetCLID());
		PresubmitOperationsService->ResetStates();
		RestoreShelfAfterFailedSubmit();
	}
	else if (bInSuccess)
	{
		Submit();
	}
	else
	{
		UE_LOGF(LogSubmitTool, Warning, "Presubmit operations have failed, submission is not possible, please fix errors and try again.");
		PresubmitOperationsService->ResetStates();
		RestoreShelfAfterFailedSubmit();
	}
}


void FModelInterface::OnSubmitOperationComplete(const FSCCommand& InCmd)
{
	if (InCmd.bSuccess)
	{
		const FString* SubmittedCLString = nullptr;
		for (const FSCCRecord& Record : InCmd.Values)
		{
			SubmittedCLString = Record.Find(TEXT("submittedChange"));
			if (SubmittedCLString != nullptr)
			{
				UE_LOGF(LogSubmitToolP4, Log, "Submitted CL: %ls", **SubmittedCLString);
				break;
			}
		}

		for (const TWeakPtr<const FValidatorBase>& Task : ValidationService->GetTasks())
		{
			if (Task.Pin()->Definition->bIsDisabled)
			{
				if (TSharedPtr<ITelemetryService> TelemetryService = ServiceProvider->GetService<ITelemetryService>())
				{
					TelemetryService->CustomEvent(TEXT("SubmitTool.StandAlone.Submit.ValidatorDisabled"),
						MakeAnalyticsEventAttributeArray(
							TEXT("TaskId"), Task.Pin()->GetValidatorName()
						)
					);
				}
			}
		}	

		FString SubmittedCL;
		int64 CLNumber;
		if (bIsLoreMode && SubmittedCLString != nullptr && !SubmittedCLString->IsEmpty())
		{
			// A Lore submit is identified by its revision hash, which is not a number.
			CLNumber = 0;
			SubmittedCL = *SubmittedCLString;
		}
		else if (SubmittedCLString == nullptr || !LexTryParseString(CLNumber, **SubmittedCLString))
		{
			CLNumber = 0;
			SubmittedCL = TEXT("0");
		}
		else
		{
			SubmittedCL = *SubmittedCLString;
		}

		FConfiguration::AddOrUpdateEntry(TEXT("$(SubmittedCL)"), SubmittedCL);

		// Same value as the Start event: on Lore the stream the official branch mirrors, when known.
		const FString LoreOfficialStream = GetLoreOfficialBranch().Stream;
		TArray<FAnalyticsEventAttribute> SubmitSuccessAttribs = MakeAnalyticsEventAttributeArray(
			TEXT("Stream"), LoreOfficialStream.IsEmpty() ? SourceControlService->GetCurrentStreamName() : LoreOfficialStream,
			TEXT("SubmittedCL"), MoveTemp(SubmittedCL),
			TEXT("SubmittedCLNumber"), MoveTemp(CLNumber),
			TEXT("Headless"), FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate));

		for (const TWeakPtr<const FValidatorBase>& Validator : ValidationService->GetTasks())
		{
			const TSharedPtr<const FValidatorBase> Ptr = Validator.Pin();
			if (Ptr != nullptr)
			{
				EValidationStates State = Ptr->Definition->bIsStealthMode ? Ptr->GetStealthState() : Ptr->GetState();
				AppendAnalyticsEventAttributeArray(SubmitSuccessAttribs,
					FString::Printf(TEXT("V_%s"), *Ptr->GetValidatorNameId().ToString()), StaticEnum<EValidationStates>()->GetNameStringByValue(static_cast<int64>(State)).Replace(TEXT("_"), TEXT(" ")));
			}
		}

		if (TSharedPtr<ITelemetryService> TelemetryService = ServiceProvider->GetService<ITelemetryService>())
		{
			TelemetryService->SubmitSucceeded(MoveTemp(SubmitSuccessAttribs));
		}
		
		// We've submitted, or tried to submit and failed so we only let the user close the app
		ChangeState(ESubmitToolAppState::Finished);
		// Headless -auto-submit must not pop a browser or touch the clipboard on an agent machine.
		if(FSlateApplication::IsInitialized() && FSubmitToolUserPrefs::Get()->bOpenJiraOnSubmit)
		{
			if (SubmittedCLString != nullptr && SubmittedCLString->IsNumeric())
			{
				FPlatformApplicationMisc::ClipboardCopy(**SubmittedCLString);
				UE_LOGF(LogSubmitToolP4, Log, "Submitted CL copied to clipboard: %ls", **SubmittedCLString);
			}


			FTag* JiraTag = TagService->GetTagOfType(TEXT("JiraIssue"));
			if (JiraTag != nullptr && JiraTag->GetValues().Num() != 0)
			{
				for (const FString& JiraValue : JiraTag->GetValues())
				{
					if (!JiraValue.Equals(TEXT("none"), ESearchCase::IgnoreCase) && !JiraValue.Equals(TEXT("nojira"), ESearchCase::IgnoreCase))
					{
						FString Url = FString::Printf(TEXT("https://%s/browse/%s"), *Parameters.JiraParameters.ServerAddress, *JiraValue);
						FPlatformProcess::LaunchURL(*Url, nullptr, nullptr);
					}
				}
			}
		}

		if (FSlateApplication::IsInitialized() && FSubmitToolUserPrefs::Get()->bOpenRobomergeTrackCL && !Parameters.GeneralParameters.RobomergeTrackUrl.IsEmpty() && SubmittedCLString != nullptr && SubmittedCLString->IsNumeric())
		{
			FPlatformProcess::LaunchURL(*FConfiguration::Substitute(Parameters.GeneralParameters.RobomergeTrackUrl), nullptr, nullptr);
		}

		if (bIsLoreMode && FSlateApplication::IsInitialized() && FSubmitToolUserPrefs::Get()->bOpenChangeRequestAfterPush)
		{
			const FString& ReviewUrl = StaticCastSharedPtr<FLoreChangelistService>(ChangelistService)->GetSubmitReviewUrl();
			if (!ReviewUrl.IsEmpty())
			{
				UE_LOGF(LogSubmitTool, Log, "Lore: opening the change request: %ls", *ReviewUrl);
				FPlatformProcess::LaunchURL(*ReviewUrl, nullptr, nullptr);
			}
		}

		SubmitFinishedCallback.Broadcast(FSubmitResult{ ESubmitOutcome::Submitted, {} });

		if (FSubmitToolUserPrefs::Get()->bCloseOnSubmit && MainTab.IsValid())
		{
			MainTab.Pin()->RequestCloseTab();
		}
	}
	else
	{
		FSubmitResult Result;
		Algo::Transform(InCmd.Results.ErrorMessages, Result.Errors, [](const FText& InError) { return InError.ToString(); });
		TFunction<void(bool)> FinishFailedSubmit = [this, Result = MoveTemp(Result)](bool bRestored) mutable
			{
				if (!bRestored)
				{
					Result.Errors.Add(TEXT("The shelf deleted before submitting could not be restored."));
					Result.bShelfNotRestored = true;
				}
				ChangeState(ESubmitToolAppState::WaitingUserInput);
				SubmitFinishedCallback.Broadcast(Result);
			};

		if (InCmd.bDroppedConnection)
		{
			// Set by a user cancel or a lost connection; the server may still have committed the submit.
			const bool bNotRestored = bShelfDeletedForSubmit;
			if (bNotRestored)
			{
				bShelfDeletedForSubmit = false;
				UE_LOGF(LogSubmitTool, Warning, "Submit was cancelled or lost its connection; not restoring the deleted shelf for CL %ls.", *GetCLID());
				ServiceProvider->GetService<IDialogService>()->ShowInformationDialog(FText::FromString(TEXT("Shelf Not Restored")),
					FText::FromString(FString::Printf(TEXT("The submit was cancelled or lost its connection, so the shelf deleted before submitting was not restored.\n\nCheck CL %s in P4V and re-shelve it if it is still pending."), *GetCLID())));
			}
			FinishFailedSubmit(!bNotRestored);
		}
		else
		{
			// Input stays disabled until the shelve lands so a retry cannot race it.
			RestoreShelfAfterFailedSubmit(MoveTemp(FinishFailedSubmit));
		}
	}
}

void FModelInterface::RestoreShelfAfterFailedSubmit(TFunction<void(bool bRestored)> OnComplete)
{
	if (!bShelfDeletedForSubmit || ChangelistService->GetFilesInCL().IsEmpty())
	{
		const bool bNotRestored = bShelfDeletedForSubmit;
		if (bNotRestored)
		{
			UE_LOGF(LogSubmitTool, Warning, "Submit failed and CL %ls has no open files; its deleted shelf cannot be restored.", *GetCLID());
		}
		bShelfDeletedForSubmit = false;

		if (OnComplete.IsSet())
		{
			OnComplete(!bNotRestored);
		}
		return;
	}
	bShelfDeletedForSubmit = false;

	UE_LOGF(LogSubmitTool, Log, "Restoring the shelf deleted for the submit of CL %ls from the local files.", *GetCLID());
	ChangelistService->CreateShelvedFiles([this, OnComplete = MoveTemp(OnComplete)](const FSCCommand& InCmd)
		{
			if (InCmd.bSuccess)
			{
				UE_LOGF(LogSubmitTool, Log, "Shelf for CL %ls restored.", *GetCLID());
			}
			else
			{
				UE_LOGF(LogSubmitTool, Error, "Submit failed and the shelf deleted for it could not be restored for CL %ls.", *GetCLID());
				ServiceProvider->GetService<IDialogService>()->ShowInformationDialog(FText::FromString(TEXT("Shelf Not Restored")),
					FText::FromString(FString::Printf(TEXT("The submit failed and the shelf deleted before submitting could not be restored.\n\nRe-shelve CL %s from P4V."), *GetCLID())));
			}

			if (OnComplete.IsSet())
			{
				OnComplete(InCmd.bSuccess);
			}
		});
}

bool FModelInterface::Tick(float InDeltaTime)
{
	switch (SubmitToolState)
	{
		case ESubmitToolAppState::WaitingUserInput:
			if (SwarmService->IsRequestRunning() || JiraService->IsBlockingRequestRunning())
			{
				ChangeState(ESubmitToolAppState::P4BlockingOperation);
			}
			break;

		case ESubmitToolAppState::P4BlockingOperation:
			if (!SwarmService->IsRequestRunning() && !ChangelistService->HasP4OperationsRunning() && !JiraService->IsBlockingRequestRunning())
			{
				ChangeState(ESubmitToolAppState::WaitingUserInput);
			}
			break;

		default:
			break;
	}

	return true;
}

void FModelInterface::ChangeState(ESubmitToolAppState newState, bool bForce)
{
	if (!IsInGameThread())
	{
		AsyncTask(ENamedThreads::GameThread, [newState, bForce] { ChangeState(newState,bForce); });
		return;
	}
	ensure(IsInGameThread());

	const ESubmitToolAppState CurrentState = SubmitToolState;
	if (bForce)
	{
		UE_LOGF(LogSubmitToolDebug, Log, "Transitioned state from '%ls' to '%ls'", *StaticEnum<ESubmitToolAppState>()->GetNameStringByValue(static_cast<int64>(SubmitToolState)), *StaticEnum<ESubmitToolAppState>()->GetNameStringByValue(static_cast<int64>(newState)));
		SubmitToolState = newState;
		OnStateChanged.Broadcast(CurrentState, SubmitToolState);
	}
	else
	{
		if (SubmitToolAppState::AllowedTransitions.Contains(SubmitToolState))
		{
			const TArray<ESubmitToolAppState>& allowedStates = SubmitToolAppState::AllowedTransitions[SubmitToolState];
			if (allowedStates.Contains(newState))
			{
				UE_LOGF(LogSubmitToolDebug, Log, "Transitioned state from '%ls' to '%ls'", *StaticEnum<ESubmitToolAppState>()->GetNameStringByValue(static_cast<int64>(SubmitToolState)), *StaticEnum<ESubmitToolAppState>()->GetNameStringByValue(static_cast<int64>(newState)));
				SubmitToolState = newState;
				OnStateChanged.Broadcast(CurrentState, SubmitToolState);
			}
			else
			{
				UE_LOGF(LogSubmitToolDebug, Warning, "Invalid state transition requested from '%ls' to '%ls'", *StaticEnum<ESubmitToolAppState>()->GetNameStringByValue(static_cast<int64>(SubmitToolState)), *StaticEnum<ESubmitToolAppState>()->GetNameStringByValue(static_cast<int64>(newState)));
			}
		}
		else
		{
			UE_LOGF(LogSubmitToolDebug, Warning, "Transition not allowed from '%ls' to '%ls'", *StaticEnum<ESubmitToolAppState>()->GetNameStringByValue(static_cast<int64>(SubmitToolState)), *StaticEnum<ESubmitToolAppState>()->GetNameStringByValue(static_cast<int64>(newState)));
		}
	}
}

void FModelInterface::OnGetUsersFromSwarmCompleted(const TUniquePtr<FSwarmReview>& InReview, const FString& InErrorMessage)
{
	if (!InReview.IsValid())
	{
		if (bIsLoreMode)
		{
			UE_LOGF(LogSubmitTool, Log, "Lore: could not retrieve the change request of the branch. %ls", *InErrorMessage);
		}
		else
		{
			UE_LOGF(LogSubmitTool, Log, "Could not retrieve swarm review for current changelist. %ls", *InErrorMessage);
		}
		return;
	}

	TArray<const FTag*> TargetTags;

	for (const FTag* Tag : TagService->GetTagsArray())
	{
		if (Tag->Definition.InputSubType.Equals(TEXT("SwarmApproved"), ESearchCase::IgnoreCase))
		{
			TargetTags.Add(Tag);
		}
	}

	if (!TargetTags.IsEmpty())
	{
		TArray<FString> SwarmUserValues;

		for (const TPair<FString, FSwarmReviewParticipant>& Participant : InReview->Participants)
		{
			if (Participant.Key.Equals(InReview->Author, ESearchCase::IgnoreCase))
			{
				continue;
			}

			if (Participant.Value.Vote.Value == 1)
			{
				if (!SwarmUserValues.Contains(Participant.Key) && !SwarmUserValues.Contains(TEXT("@") + Participant.Key))
				{
					SwarmUserValues.Add(Participant.Key);
				}
			}
		}

		if (!SwarmUserValues.IsEmpty())
		{
			bool bApplied = false;

			for (const FTag* Tag : TargetTags)
			{
				if (Tag->GetValues() != SwarmUserValues)
				{
					SetTagValues(*Tag, SwarmUserValues);
					bApplied = true;
				}
			}

			if (bApplied)
			{
				if (bIsLoreMode)
				{
					UE_LOGF(LogSubmitTool, Log, "Lore: #rb set to the users who approved change request %d: %ls", InReview->Id, *FSubmitToolCoreUtils::StringBuilderJoin<128>(SwarmUserValues, TEXT(", ")));
				}
				else
				{
					UE_LOGF(LogSubmitTool, Log, "RB tag set to users that upvoted review '%d' Users: %ls", InReview->Id, *FSubmitToolCoreUtils::StringBuilderJoin<128>(SwarmUserValues, TEXT(", ")));
				}
				UE_LOGF(LogSubmitToolDebug, Log, "Re-running Tag validator after applying the #rb from the %ls", bIsLoreMode ? TEXT("change request") : TEXT("Swarm review"));
				ValidateCLDescription();
			}
		}
	}
}

void FModelInterface::OnSwarmCreateCompleted(bool InResult, const FString& InMessage)
{
	bSwarmReviewRequestInFlight = false;
	if (!InResult)
	{
		SwarmReviewRequestError = InMessage.IsEmpty() ? FString(TEXT("Swarm did not create the review.")) : FString::Printf(TEXT("Swarm did not create the review: %s"), *InMessage);
	}
	else
	{
		CreatedSwarmReviewUrl = InMessage;
		OnGetUsersFromSwarmCompleted(SwarmService->GetReview(), FString());
		if (!FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate))
		{
			ShowSwarmReview();
		}
	}
}


void FModelInterface::ValidateChangelist(const TArray<FName>& InValidatorIds) const
{
	// A selection also queues the validators it depends on, so their needs (such as a current shelf) count too.
	const TSet<FName> Selection = ValidationService->GetSelectionWithDependencies(InValidatorIds);
	TArray<const TWeakPtr<const FValidatorBase>> Validators;
	for (const TWeakPtr<const FValidatorBase>& Validator : ValidationService->GetTasks())
	{
		const TSharedPtr<const FValidatorBase> SharedValidator = Validator.Pin();
		if (SharedValidator != nullptr && (InValidatorIds.IsEmpty() || Selection.Contains(SharedValidator->GetValidatorNameId())) && SharedValidator->IsEnabled() && SharedValidator->GetState() != EValidationStates::Not_Applicable)
		{
			Validators.Add(Validator);
		}
	}

	PreValidate(Validators);
	if (InValidatorIds.IsEmpty())
	{
		ValidationService->QueueAll();
	}
	else
	{
		ValidationService->QueueSelected(InValidatorIds);
	}
}

void FModelInterface::ValidateSingle(const FName& ValidatorId, bool bForce) const
{
	TArray<const TWeakPtr<const FValidatorBase>> Validators;
	for (const TWeakPtr<const FValidatorBase>& Validator : ValidationService->GetTasks())
	{
		const TSharedPtr<const FValidatorBase> SharedValidator = Validator.Pin();
		if (SharedValidator != nullptr && SharedValidator->GetValidatorNameId() == ValidatorId && SharedValidator->IsEnabled() && SharedValidator->GetState() != EValidationStates::Not_Applicable)
		{
			Validators.Add(Validator);
		}
	}

	PreValidate(Validators);
	ValidationService->QueueSingle(ValidatorId, bForce);
}

void FModelInterface::ValidateByArea(const ETaskArea InValidateArea) const
{
	TArray<const TWeakPtr<const FValidatorBase>> Validators;
	for (const TWeakPtr<const FValidatorBase>& Validator : ValidationService->GetTasks())
	{
		const TSharedPtr<const FValidatorBase> SharedValidator = Validator.Pin();
		if (SharedValidator != nullptr && (SharedValidator->Definition->TaskArea & InValidateArea) != ETaskArea::None && SharedValidator->IsEnabled() && SharedValidator->GetState() != EValidationStates::Not_Applicable)
		{
			Validators.Add(Validator);
		}
	}
	PreValidate(Validators);
	ValidationService->QueueByArea(InValidateArea);
}

void FModelInterface::PreValidate(const TArray<const TWeakPtr<const FValidatorBase>>& InValidators) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FModelInterface::PreValidate);
	bool bRequiresShelf = false;
	for (const TWeakPtr<const FValidatorBase>& Validator : InValidators)
	{
		const TSharedPtr<const FValidatorBase> SharedValidator = Validator.Pin();
		if (SharedValidator != nullptr && SharedValidator->IsEnabled() && SharedValidator->GetState() != EValidationStates::Not_Applicable)
		{
			bRequiresShelf |= SharedValidator->Definition->bRequireShelveOperation;
		}
	}

	if (bRequiresShelf)
	{
		ChangelistService->EnsureShelfIsCurrent([this](bool bInShelfReady) { ValidationService->SetShelfUnavailable(!bInShelfReady); });
	}
}

void FModelInterface::ToggleValidator(const FName& ValidatorId)
{
	ValidationService->ToggleEnabled(ValidatorId);
	EvaluateDisabledValidatorsTag();
}

bool FModelInterface::RemoveTagFromDescription(const FString& InTag, FString& InOutCLDescription) const
{
	int32 Loc = InOutCLDescription.Find(InTag);
	if (Loc != INDEX_NONE)
	{
		size_t EndPos = Loc + InTag.Len();
		while (EndPos < InOutCLDescription.Len())
		{
			if (InOutCLDescription[EndPos] == TCHAR('\n'))
			{
				++EndPos;
				break;
			}
			++EndPos;
		}

		if (Loc != 0 && InOutCLDescription[Loc - 1] == '\n' && (EndPos - InOutCLDescription.Len()) < 2)
		{
			Loc--;
		}

		UE_LOGF(LogSubmitToolDebug, Log, "Removed tag %ls", *InOutCLDescription.Mid(Loc, EndPos - Loc));
		InOutCLDescription.RemoveAt(Loc, EndPos - Loc);
		return true;
	}

	return false;
}

const FString& FModelInterface::GetTitleMessage() const
{
	if (TitleMessage.IsEmpty())
	{
		if (FDateTime::Now().GetHour() < Parameters.GeneralParameters.EarlySubmitHour24 || FDateTime::Now().GetHour() >= Parameters.GeneralParameters.LateSubmitHour24)
		{
			TitleMessage = Parameters.GeneralParameters.OutOfHoursSubmitMessage.Replace(TEXT("$(DateTime)"), *FDateTime::Now().ToFormattedString(TEXT("%H:%M")));
		}
	}

	return TitleMessage;
}

void FModelInterface::DynamicValidatorLockdownRefreshed(const FValidatorBase& InValidator)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FModelInterface::DynamicValidatorLockdownRefreshed);
	bool bNeedsUpdate = false;
	const TSet<FString>& NewSet = InValidator.GetLockdownIds();

	if (DynamicValidatorLockdownIds.Contains(InValidator.GetValidatorNameId()))
	{
		const TSet<FString>& CurrentSet = DynamicValidatorLockdownIds[InValidator.GetValidatorNameId()];
		bNeedsUpdate = NewSet.Num() != CurrentSet.Num() || !CurrentSet.Includes(NewSet);
	}
	else
	{
		bNeedsUpdate = !NewSet.IsEmpty();
	}

	if (bNeedsUpdate)
	{
		if (NewSet.IsEmpty())
		{
			DynamicValidatorLockdownIds.Remove(InValidator.GetValidatorNameId());
		}
		else
		{
			DynamicValidatorLockdownIds.FindOrAdd(InValidator.GetValidatorNameId()) = NewSet;
		}

		ReevaluateControlledLockdown();
	}
}

void FModelInterface::ReevaluateControlledLockdown()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FModelInterface::ReevaluateControlledLockdown);
	TSet<FString> NewLockdownIds = FixedLockdownIds;
	for (const TPair<FName, TSet<FString>>& ValidatorLockdownIds : DynamicValidatorLockdownIds)
	{
		NewLockdownIds.Append(ValidatorLockdownIds.Value);
	}

	UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, FilesDepotPaths = ChangelistService->GetFilesInCL(), NewLockdownIds = MoveTemp(NewLockdownIds)]() mutable {
		FSubmitToolLockdownData LockdownData = P4LockdownService->ArePathsInLockdown(FilesDepotPaths, MoveTemp(NewLockdownIds));
		UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, LockdownData = MoveTemp(LockdownData)]() mutable
			{
				LockdownStatus = MoveTemp(LockdownData);
				TitleMessage = FSubmitToolCoreUtils::StringBuilderJoin(LockdownStatus.GroupMessages, TEXT("\n"));
				EvaluateControlledLockdownAllowed();
			}, LowLevelTasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);
		});
}

bool FModelInterface::EvaluateControlledLockdownAllowed()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FModelInterface::EvaluateControlledLockdownAllowed);
	if (!LockdownStatus.RequiredTags.IsEmpty())
	{
		bool bFillsRequirements = true;
		for (const TPair<FString, FLockdownTagRequirement>& RequiredTag : LockdownStatus.RequiredTags)
		{
			const FLockdownTagRequirement& Requirement = RequiredTag.Value;

			FTagDefinition Definition;
			Definition.TagId = Requirement.Tag;
			FTag TransientTag(Definition);
			TransientTag.ParseTag(ChangelistService->GetCLDescription());

			bool bFillsTagRequirements = TransientTag.IsEnabled() && Requirement.Approvers.Num() == 0;
			for (const FString& Value : TransientTag.GetValues())
			{
				if (Requirement.Approvers.Contains(Value))
				{
					bFillsTagRequirements = true;
					break;
				}
			}

			if (!bFillsTagRequirements)
			{
				if (Requirement.Approvers.Num() == 0)
				{
					UE_LOGF(LogSubmitTool, Error, "Your CL contains changes under controlled lockdown %ls requiring the tag %ls", *Requirement.GroupName, *Requirement.Tag);
				}
				else
				{
					UE_LOGF(LogSubmitTool, Error, "Your CL contains changes under controlled lockdown %ls requiring the tag %ls followed by one of approved allowlisters:\n%ls", *Requirement.GroupName, *Requirement.Tag, *FSubmitToolCoreUtils::StringBuilderJoin(Requirement.Approvers, TEXT(", ")));
				}
			}

			bFillsRequirements &= bFillsTagRequirements;
		}

		if (bFillsRequirements)
		{
			bIsControlledLock = false;
			return !bIsControlledLock;
		}
		else
		{
			if (!bIsControlledLock)
			{
				UE_LOGF(LogSubmitTool, Error, "Additional info:\n%ls", *FSubmitToolCoreUtils::StringBuilderJoin(LockdownStatus.GroupMessages, TEXT("\n")));
			}

			bIsControlledLock = true;
			return !bIsControlledLock;
		}
	}

	bIsControlledLock = false;
	return !bIsControlledLock;
}
