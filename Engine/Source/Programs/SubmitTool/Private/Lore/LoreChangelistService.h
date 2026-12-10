// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Logic/Services/Interfaces/IChangelistService.h"
#include "Lore/LoreOfficialBranch.h"
#include "Parameters/SubmitToolParameters.h"
#include "Tasks/Task.h"

class FLoreEventView;
class FSubmitToolServiceProvider;

// Where the local branch stands against the remote, from one status query.
struct FLoreBranchSync
{
	// Heads of the local and of the remote branch. RemoteHeadRevision is empty unless the remote answered
	// and holds the branch.
	FString LocalHeadRevision;
	FString RemoteHeadRevision;
	// The revision this instance sits on. Instances sharing a store share LocalHeadRevision, so another
	// instance's commit leaves this one behind it.
	FString CurrentRevision;
	// The remote was reachable and the identity authorized, which is what makes its answer count.
	bool bRemoteAnswered = false;
	bool bRemoteBranchExists = false;
	bool bLocalAhead = false;
	bool bRemoteAhead = false;
};

// What a change request only submit ([SubmitTool.Lore] bReviewOnlyWithoutChanges) validates.
struct FLoreReviewRange
{
	// The branch's last-validated-revision and branch-point metadata; empty when unset or unreadable.
	FString LastValidatedRevision;
	FString BranchPoint;
	// Reading last-validated-revision failed, so an empty LastValidatedRevision may hide a recorded one.
	bool bLastValidatedReadFailed = false;
	// The workspace has no pending files, nothing to push, and sits at the head the remote holds.
	bool bActive = false;
	// The revisions after BaseRevision up to HeadRevision; the same hash when the head is already validated.
	FString BaseRevision;
	FString HeadRevision;
	// The metadata key BaseRevision came from.
	FString BaseSource;
	// Workspace-relative paths of the files the range changes, scanned again before the change request.
	TArray<FString> Paths;
	// Why bActive is false although the mode is on; empty when that is just pending files or unpushed revisions.
	FString Unavailable;
	TArray<FString> Warnings;

	bool IsHeadValidated() const { return bActive && !HeadRevision.IsEmpty() && BaseRevision.Equals(HeadRevision, ESearchCase::IgnoreCase); }
};

// Result of one LoreCore query, built on a worker thread and applied on the game thread.
struct FLoreWorkingState
{
	bool bIsValid = false;
	FString BranchName;
	// Hash of the revision the local changes sit on, or of the revision validated with -cl.
	FString BaseRevision;
	// First parent of the revision validated with -cl; empty for the working changes.
	FString ParentRevision;
	TArray<FSCFileRef> Files;
	// Status files past [SubmitTool.Lore] MaxPendingFiles: counted, not kept.
	int32 SkippedFiles = 0;
	// Commit message of the revision validated with -cl; empty for the working changes.
	FString Description;
	TArray<FString> Errors;

	// Where the branch stands against the remote.
	FLoreBranchSync Sync;

	// The official branch resolved before the query; its depot root built the files' depot paths.
	FLoreOfficialBranch Official;

	// Read for the working changes only; when active, Files are the range's files.
	FLoreReviewRange Review;
};

// Everything GetSubmitRefusalReason looks at, so the decision can be evaluated without a workspace.
struct FLoreSubmitGate
{
	FString RequestedRevision;
	bool bStateKnown = false;
	int32 NumFiles = 0;
	FString BranchName;
	bool bStatusInFlight = false;
	bool bSubmitInFlight = false;
	// False for a commit that stays local, which the branch's unpushed or remote state does not gate.
	bool bPush = true;
	// Nothing is committed: the submit pushes revisions that already exist locally.
	bool bPushOnly = false;
	// Nothing is committed or pushed: the submit creates or updates the change request of the pushed head.
	bool bReviewOnly = false;
	// The revision validated with -revision; a push-only submit must find it at the branch's local head.
	FString ValidatedRevision;
	// The change request takes its title and body from the description.
	bool bCreateReview = false;
	// The commit message: the description without the submit-time addendum.
	FString Description;
	FLoreBranchSync Sync;
	// The official branch resolved with the pending changes: the current branch's metadata and the depot root.
	FLoreOfficialBranch Official;
};

