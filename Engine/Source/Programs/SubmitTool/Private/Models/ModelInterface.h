// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Logic/TasksService.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Logic/Services/Interfaces/IChangelistService.h"
#include "Logic/Services/Interfaces/ITagService.h"
#include "Logic/Services/Interfaces/ILockdownService.h"
#include "Logic/Services/Interfaces/ICredentialsService.h"
#include "Logic/JiraService.h"
#include "Logic/IntegrationService.h"
#include "Logic/Services/Interfaces/IReviewService.h"
#include "Logic/PreflightService.h"
#include "Logic/UpdateService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Lore/LoreOfficialBranch.h"
#include "Models/Tag.h"
#include "Models/PreflightData.h"

#include "Parameters/SubmitToolParameters.h"
#include "Lore/LoreReviewChoice.h"

#include "ModelInterface.generated.h"
class SDockTab;

UENUM()
enum class ESubmitToolAppState : uint8 {
	None = 0,
	Initializing = 1,
	WaitingUserInput = 2,
	Errored = 3,
	P4BlockingOperation = 4,
	Submitting = 5,
	Finished = 7,
};

namespace SubmitToolAppState {

	using StateList = const TArray<ESubmitToolAppState>;

	// Allowed states to transition from the original state.
	const TMap<const ESubmitToolAppState, StateList> AllowedTransitions =
	{
		{ ESubmitToolAppState::Initializing, StateList {
				ESubmitToolAppState::WaitingUserInput,
				ESubmitToolAppState::P4BlockingOperation,
				ESubmitToolAppState::Errored
		}},
		{ ESubmitToolAppState::WaitingUserInput, StateList {
				ESubmitToolAppState::Submitting,
				ESubmitToolAppState::Errored,
				ESubmitToolAppState::P4BlockingOperation
		}},
		{ ESubmitToolAppState::Errored, StateList {
			ESubmitToolAppState::WaitingUserInput
		}},
		{ ESubmitToolAppState::P4BlockingOperation, StateList {
				ESubmitToolAppState::WaitingUserInput,
				ESubmitToolAppState::Errored,
				ESubmitToolAppState::Finished
		}},
		{ ESubmitToolAppState::Submitting, StateList {
				ESubmitToolAppState::WaitingUserInput,
				ESubmitToolAppState::Errored,
				ESubmitToolAppState::Finished
		}},
		{ ESubmitToolAppState::Finished, StateList {
			ESubmitToolAppState::Errored
		}}
	};
}

DECLARE_MULTICAST_DELEGATE(FPreSubmitCallBack)
DECLARE_MULTICAST_DELEGATE(FFilesRefresh)
enum class ESubmitOutcome : uint8
{
	Submitted,
	Failed,
	/// -dry-run: everything up to the p4 submit ran, and the p4 submit did not.
	DryRun
};

/// How a submit attempt ended. Errors holds p4's messages for a failed one.
struct FSubmitResult
{
	ESubmitOutcome Outcome = ESubmitOutcome::Failed;
	TArray<FString> Errors;
	/// The shelf deleted for the submit could not be restored; Errors says so.
	bool bShelfNotRestored = false;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FOnSubmit, const FSubmitResult& /*Result*/)
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnStateChanged, const ESubmitToolAppState /*InFrom*/, const ESubmitToolAppState /*InTo*/)

class FModelInterface
{
public:
	FModelInterface(FSubmitToolParameters&& InParameters, const TSharedPtr<ISTSourceControlService>& InSourceControlService);
	~FModelInterface();
	void Dispose() const;
	void WaitForSCCDrain() const;
	void ParseTasksConfig(const TMap<FString, FString>& InTasksConfig, TSharedRef<FTasksService> InOutTaskService);

	void SetMainTab(TSharedPtr<SDockTab> InMainTab)									{ MainTab = InMainTab; }
	TWeakPtr<SDockTab> GetMainTab() const											{ return MainTab; }
	void SetDescriptionBox(const TWeakPtr<SWidget> InDescriptionBox)				{ DescriptionBox = InDescriptionBox; }

	void ApplyTag(const FString& tagID) const										{ TagService->ApplyTag(tagID);}
	void ApplyTag(const FTag& tag) const											{ TagService->ApplyTag(const_cast<FTag&>(tag)); ValidationService->InvalidateForChanges(ETaskArea::Changelist); }
	void RemoveTag(const FString& tagID) const										{ TagService->RemoveTag(tagID); }
	void RemoveTag(const FTag& tag) const											{ TagService->RemoveTag(const_cast<FTag&>(tag)); ValidationService->InvalidateForChanges(ETaskArea::Changelist); }
	void SetTagValues(const FString& tagID, const FString& values) const			{ TagService->SetTagValues(tagID, values); }
	void SetTagValues(const FTag& tag, const FString& values) const					{ TagService->SetTagValues(const_cast<FTag&>(tag), values); ValidationService->InvalidateForChanges(ETaskArea::Changelist); }
	void SetTagValues(const FTag& tag, const TArray<FString>& values) const			{ TagService->SetTagValues(const_cast<FTag&>(tag), values); ValidationService->InvalidateForChanges(ETaskArea::Changelist); }
	void UpdateTagsInCL() const														{ TagService->UpdateTagsInCL(); ValidationService->InvalidateForChanges(ETaskArea::Changelist); }
	const FTag* GetTag(const FString& tagID) const									{ return TagService->GetTag(tagID); };
	const TArray<const FTag*>& GetTagsArray() const									{ return TagService->GetTagsArray(); }
	void RegisterTagUpdatedCallback(const FTagUpdated::FDelegate Callback)			{ TagService->OnTagUpdated.Add(Callback); }

	void SetCLDescription(const FText& newDescription, bool DoNotInvalidate = false);
	void GenerateCLDescription();
	void SendDescriptionToP4() const;
	void UpdateCLFromP4Async() const;
	const FString& GetCLDescription() const											{ return ChangelistService->GetCLDescription(); }
	const FString GetCLID() const													{ return ChangelistService->GetCLID(); }
	const FString GetUserFacingId() const											{ return ChangelistService->GetUserFacingId(); }
	FText GetUserFacingIdLabel() const												{ return ChangelistService->GetUserFacingIdLabel(); }
	EShelfProvisionState GetShelfProvisionState() const								{ return ChangelistService->GetShelfProvisionState(); }
	FText GetShelfProvisionDetail() const											{ return ChangelistService->GetShelfProvisionDetail(); }

	FOnCLDescriptionUpdated& GetCLDescriptionUpdatedDelegate()						{ return ChangelistService->OnCLDescriptionUpdated; }
	
	const TArray<FSCFileRef>& GetFilesInCL() const									{ return ChangelistService->GetFilesInCL(); }
	bool HasShelvedFiles() const													{ return ChangelistService->HasShelvedFiles(); }