// One node a committed revision changes, as its delta reports it, mapped like a status file.
struct FLoreCommittedEntry
{
	// Local path (root-joined), and the local path a move came from.
	FString Path;
	FString MovedFrom;
	ESCFileState State = ESCFileState::Unknown;
	// False for directories and links, which the validated set never holds.
	bool bIsFile = true;
};

// How a finished commit and push ends the submit.
enum class ELoreSubmitStage : uint8
{
	NothingCommitted,
	CommittedNotPushed,
	Pushed,
};

// The step a commit and push stopped at; None when it did all it was asked.
enum class ELoreSubmitFailure : uint8
{
	None,
	PreCommitCheck,
	Commit,
	Push,
};

// Outcome of the commit and push of the working changes.
struct FLoreSubmitResult
{
	bool bCommitted = false;
	bool bPushed = false;
	// Hash and sequence number of the new revision; set as soon as the commit exists, even when the push failed.
	// For a push-only submit, the local head that was pushed.
	FString Revision;
	uint64 RevisionNumber = 0;
	ELoreSubmitFailure Failure = ELoreSubmitFailure::None;
	TArray<FString> Errors;
	// Reported, never blocking: the committed revision differs from the validated files, the branch
	// metadata could not be written.
	TArray<FString> Warnings;
	// The revision written to the branch's last-validated-revision metadata; empty when none was.
	FString RecordedValidatedRevision;
	// The revision the commit was made on; empty without a commit.
	FString ParentRevision;
	// The committed revision was compared with the validated files, and they match.
	bool bCommitMatchesValidated = false;
	// A revision was committed, but its content or parent is not what was validated.
	bool bNotAsValidated = false;
	// The revision was to be recorded, but its content or parent is not what was validated.
	bool bRecordRefused = false;
	// The commit was not recorded: the metadata read at submit does not make it extend the validated chain.
	bool bNotOnValidatedChain = false;
};

// What a commit asks of CommitAndPush beyond the files and message.
struct FLoreCommitOptions
{
	bool bPush = true;
	// False pushes the branch without committing; ExpectedHead must then still be its local head. With
	// bPush false too, only checks that ExpectedHead is still the head, on the remote too, with nothing pending.
	bool bCommit = true;
	FString ExpectedHead;
	// Check-only: workspace-relative paths scanned for local changes, as validators read them from disk.
	TArray<FString> ScanPaths;
};

// The LoreCore operations FLoreChangelistService runs on its worker tasks; the LoreCore backend binds
// them to the static helpers of the same name. Tests replace them to drive the service without a workspace.
struct FLoreChangelistBackend
{
	TFunction<FLoreOfficialBranch(const FString& InRootDir, const FLoreParameters& InParameters, const FLoreOfficialBranch* InCached)> ResolveOfficialBranch;
	TFunction<FLoreWorkingState(const FString& InRootDir, const FLoreParameters& InParameters)> QueryWorkingState;
	TFunction<FLoreWorkingState(const FString& InRootDir, const FString& InRevision, const FLoreParameters& InParameters)> QueryRevisionState;
	TFunction<FLoreSubmitResult(const FString& InRootDir, const FString& InBranchName, const FLoreParameters& InParameters, const TArray<FSCFileRef>& InExpectedFiles, const FString& InMessage, const FLoreCommitOptions& InOptions)> CommitAndPush;
	// Optional: unbound, no range is read and nothing is recorded.
	TFunction<void(const FString& InRootDir, const FLoreParameters& InParameters, bool bInValidatingRevision, FLoreWorkingState& InOutState)> QueryReviewRange;
	// The error text, or empty when InRevision was written to InBranchName's last-validated-revision.
	TFunction<FString(const FString& InRootDir, const FString& InBranchName, const FString& InRevision)> RecordValidatedRevision;
	// Optional: InBranchName's last-validated-revision and branch-point into OutRange, read failures as warnings.
	// Unbound, a commit judges the chain on the metadata of the last status.
	TFunction<void(const FString& InRootDir, const FString& InBranchName, FLoreReviewRange& OutRange)> ReadValidatedAnchor;
};