	bool IsP4OperationRunning() const												{ return ChangelistService->HasP4OperationsRunning(); }
	bool CanCancelP4Operations() const												{ return SourceControlService->CanCancel(); }
	bool IsBlockingOperationRunning() const											{ return SwarmService->IsRequestRunning() || JiraService->IsBlockingRequestRunning() || P4LockdownService->IsBlockingOperationRunning(); }
	void CancelP4Operations(FName OperationName = FName()) const					{ ChangelistService->CancelP4Operations(); SwarmService->CancelOperations(); }
	/// Validates with every validator, or with InValidatorIds and the validators they depend on.
	void ValidateChangelist(const TArray<FName>& InValidatorIds = {}) const;
	void ValidateSingle(const FName& ValidatorId, bool bForce = true) const;
	void ValidateByArea(const ETaskArea InValidateArea) const;
	void ToggleValidator(const FName& ValidatorId);
	void ValidateCLDescription() const												{ ValidationService->StopTasksByArea(ETaskArea::Changelist); ValidationService->QueueByArea(ETaskArea::Changelist); }
	bool IsCLValid() const															{ return ValidationService->GetIsRunSuccessful(); }
	// Integration requests are allowed to proceed without waiting on still-running optional validators (e.g. preflight). Submit must NOT use this - use IsCLValid().
	bool IsCLValidForIntegration() const											{ return ValidationService->GetIsRunSuccessful(false); }
	bool CanLaunchPreflight() const;
	void EvaluateDisabledValidatorsTag();
	/// InRecordedFailures are validators the failed-validations window recorded regardless of bRegisterFailureInCLDescription.
	void EvaluateFailedValidatorsTag(const TSet<FName>& InRecordedFailures = TSet<FName>());
	/// Appends each tag the description does not already contain as a whole word; a submit that fails removes the ones it added.
	void ApplyResolutionTags(const TArray<FString>& InTags);
	/// Index of InTag in InDescription where it stands as a whole word (case-insensitive), or INDEX_NONE.
	static int32 FindWholeTag(const FString& InDescription, const FString& InTag);
	void ReevaluateSubmitToolTag();
	void UpdateSubmitToolTag(bool InbAdd);
	bool HasSubmitToolTag() const;
	/** Queued validators do not count; see IsValidationRunningOrQueued(). */
	bool IsValidationRunning() const												{ return ValidationService->GetIsAnyTaskRunning(); }
	bool IsValidationRunningOrQueued() const										{ return ValidationService->GetIsAnyTaskRunningOrQueued(); }
	const TArray<TWeakPtr<const FValidatorBase>>& GetValidators() const				{ return ValidationService->GetTasks(); }
	const TArray<TWeakPtr<const FValidatorBase>>& GetPreSubmitOperations() const	{ return PresubmitOperationsService->GetTasks(); }
	void CancelValidations(const FName& InValidatorId = FName(), bool InbAsFailed = false) const { ValidationService->StopTasks(InValidatorId, InbAsFailed); }
	void CheckForFileEdits() const													{ ValidationService->CheckForLocalFileEdit(); }

	bool IsDescriptionGenerationRunning() const										{ return DescGenProcess != nullptr && DescGenProcess->IsRunning(); }

	FDelegateHandle AddSingleValidatorFinishedCallback
		(const FOnSingleTaskFinished::FDelegate& Callback) const					{ return ValidationService->OnSingleTaskFinished.Add(Callback); }

	void RemoveSingleValidatorFinishedCallback(const FDelegateHandle& Handle) const { ValidationService->OnSingleTaskFinished.Remove(Handle); }

	FDelegateHandle AddValidatorLinkCallback
		(const FOnValidatorLinkAdded::FDelegate& Callback) const					{ return ValidationService->OnTaskLinkAdded.Add(Callback); }

	void RemoveValidatorLinkCallback(const FDelegateHandle& Handle) const		{ ValidationService->OnTaskLinkAdded.Remove(Handle); }

	FDelegateHandle AddValidationFinishedCallback
		(const FOnTaskFinished::FDelegate& Callback) const							{ return ValidationService->OnTasksQueueFinished.Add(Callback); }

	void RemoveValidationFinishedCallback(const FDelegateHandle& Handle) const		{ ValidationService->OnTasksQueueFinished.Remove(Handle); }
	
	FDelegateHandle AddValidationUpdatedCallback
		(const FOnTaskRunStateChanged::FDelegate& Callback) const					{ return ValidationService->OnTasksRunResultUpdated.Add(Callback); }
	void RemoveValidationUpdatedCallback(const FDelegateHandle& Handle) const		{ ValidationService->OnTasksRunResultUpdated.Remove(Handle); }