// The changelist of a Lore workspace. Without -cl: every local pending change (added, modified,
// deleted) on the current branch, as LoreCore status reports it, described by -description-file.
// With -cl <revision>: the files and message of that existing revision; a submit only pushes it. There is no
// shelf and no Perforce changelist: shelf queries answer "up to date", shelf writes complete as failed.
class FLoreChangelistService final : public IChangelistService
{
public:
	// InRootDir is the Lore workspace root (-root-dir), the same value the Lore source control service uses.
	FLoreChangelistService(
		const FSubmitToolParameters& InParameters,
		const FString& InRootDir,
		const TSharedPtr<FSubmitToolServiceProvider> InServiceProvider,
		const FOnChangeListReadyDelegate& InCLReadyCallback,
		const FOnChangelistRefreshDelegate& InCLRefreshCallback);
	virtual ~FLoreChangelistService() override;

	// The -cl revision when validating an existing commit, empty for the working changes.
	virtual const FString GetCLID() const override { return RequestedRevision; }
	virtual const FString GetUserFacingId() const override;
	virtual FText GetUserFacingIdLabel() const override;
	virtual int64 GetUpstreamBaseChangelist() const override { return 0; }
	virtual FString BuildIncrementalCacheKey() const override;

	virtual const FString& GetCLDescription() override { return CLDescription; }
	virtual bool SetCLDescription(const FString& NewDescription, bool bNotifyEvent = false) override;
	virtual const TArray<FSCFileRef>& GetFilesInCL() const override { return State.Files; }
	virtual const TArray<FSCFileRef>& GetShelvedFilesInCL() const override { return NoFiles; }
	virtual bool HasShelvedFiles() const override { return false; }
	virtual bool HasP4OperationsRunning() const override;
	virtual bool IsChangelistReady() const override { return bHasState; }
	virtual bool IsShelfReady() const override { return true; }
	virtual bool IsShelfComplete() const override { return true; }
	virtual const TMap<FString, FString>& GetOpenFilesInChangelists() const override { return NoOpenFiles; }