	void GetUsers(const FOnUsersGet::FDelegate& Callback) const						{ return SourceControlService->GetUsers(Callback); }
	const TArray<TSharedPtr<FUserData>>& GetRecentUsers() const						{ return SourceControlService->GetRecentUsers(); }
	void AddRecentUser(TSharedPtr<FUserData>& User)									{ SourceControlService->AddRecentUser(User); }
	void FindUserByLogin(const FString& InLogin, TFunction<void(TSharedPtr<FUserData>)> InOnComplete) const { SourceControlService->FindUserByLogin(InLogin, MoveTemp(InOnComplete)); }

	void GetGroups(const FOnGroupsGet::FDelegate& Callback) const					{ return SourceControlService->GetGroups(Callback); }
	const TArray<TSharedPtr<FString>>& GetRecentGroups() const						{ return SourceControlService->GetRecentGroups(); }
	void AddRecentGroup(TSharedPtr<FString>& Group)									{ SourceControlService->AddRecentGroup(Group); }
	FString GetUsername() const														{ return CredentialsService->GetUsername(); }
	const FString GetRootStreamName() const											{ return SourceControlService->GetRootStreamName(); }
	const FString GetCurrentStream() const											{ return SourceControlService->GetCurrentStreamName(); }

	void SetLogin(const FString& InUsername, const FString& InPassword)				{ CredentialsService->SetLogin(InUsername, InPassword); }

	static bool GetInputEnabled();
	static void SetErrorState()														{ ChangeState(ESubmitToolAppState::Errored);}
	static const ESubmitToolAppState GetState()										{ return SubmitToolState; }
	// The app state is process-wide and outlives a model; this puts it back to Initializing for the next one.
	static void ResetState()														{ ChangeState(ESubmitToolAppState::Initializing, true); }


	void RequestPreflight(bool bForceStart = false);
	bool IsPreflightRequestInProgress() const										{ return PreflightService->IsRequestInProgress(); }
	bool IsShelfReady() const														{ return ChangelistService->IsShelfReady(); }
	bool IsPreflightQueued() const													{ return bPreflightQueued; }
	void RefreshPreflightInformation() const										{ PreflightService->FetchPreflightInfo(); UE_LOGF(LogSubmitTool, Log, "Requesting preflight information..."); }
	const TUniquePtr<FPreflightList>& GetPreflightData()							{ return PreflightService->GetPreflightData(); }


	void ShowSwarmReview();
	void RequestSwarmReview(const TArray<FString>& InReviewers);
	/// Why the last RequestSwarmReview made no review; empty while it is in progress or once it made one.
	const FString& GetSwarmReviewRequestError() const { return SwarmReviewRequestError; }
	/// True from a RequestSwarmReview that shelves or creates a review until that work ends.
	bool IsSwarmReviewRequestInFlight() const { return bSwarmReviewRequestInFlight; }
	/// The URL Swarm returned for the review the last RequestSwarmReview created; empty until it creates one.
	const FString& GetCreatedSwarmReviewUrl() const { return CreatedSwarmReviewUrl; }
	void UpdateSwarmReviewDescription();
	FDelegateHandle AddPreflightUpdateCallback
	(const FOnPreflightDataUpdated::FDelegate& Callback) const						{ return PreflightService->OnPreflightDataUpdated.Add(Callback); }

	void RemovePreflightUpdateCallback(const FDelegateHandle& Handle) const			{ PreflightService->OnPreflightDataUpdated.Remove(Handle); }

	void StartSubmitProcess(bool bSkipShelfDialog = false);
	/// Whether the shelved files differ from the open ones by depot path or action. Both lists are sorted by depot path.
	static bool DoesShelfFileListDiffer(const TArray<FSCFileRef>& InShelvedFiles, const TArray<FSCFileRef>& InLocalFiles);

	TSharedRef<FSubmitToolServiceProvider> GetServiceProvider() const { return ServiceProvider.ToSharedRef(); }