	virtual void Init() override;
	virtual void Submit(const FString& InDescriptionAddendum = TEXT(""), TFunction<void(const FSCCommand&)> OnComplete = nullptr) override;
	virtual void CreateCLFromDefaultCL() override;
	virtual void FetchChangelistDataAsync() override;
	virtual void RevertUnchangedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) override;
	// Lore has no server-side description, so these keep the message in a per-workspace draft file instead,
	// once RestoreDraftDescription has turned drafts on.
	virtual void UpdateP4CLDescription() override { SaveDraftDescription(); }
	virtual void UpdateP4CLDescriptionSynchronously() override { SaveDraftDescription(); }
	virtual void DeleteShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) override;
	virtual void ReplaceShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) override;
	virtual void CreateShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) override;
	virtual void UpdateShelvedFiles(TArray<FString> InFiles, TFunction<void(const FSCCommand&)> OnComplete = nullptr) override;
	virtual void CheckShelfIsUpToDate(TFunction<void(bool, TArray<FString>)> OnComplete) override;
	virtual void EnsureShelfIsCurrent(TFunction<void(bool)> OnShelfReady = nullptr) override;
	virtual void RefreshShelvedDigests(TFunction<void(bool)> OnComplete) override;
	virtual void CancelP4Operations() override {}

	const FString& GetBranchName() const { return State.BranchName; }
	// The official branch of the last applied query; Source is None until one was applied.
	const FLoreOfficialBranch& GetOfficialBranch() const { return State.Official; }
	// The prefix the depot paths of the current files were built with; empty when they are local paths.
	FString GetDepotPathPrefix() const;
	// Waits up to InTimeoutSeconds for the first official branch resolution. False when none completed;
	// OutOfficial is then left as is.
	bool WaitForOfficialBranch(double InTimeoutSeconds, FLoreOfficialBranch& OutOfficial);
	const FString& GetBaseRevision() const { return State.BaseRevision; }
	// True when -cl named an existing revision: that revision is validated and never committed again.
	bool IsValidatingRevision() const { return !RequestedRevision.IsEmpty(); }
	// The revision created by the last Submit, set even when its push failed.
	const FString& GetCommittedRevision() const { return LastSubmit.Revision; }
	// The revision the last Submit committed but did not push; empty when it was pushed or not committed.
	FString GetUnpushedRevision() const { return GetUnpushedCommittedRevision(LastSubmit); }
	// True when the next Submit commits and pushes nothing and only creates or updates the change request
	// of the pushed head ([SubmitTool.Lore] bReviewOnlyWithoutChanges). The files are then the range's.
	bool IsReviewOnly() const;
	// IsReviewOnly with the head already the last validated revision, or a range that changes no file:
	// there is nothing to validate.
	bool IsReviewOnlyWithoutValidation() const { return IsReviewOnly() && (State.Review.IsHeadValidated() || State.Files.IsEmpty()); }
	const FLoreReviewRange& GetReviewRange() const { return State.Review; }
	// Whether the last Submit was a change request only one.
	bool GetLastSubmitReviewOnly() const { return bSubmitReviewOnly; }
	const FLoreSubmitResult& GetLastSubmitResult() const { return LastSubmit; }
	// The change request the last Submit created or updated, or that the branch it pushed already had;
	// empty when the submit failed, did not push, or the branch has none known.
	const FString& GetSubmitReviewUrl() const { return SubmitReviewUrl; }

	// Whether the next Submit creates or updates the change request after its push. Submit reads it once
	// when it starts, so a change during a running submit applies to the next one.
	void SetCreateReviewOnSubmit(bool bInCreateReview) { bCreateReviewOnSubmit = bInCreateReview; }
	bool GetCreateReviewOnSubmit() const { return bCreateReviewOnSubmit; }

	// Whether the next Submit pushes after its commit. Read once when a submit starts, like the change request choice.
	void SetPushOnSubmit(bool bInPush) { bPushOnSubmit = bInPush; }
	bool GetPushOnSubmit() const { return bPushOnSubmit; }
	// Whether a Submit with no pending files pushes the branch's unpushed local revisions (the GUI Push).
	void SetAllowPushWithoutChanges(bool bInAllow) { bAllowPushWithoutChanges = bInAllow; }
	// True when the next Submit commits nothing and pushes local revisions: with -revision, or with no
	// pending files once SetAllowPushWithoutChanges is on.
	bool IsPushOnly() const;
	// The remote head when the last Submit started (empty for a branch not on the remote), and whether
	// its push may have published revisions besides the one it committed or validated.
	const FString& GetLastSubmitRemoteHead() const { return LastSubmitRemoteHead; }
	bool GetLastSubmitPushesEarlierRevisions() const { return bLastSubmitPushesEarlier; }

	// Turns on the commit message draft of this workspace and returns the saved one when it was written on
	// the revision the workspace sits on now; empty otherwise, or when this run validates an existing
	// revision. Needs a status: before one, it returns empty and leaves the draft off and its file alone.
	// Called by the GUI only.
	FString RestoreDraftDescription();
	// The draft file of InRootDir's commit message, and the file holding the revision it was written on.
	static FString GetDraftDescriptionPath(const FString& InRootDir);
	static FString GetDraftRevisionPath(const FString& InRootDir);
	// No pending files, nothing to push, and a known status: only a change request is left to make.
	bool HasNothingToCommitOrPush() const;

	// Ends a submit once its commit and push have run: reports the outcome and, only after a push and
	// with bInCreateReview, asks the registered review service for the change request. A commit that was
	// not asked to push (bInPush false) ends the submit as a success. Called from Tick.
	void OnCommitAndPushFinished(FLoreSubmitResult&& InResult, bool bInCreateReview, bool bInPush = true, bool bInPushOnly = false);
	// "precommit_check_failed", "commit_failed" or "push_failed"; empty for None.
	static const TCHAR* GetFailureName(ELoreSubmitFailure InFailure);
	// Whether the branch has local revisions a push would publish: the remote answered, is not ahead, and
	// does not hold the local head (or not the branch at all).
	static bool HasLocalRevisionsToPush(const FLoreBranchSync& InSync);

	// With this set, a pushed submit completes at once and its change request runs afterwards as a
	// separate review phase (IsReviewPhaseInFlight), so a caller can give each its own deadline.
	// Without it, the submit completes once the change request call has answered.
	// The tag attributes (FLoreAttributeService) follow the same rule: with it set they are written after
	// the submit completed (IsAttributePhaseInFlight), after the change request when there is one.
	void SetCompleteSubmitAtPush(bool bInCompleteAtPush) { bCompleteSubmitAtPush = bInCompleteAtPush; }
	bool IsReviewPhaseInFlight() const { return bReviewPhaseInFlight; }
	bool IsAttributePhaseInFlight() const { return bAttributePhaseInFlight; }
	bool IsStatusInFlight() const { return (StatusTask.IsValid() && !StatusTask.IsCompleted()) || (ResolveTask.IsValid() && !ResolveTask.IsCompleted()); }

	// Applies a finished query on the game thread. Public so tests can feed a state without a workspace.
	void ApplyWorkingState(FLoreWorkingState&& InState);

	// Waits at most InTimeoutSeconds for InTask, logging what it waits for; false when it still runs.
	static bool WaitForTaskBounded(const UE::Tasks::FTask& InTask, double InTimeoutSeconds, const TCHAR* InWhat);
	// The text of the close dialog while Lore work runs; LoreCore operations cannot be cancelled.
	static FString GetCloseWaitText(bool bInSubmitInFlight);

	// Bounds of the shutdown wait for a running LoreCore read (status) and write (commit, push).
	static constexpr double ShutdownStatusWaitSeconds = 30.0;
	static constexpr double ShutdownWriteWaitSeconds = 300.0;

	// Why commit and push cannot run right now, or empty when they can.
	FString GetSubmitRefusalReason() const;
	// True while a commit and push runs on the worker or its review step has not completed.
	bool IsSubmitInFlight() const;

	// The decision of GetSubmitRefusalReason for a given state.
	static FString EvaluateSubmitRefusal(const FLoreSubmitGate& InGate, const FLoreParameters& InParameters);
	// How to publish a committed revision that was not pushed.
	static FString BuildPushHint(const FString& InRevision);
	// Why the branch cannot be pushed now, or empty when it can. A push publishes every local revision of
	// the branch the remote lacks, and a branch not on the remote yet is created by it. A remote that did
	// not answer, or that is ahead, is refused: the push would fail and leave the commit local.
	static FString EvaluateUnpushedRevisions(const FLoreBranchSync& InSync);
	// Why a commit must not run because this instance is not at the branch's local head (Lore refuses it),
	// or empty when it is or either revision is unknown.
	static FString EvaluateInstanceAtLocalHead(const FLoreBranchSync& InSync);
	// Why commit and push must not run because no depot root is known for the current branch, or empty
	// when they may: only with bRequireOfficialDepotRoot, an empty DepotPathPrefix and no root in InOfficial.
	static FString EvaluateOfficialDepotRoot(const FLoreParameters& InParameters, const FLoreOfficialBranch& InOfficial);
	// How the committed revision differs from the validated files, or empty when its delta holds exactly
	// them with the same states and move sources. Paths compare case-sensitively; any directory or link
	// node the delta changes is unexpected.
	static FString EvaluateCommittedDelta(const TArray<FSCFileRef>& InValidated, const TArray<FLoreCommittedEntry>& InCommitted);
	// Repository-relative folders holding InFiles (and their move sources), each once; files at the root
	// add none, since scanning the root walks the whole workspace.
	static TArray<FString> MakeScanFolders(const FString& InRootDir, const TArray<FSCFileRef>& InFiles);
	// Why the commit would leave out changes that sit next to the validated files, or empty when there
	// are none: InScanned is a scan of MakeScanFolders, so it also reports edits never marked dirty.
	static FString EvaluateUnmarkedChanges(const TArray<FSCFileRef>& InValidated, const TArray<FSCFileRef>& InScanned);
	// Why InDescription cannot be the commit message, or empty when it can: its first line is the
	// commit and change request title.
	static FString EvaluateCommitMessage(const FString& InDescription);
	static ELoreSubmitStage ClassifySubmitResult(const FLoreSubmitResult& InResult);
	// The revision committed locally that did not reach the remote, or empty when there is none.
	static FString GetUnpushedCommittedRevision(const FLoreSubmitResult& InResult);
	// Files in InStaged (an unscoped status) that are not in InValidated, by local path.
	static TArray<FString> FindFilesOutsideValidatedSet(const TArray<FSCFileRef>& InValidated, const TArray<FSCFileRef>& InStaged);
	// Why validating InRevision from the files on disk would not read that revision's content, or empty
	// when the workspace sits on exactly that revision with none of its files changed locally.
	static FString EvaluateRevisionWorkspaceMatch(const FString& InRevision, const FString& InWorkspaceRevision, const TArray<FSCFileRef>& InRevisionFiles, const TArray<FSCFileRef>& InPendingFiles);
	// Whether InOutState can keep one more file under InParameters.MaxPendingFiles; counts it as skipped when not.
	static bool HasRoomForFile(const FLoreParameters& InParameters, FLoreWorkingState& InOutState);
	// Fails InOutState when it skipped files, naming the count and whether the workspace root has an ignore file.
	static void ApplyPendingFileLimit(const FString& InRootDir, const FLoreParameters& InParameters, FLoreWorkingState& InOutState);

	// The LoreCore helpers below block the calling thread and may run on any thread. Each one runs one
	// or more LoreCore operations on the workspace, and two operations must not run on the same
	// workspace at once: this service starts at most one task (status or submit) at a time.

	// Runs a LoreCore status for InRootDir and maps it to SubmitTool files.
	static FLoreWorkingState QueryWorkingState(const FString& InRootDir, const FLoreParameters& InParameters);
	// Whether InRevision is InStartRevision or one of its ancestors on the same branch, in the local history.
	static bool IsInLocalBranchHistory(const FString& InRootDir, const FString& InStartRevision, const FString& InRevision);
	// IsInLocalBranchHistory over the revisions Lore has stored locally (bInOffline) or over the remote's history too.
	static bool WalkBranchHistory(const FString& InRootDir, const FString& InStartRevision, const FString& InRevision, bool bInOffline);
	// Staged and dirty files of the whole workspace (no StatusPaths, no scan).
	static FLoreWorkingState QueryUnscopedState(const FString& InRootDir, const FLoreParameters& InParameters);
	// Staged, dirty and changed-on-disk files among InRelativePaths (a scan limited to those paths).
	// Its status options come from MakeScannedPathsParameters.
	static FLoreWorkingState QueryScannedPaths(const FString& InRootDir, const FLoreParameters& InParameters, const TArray<FString>& InRelativePaths);
	// The nodes InRevision changes against its first parent; false with OutErrors when it cannot be read.
	static bool QueryCommittedEntries(const FString& InRootDir, const FString& InRevision, TArray<FLoreCommittedEntry>& OutEntries, TArray<FString>& OutErrors);
	// Reads the files (against its first parent) and the message of an existing revision.
	static FLoreWorkingState QueryRevisionState(const FString& InRootDir, const FString& InRevision, const FLoreParameters& InParameters);
	// Stages exactly InExpectedFiles, commits them with InMessage and pushes InBranchName. Refuses when
	// a fresh status no longer lists the same files or when the folders of those files hold other
	// changes. Compares the new revision's delta with InExpectedFiles and reports a difference as a
	// warning. Never undoes a commit. Without InOptions.bPush the commit stays local; without
	// InOptions.bCommit only the push runs.
	static FLoreSubmitResult CommitAndPush(const FString& InRootDir, const FString& InBranchName, const FLoreParameters& InParameters, const TArray<FSCFileRef>& InExpectedFiles, const FString& InMessage, const FLoreCommitOptions& InOptions);

	// Whether a status file entry with this lore_file_action_t belongs to the change: changed tracked files, and new files
	// once staged, or unstaged too with bInStageUntrackedFiles.
	static bool IsPendingFile(int32 InAction, bool bInDirty, bool bInStaged, bool bInStageUntrackedFiles);
	// Maps one status event onto InOutState: the branch and sync fields, and the files of each changed file entry (AddFiles).
	static void ApplyStatusEvent(FLoreEventView InEvent, const FString& InRootDir, const FLoreParameters& InParameters, FLoreWorkingState& InOutState);
	// Maps one revision info event onto InOutState (revision, changed file, commit message); the relative
	// path of each file added to InOutState.Files is appended to InOutRelativePaths.
	static void ApplyRevisionInfoEvent(FLoreEventView InEvent, const FString& InRootDir, const FLoreParameters& InParameters, FLoreWorkingState& InOutState, TArray<FString>& InOutRelativePaths);
	// Adds the files of one changed Lore node with this lore_file_action_t. Lore records a move as one node;
	// it is listed as an add of the new path (moved from the old one) and a delete of the old path, as
	// Perforce lists move/add and move/delete, so path-based validators see both. Returns the relative
	// paths added.
	// The paths CommitAndPush stages for InFiles: every file but the delete half of a move, whose old
	// path lore stage refuses ("Invalid path"); staging the new path keeps a staged move.
	static TArray<FString> MakeStagePaths(const TArray<FSCFileRef>& InFiles);
	static TArray<FString, TInlineAllocator<2>> AddFiles(const FString& InRootDir, const FLoreParameters& InParameters, const FString& InRelativePath, int32 InAction, const FString& InFromPath, TArray<FSCFileRef>& InOutFiles);

	// The backend of the services constructed from now on; null restores the LoreCore backend. A service
	// keeps the backend it was constructed with.
	static void SetBackendOverride(TSharedPtr<const FLoreChangelistBackend> InBackend);
	static TSharedRef<const FLoreChangelistBackend> MakeLoreCoreBackend();

	// Maps the -cl value to the revision to validate. Empty (or "default") means the working changes;
	// a number is a Lore revision number and a hash a revision hash, both passed to Lore as given.
	static FString ResolveRequestedRevision(const FString& InClValue);
	// The depot path SubmitTool reports for a repository-relative path: InDepotPathPrefix, one "/" and
	// the path with forward slashes, or InLocalPath when no prefix is configured.
	static FString MakeDepotPath(const FString& InDepotPathPrefix, const FString& InRelativePath, const FString& InLocalPath);
	// The value of $(LoreChangeArgs): PendingChangeArguments when InValidatedRevision is empty, else
	// RevisionChangeArguments with {Revision} replaced by it.
	static FString MakeChangeArguments(const FLoreParameters& InParameters, const FString& InValidatedRevision);
	// RangeChangeArguments with {BaseRevision} and {Revision} replaced.
	static FString MakeRangeChangeArguments(const FLoreParameters& InParameters, const FString& InBaseRevision, const FString& InHeadRevision);

	// Branch metadata keys: the one SubmitTool writes, and the one Lore sets when it creates a branch.
	static constexpr const TCHAR* LastValidatedRevisionKey = TEXT("last-validated-revision");
	static constexpr const TCHAR* BranchPointKey = TEXT("branch-point");
	// Decides the change request only range from a working state whose Review holds LastValidatedRevision and
	// BranchPoint as read. bInLastValidatedInHistory: that revision is an ancestor of the local head on the branch.
	static FLoreReviewRange EvaluateReviewRange(const FLoreParameters& InParameters, const FLoreWorkingState& InState, bool bInLastValidatedInHistory);
	// Whether a revision on top of InParent keeps every revision of the branch validated: InParent is the
	// last validated revision or, with none recorded, the branch point.
	static bool ExtendsValidatedChain(const FLoreReviewRange& InRange, const FString& InParent);
	// The LoreCore side of QueryReviewRange, RecordValidatedRevision and ReadValidatedAnchor; block, run on any thread.
	static void QueryReviewRange(const FString& InRootDir, const FLoreParameters& InParameters, bool bInValidatingRevision, FLoreWorkingState& InOutState);
	static FString RecordValidatedRevision(const FString& InRootDir, const FString& InBranchName, const FString& InRevision);
	static void ReadValidatedAnchor(const FString& InRootDir, const FString& InBranchName, FLoreReviewRange& OutRange);
	// Adds the files InHeadRevision changes against InBaseRevision; false, with InOutState invalid, when the diff fails.
	static bool QueryRangeFiles(const FString& InRootDir, const FLoreParameters& InParameters, const FString& InBaseRevision, const FString& InHeadRevision, FLoreWorkingState& InOutState, TArray<FString>& OutRelativePaths);
	// The status options of QueryScannedPaths: exactly InRelativePaths, scanned whatever bScanWorkingTree
	// and StatusPaths say, so edits that were never marked dirty are reported.
	static FLoreParameters MakeScannedPathsParameters(const FLoreParameters& InParameters, const TArray<FString>& InRelativePaths);
	// Same paths (case-sensitive) with the same states and move sources, in any order.
	static bool HasSameFiles(const TArray<FSCFileRef>& InA, const TArray<FSCFileRef>& InB);
	// Reads a -description-file: UTF-8 text with the title on the first line; line endings become "\n"
	// and trailing whitespace is dropped. StdInDescriptionPath reads standard input instead.
	static bool LoadDescriptionFile(const FString& InPath, FString& OutDescription, FString& OutError);
	static constexpr const TCHAR* StdInDescriptionPath = TEXT("-");
	// UTF-8 bytes to text, without a leading byte order mark.
	static FString DecodeDescriptionBytes(TConstArrayView<uint8> InBytes);

private:
	bool Tick(float InDeltaTime);
	void CompleteSubmit(bool bInSuccess, const FString& InErrorMessage);
	// Asks the review service for the change request of the submitted branch, then records the tag
	// attributes. With bInUpdateExisting an open change request takes the description too.
	void RequestReview(bool bInTagRevision, bool bInUpdateExisting, bool bInHeadValidated);
	// Ends a change request only submit once its head check has run.
	void OnReviewOnlyChecked();
	// Records the submitted tags as attributes on the last submit's revision (with bInRevision) and on
	// InChangeRequestId, then completes the submit as a success unless bInSubmitCompleted. Never fails it.
	// bInHeadValidated: the change request head is the validated revision, so it carries submittool.
	// bInMarkerOnly: the change request only loses submittool when the head is not validated.
	void CompleteWithTagAttributes(bool bInRevision, const FString& InChangeRequestId, bool bInSubmitCompleted, bool bInHeadValidated, bool bInMarkerOnly = false);
	// Writes the description to the draft file, or deletes the file when there is nothing left to keep.
	void SaveDraftDescription() const;
	static bool ReadDescriptionFromStdIn(FString& OutText, FString& OutError);
	void CompleteWithoutShelf(const TCHAR* InOperation, TFunction<void(const FSCCommand&)>& OnComplete) const;

	const FSubmitToolParameters& Parameters;
	const TWeakPtr<FSubmitToolServiceProvider> ServiceProvider;
	const FOnChangeListReadyDelegate& CLReadyCallback;
	const FOnChangelistRefreshDelegate& CLRefreshCallback;
	FTSTicker::FDelegateHandle TickHandle;

	// Captured by the worker tasks, so a backend change after construction does not reach a running task.
	const TSharedRef<const FLoreChangelistBackend> Backend;

	FString RootDir;
	FString RequestedRevision;
	// The last value written to $(LoreChangeArgs), so a status refresh that changes nothing writes nothing.
	TOptional<FString> PublishedChangeArguments;
	FString CLDescription;
	FString InitError;
	bool bDraftEnabled = false;
	// The message of the last commit, which the description still holds after it and must not come back as a draft.
	FString CommittedMessage;

	FLoreWorkingState State;
	bool bHasState = false;
	bool bReadyBroadcast = false;
	TOptional<bool> PendingReady;
	UE::Tasks::TTask<FLoreWorkingState> StatusTask;
	// Runs before each StatusTask, which waits for it; the pair counts as one LoreCore task at a time.
	UE::Tasks::TTask<FLoreOfficialBranch> ResolveTask;

	UE::Tasks::TTask<FLoreSubmitResult> SubmitTask;
	TFunction<void(const FSCCommand&)> PendingSubmitComplete;
	FLoreSubmitResult LastSubmit;
	// Branch the running or last submit commits and pushes; the change request compares this branch.
	FString SubmittedBranch;
	FString SubmitReviewUrl;
	bool bCreateReviewOnSubmit = false;
	// bCreateReviewOnSubmit as the running or last submit read it.
	bool bSubmitCreatesReview = false;
	bool bPushOnSubmit = true;
	bool bAllowPushWithoutChanges = false;
	// bPushOnSubmit, IsPushOnly and IsReviewOnly as the running or last submit read them.
	bool bSubmitPushes = true;
	bool bSubmitPushOnly = false;
	bool bSubmitReviewOnly = false;
	// Whether the change request head after the running or last submit is a validated revision; set by Submit.
	bool bSubmitHeadValidated = true;
	FString LastSubmitRemoteHead;
	bool bLastSubmitPushesEarlier = false;
	// A status refresh asked for while a submit ran; it runs when the submit completes.
	bool bRefreshAfterSubmit = false;
	bool bCompleteSubmitAtPush = false;
	bool bReviewPhaseInFlight = false;
	bool bAttributePhaseInFlight = false;
	// The description when the last commit and push finished: the source of its tag attributes.
	FString SubmittedDescription;
	// Guards the review-complete delegate against a service destroyed while the change request is created.
	TSharedRef<bool> AliveToken = MakeShared<bool>(true);

	const TArray<FSCFileRef> NoFiles;
	const TMap<FString, FString> NoOpenFiles;
};