	TWeakPtr<FTasksService> GetValidationService() const { return ValidationService; }
	TWeakPtr<FTasksService> GetPreSubmitOperationsService() const { return PresubmitOperationsService; }
	TWeakPtr<FJiraService> GetJiraService() const { return JiraService; }
	TWeakPtr<IReviewService> GetSwarmService() const { return SwarmService; }
	TWeakPtr<FPreflightService> GetPreflightService() const { return PreflightService; }

	FSubmitToolLockdownData LockdownStatus;
	TSet<FString> FixedLockdownIds;
	TMap<FName, TSet<FString>> DynamicValidatorLockdownIds;
	void DynamicValidatorLockdownRefreshed(const FValidatorBase& InValidator);
	void ReevaluateControlledLockdown();
	bool EvaluateControlledLockdownAllowed();

	const FSubmitToolParameters& GetParameters() const { return Parameters; }

	// Decided once, from the source control service the app selected for the -root-dir workspace.
	bool IsLoreMode() const { return bIsLoreMode; }
	// Lore only: the revision the last submit committed, set even when its push failed. Empty otherwise.
	FString GetLoreCommittedRevision() const;
	// The revision the last Lore submit committed but did not push; empty otherwise.
	FString GetLoreUnpushedRevision() const;
	// True while a Lore commit and push (or its change request step) has not completed.
	bool IsLoreSubmitInFlight() const;
	// Lore: a status refresh runs; a submit started now would be refused.
	bool IsLoreRefreshInFlight() const;
	// Lore only: keeps the commit message in a draft between runs and puts back the last session's one
	// when the description is still empty and the workspace is on the revision it was written on. Waits
	// for the first status when called before it.
	void RestoreLoreDraftDescription();
	// Lore only: whether the next submit creates or updates the change request after its push, and
	// where that came from. Read once when a submit starts.
	const FLoreReviewChoice& GetLoreReviewChoice() const { return LoreReviewChoice; }
	// The Lore GUI checkbox: applies to the next submit and is remembered in the user prefs.
	void SetLoreCreateReview(bool bInCreateReview);
	// Lore only: what the next submit does (commit, push, change request). Remembered in the user prefs.
	ELoreSubmitMode GetLoreSubmitMode() const;
	void SetLoreSubmitMode(ELoreSubmitMode InMode);
	bool GetLorePushOnSubmit() const { return bLorePushOnSubmit; }
	// Lore only: the next submit commits nothing and pushes local revisions (-revision, or the GUI Push).
	bool IsLorePushOnly() const;
	// Lore GUI only: no pending files and unpushed local revisions, which StartLorePush pushes.
	bool IsLorePushWithoutChanges() const;
	// Lore only: nothing to commit or push, so the next submit only creates or updates the change request
	// ([SubmitTool.Lore] bReviewOnlyWithoutChanges); the revisions since last-validated-revision are validated first.
	bool IsLoreReviewOnly() const;
	// IsLoreReviewOnly with the branch head already validated: only the description is validated, then StartSubmitProcess
	// creates or updates the change request.
	bool IsLoreReviewWithoutValidation() const;
	// Lore only: no pending files and nothing to push, so commit and push have nothing to act on.
	bool IsLoreNothingToCommitOrPush() const;
	// The change request choice the next submit uses: GetLoreReviewChoice, except that in the GUI a
	// change request only submit always makes the change request, since that is all it does.
	bool GetLoreCreateReviewForSubmit() const;
	// Off when the next submit validates no revision.
	bool CanAutoSubmit() const;
	// Pushes the branch's unpushed local revisions without validating or committing (the GUI Push).
	void StartLorePush();
	// Why the last Lore submit was refused before it started; empty when it was not.
	const FString& GetLastLoreSubmitRefusal() const { return LastLoreSubmitRefusal; }
	// Lore only: the official branch of the last applied changelist query; Source None otherwise.
	FLoreOfficialBranch GetLoreOfficialBranch() const;
	// Lore only: waits up to InTimeoutSeconds for the first official branch resolution and returns it;
	// Source None when there is none (P4, a failed start, a timeout).
	FLoreOfficialBranch WaitForLoreOfficialBranch(double InTimeoutSeconds) const;
	// $(StreamRoot): on Lore the depot root files are reported under, without trailing "/"; the
	// current stream otherwise, and on Lore when no depot root is known.
	FString GetStreamRoot() const;

	const FString& GetTitleMessage() const;
	bool IsIntegrationRequired() const { return LockdownStatus.LockdownType == ELockdownType::Hardcore; };
	bool IsSubmissionBlocked() const { return bIsControlledLock; }
	void RequestIntegration();
	const TMap<FString, TSharedPtr<FIntegrationOptionBase>>& GetIntegrationOptions() { return IntegrationService->GetIntegrationOptions(); }
	bool ValidateIntegrationOptions(bool bSilent) const	
	{
		if (IntegrationService->ValidateIntegrationOptions(bSilent))
		{
			if (!HasSubmitToolTag())
			{
				ValidateCLDescription();
			}

			return true;
		}
		return false;
	}


	static FOnStateChanged OnStateChanged;
	FOnSubmit SubmitFinishedCallback;
	FPreSubmitCallBack PrepareSubmitCallBack;
	FFilesRefresh FileRefreshedCallback;
	bool bSubmitOnSuccessfulValidation = false;

	const TUniquePtr<FSwarmReview>& GetSwarmReview() const		{ return SwarmService->GetReview(); }
	const void RefreshSwarmReview()								{ return SwarmService->FetchReview(OnGetReviewComplete::CreateRaw(this, &FModelInterface::OnGetUsersFromSwarmCompleted)); }

	bool GetSwarmReviewUrl(FString& OutUrl) const	{ return SwarmService->GetCurrentReviewUrl(OutUrl); }
	const TArray<FString> GetSwarmTagUsers() const	{ return SwarmService->GetUsersInSwarmTag(); }

	// AUTO-UPDATE
	bool IsAutoUpdateOn() const { return Parameters.AutoUpdateParameters.bIsAutoUpdateOn; }
	bool CheckForNewVersion() { return UpdateService->CheckForNewVersion(); }
	FString GetDeployId() const { return UpdateService->GetDeployId(); }
	FString GetLocalVersion() const { return UpdateService->GetLocalVersion(); }
	FString GetLatestVersion() const { return UpdateService->GetLatestVersion(); }
	void InstallLatestVersion() { UpdateService->InstallLatestVersion(); }
	void CancelInstallLatestVersion() { UpdateService->Cancel(); }
	const FString GetDownloadMessage() { return UpdateService->GetDownloadMessage(); }
	FString GetPreviousUpdateError() const { return UpdateService->GetPreviousUpdateError(); }

	const bool IsSwarmServiceValid() { return SwarmService.IsValid(); }
	const bool HasSwarmReview()
	{
		if (SwarmService.IsValid())
		{
			const TUniquePtr<FSwarmReview>& Review = SwarmService->GetReview();
			if(Review.IsValid())
			{
				return Review->Id != 0;
			}
		}
		return false;
	}

	// True while we're still waiting on Swarm to tell us whether this changelist has a review. Callers must not offer to create one until this is false.
	bool IsSwarmReviewPending() const { return SwarmService.IsValid() && !SwarmService->IsReviewStateKnown(); }

private:
	const FSubmitToolParameters Parameters;
	const bool bIsLoreMode;
	FLoreReviewChoice LoreReviewChoice;
	bool bLorePushOnSubmit = true;
	// Set by RestoreLoreDraftDescription until a status lets the draft be checked against the revision.
	bool bLoreDraftRestoreRequested = false;
	FString LastLoreSubmitRefusal;
	// Lore: runs the submit gate; false, after logging and a dialog, when it refuses.
	bool CheckLoreSubmitAllowed();
	void ApplyLoreDraftDescription();
	FTSTicker::FDelegateHandle TickHandle;
	FTSTicker::FDelegateHandle ValidateTickHandle;
	// Builds the changelist service for the provider this workspace is on. Cannot be constructed
	// outside this class and passed in the way the source control service is: it binds CLReadyCallback
	// and CLRefreshCallback, which are members this constructor creates.
	TSharedRef<IChangelistService> CreateChangelistService();
	TSharedRef<IReviewService> CreateReviewService();
	void OnChangelistRefresh(ETaskArea InChangeType);
	void PreValidate(const TArray<const TWeakPtr<const FValidatorBase>>& InValidators) const;
	void RefreshStateBasedOnFiles();
	void OnChangelistReady(bool bIsValid);
	void Submit();
	void OnPresubmitOperationsComplete(bool bInSuccess);
	void OnSubmitOperationComplete(const FSCCommand& InCmd);
	void RestoreShelfAfterFailedSubmit(TFunction<void(bool bRestored)> OnComplete = nullptr);
	void OnGetUsersFromSwarmCompleted(const TUniquePtr<FSwarmReview>& InReview, const FString& InErrorMessage);
	/// InMessage is the review's URL on success and the error, when there is one, on failure.
	void OnSwarmCreateCompleted(bool InResult, const FString& InMessage);
	FString SwarmReviewRequestError;
	bool bSwarmReviewRequestInFlight = false;
	FString CreatedSwarmReviewUrl;
	bool RemoveTagFromDescription(const FString& InTag, FString& InOutCLDescription) const;

	FOnChangeListReadyDelegate CLReadyCallback;
	FOnChangelistRefreshDelegate CLRefreshCallback;
	FDelegateHandle OnValidationStateUpdatedHandle;
	FDelegateHandle OnValidationFinishedHandle;
	FDelegateHandle OnPresubmitFinishedHandle;
	FDelegateHandle OnSingleValidationFinishedHandle;
	FDelegateHandle OnAppStateChangedHandle;
	TUniquePtr<FProcessWrapper> DescGenProcess;
	FString GeneratedDescription;

	TSharedPtr<ISTSourceControlService> SourceControlService;
	TSharedPtr<IChangelistService> ChangelistService;
	TSharedPtr<ILockdownService> P4LockdownService;
	TSharedPtr<ITagService> TagService;
	TSharedPtr<FTasksService> ValidationService;
	TSharedPtr<FJiraService> JiraService;
	TSharedPtr<FPreflightService> PreflightService;
	TWeakPtr<SDockTab> MainTab;
	TWeakPtr<SWidget> DescriptionBox;
	TSharedPtr<FTasksService> PresubmitOperationsService;
	TSharedPtr<FIntegrationService> IntegrationService;
	TSharedPtr<IReviewService> SwarmService;
	TSharedPtr<ICredentialsService> CredentialsService;
	TSharedPtr<FUpdateService> UpdateService;
	TSharedPtr<FSubmitToolServiceProvider> ServiceProvider;
	bool bPreflightQueued = false;
	bool bIsControlledLock = false;
	bool bShelfDeletedForSubmit = false;

	// Resolution tags the current submit attempt added to the description.
	TArray<FString> TagsAddedForSubmit;
	// True while StartSubmitProcess runs, which spans its modal prompts.
	bool bStartingSubmit = false;
	void OnAppStateChanged(const ESubmitToolAppState InFrom, const ESubmitToolAppState InTo);
	void RemoveTagsAddedForSubmit();
	mutable FString TitleMessage;
	bool Tick(float InDeltaTime);

	static ESubmitToolAppState SubmitToolState;

	static void ChangeState(ESubmitToolAppState newState, bool bForce = false);
};
