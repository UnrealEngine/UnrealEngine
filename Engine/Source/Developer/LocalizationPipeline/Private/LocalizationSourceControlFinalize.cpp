// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationSourceControlFinalize.h"

#include "Internationalization/Text.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "LocalizationProjectInfo.h"
#include "LocalizationSourceControlUtil.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "SourceControlOperations.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationSourceControl, Log, All);
namespace LocalizationSourceControlPrivate
{
	static constexpr int32 LocalizationLogIdentifier = 304;
}

namespace UE::Localization::Pipeline
{

namespace Private
{
	/** Runs an operation over a set of files in one go, logging and reporting failure rather than throwing. These
	 * sets run to thousands, and a round trip each would cost more than everything that produced them. */
	static bool RunOperation(
		ISourceControlProvider& Provider,
		const FSourceControlOperationRef& Operation,
		const TArray<FString>& Files)
	{
		if (Files.IsEmpty())
		{
			return true;
		}

		if (Provider.Execute(Operation, Files) == ECommandResult::Succeeded)
		{
			return true;
		}

		// The provider logs its own messages, but not why a command never ran: when a connection cannot be
		// established the Perforce provider discards that error, and all that reaches here is a bare failure. Hence
		// the connection state below - without it, "failed for 17 file(s)" is the entire record.
		const FSourceControlResultInfo& ResultInfo = Operation->GetResultInfo();
		const bool bProviderSaidNothing = ResultInfo.ErrorMessages.IsEmpty() && ResultInfo.InfoMessages.IsEmpty();

		UE_LOGFMT(LogLocalizationSourceControl, Error, "Revision control operation '{operation}' failed for {fileCount} file(s). Provider: {status}. Enabled: {enabled}. Available: {available}.{silent}",
			("operation", Operation->GetName().ToString()),
			("fileCount", Files.Num()),
			("status", Provider.GetStatusText().ToString().Replace(TEXT("\n"), TEXT(" "))),
			("enabled", Provider.IsEnabled()),
			("available", Provider.IsAvailable()),
			("silent", bProviderSaidNothing
				? TEXT(" The provider reported no error of its own, which usually means the command never reached the server.")
				: TEXT("")),
			("id", LocalizationSourceControlPrivate::LocalizationLogIdentifier)
		);

		// A few of them, not all: the point is to recognise what they have in common, and a run can hand
		// this thousands of paths.
		for (int32 FileIndex = 0; FileIndex < FMath::Min(Files.Num(), 5); ++FileIndex)
		{
			UE_LOGF(LogLocalizationSourceControl, Error, "  affected file: %ls", *Files[FileIndex]);
		}

		return false;
	}
}

EPortableObjectFinalizeAction DecideFinalizeAction(const EPortableObjectChange Change, const FPortableObjectFileState& State)
{
	// Someone else's change: the run neither reverts nor submits it, whatever this run wrote over it
	if ((State.bIsOpenForAdd || State.bIsOpenForEdit) && !State.bIsOpenedByRun)
	{
		return EPortableObjectFinalizeAction::LeaveAlone;
	}

	// Opened by this run on the way past, so not opened again: p4 has something to say about a file already open, and
	// the provider reports anything it says as a failure. One opened for add is kept whether or not it changed, as UAT
	// adds it too: it is not in the depot, so reverting it would leave it out of the check-in.
	if (State.bIsOpenForAdd)
	{
		return EPortableObjectFinalizeAction::AlreadyOpen;
	}

	if (State.bIsOpenForEdit)
	{
		// Only its header differs, so there is nothing worth a revision
		return Change == EPortableObjectChange::Unchanged ? EPortableObjectFinalizeAction::Revert : EPortableObjectFinalizeAction::AlreadyOpen;
	}

	if (!State.bExistsInDepot)
	{
		return EPortableObjectFinalizeAction::Add;
	}

	// Rewritten without being opened, which reverting would be an error for; it differs only by its header. Intentional,
	// same as UAT, whose revert only touches its own changelist: a file someone modified by hand without opening it is
	// left as it is, as nothing says that change is the run's to submit.
	return Change == EPortableObjectChange::Unchanged ? EPortableObjectFinalizeAction::LeaveModified : EPortableObjectFinalizeAction::Edit;
}

FSourceControlFinalizeResult FinalizeSourceControlState(
	const TArray<FLocalizationBatch>& Batches,
	const FString& ProjectRoot,
	const FPortableObjectHashes& InitialHashes,
	const TSharedPtr<FLocalizationSCC>& SourceControlInfo)
{
	FSourceControlFinalizeResult Result;

	if (!SourceControlInfo.IsValid())
	{
		UE_LOGF(LogLocalizationSourceControl, Display, "Revision control is not enabled, so there is nothing to finalize.");
		return Result;
	}

	// A connection was handed over, so the run means to submit: a provider that is not there cannot finalize anything,
	// and saying nothing would leave the downloaded files out of the change
	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	if (!Provider.IsEnabled() || !Provider.IsAvailable())
	{
		UE_LOGFMT(LogLocalizationSourceControl, Error, "Revision control is not available, so the changelist cannot be finalized.",
			("id", LocalizationSourceControlPrivate::LocalizationLogIdentifier)
		);
		Result.bSucceeded = false;
		return Result;
	}


	// Intentional, same as UAT (FinalizeSourceControlState): the .po files under each batch's Content/Localization only.
	// A target downloading elsewhere is not seen here in either path, nor are deletions, which the job opens itself as
	// UAT's commandlets do, and which UAT does not submit either.
	const FPortableObjectHashes CurrentHashes = HashPortableObjectFiles(Batches, ProjectRoot);
	const TArray<FPortableObjectChange> Changes = ComparePortableObjectHashes(InitialHashes, CurrentHashes);
	if (Changes.IsEmpty())
	{
		return Result;
	}

	// Whether a file is already in the depot decides between adding and editing it, and asking the
	// provider once for all of them beats a round trip per file.
	TArray<FString> AllFiles;
	AllFiles.Reserve(Changes.Num());
	for (const FPortableObjectChange& Change : Changes)
	{
		AllFiles.Add(Change.FilePath);
	}

	// A failure here fails the run, which leaves the downloaded files changed on disk without opening them, as a failed
	// finalize does in UAT. The next run starts from a sync.
	if (Provider.Execute(ISourceControlOperation::Create<FUpdateStatus>(), AllFiles) != ECommandResult::Succeeded)
	{
		UE_LOGFMT(LogLocalizationSourceControl, Error, "Could not read the revision control status of the localization files, so the changelist cannot be finalized.",
			("id", LocalizationSourceControlPrivate::LocalizationLogIdentifier)
		);
		Result.bSucceeded = false;
		return Result;
	}

	for (const FPortableObjectChange& Change : Changes)
	{
		const FSourceControlStatePtr State = Provider.GetState(Change.FilePath, EStateCacheUsage::Use);

		FPortableObjectFileState FileState;
		FileState.bExistsInDepot = State.IsValid() && State->IsSourceControlled();
		FileState.bIsOpenForAdd = State.IsValid() && State->IsAdded();
		FileState.bIsOpenForEdit = State.IsValid() && State->IsCheckedOut();
		FileState.bIsOpenedByRun = SourceControlInfo->IsTrackedFile(Change.FilePath);

		switch (DecideFinalizeAction(Change.Change, FileState))
		{
		case EPortableObjectFinalizeAction::Add:
			Result.FilesAdded.Add(Change.FilePath);
			break;
		case EPortableObjectFinalizeAction::Edit:
			Result.FilesEdited.Add(Change.FilePath);
			break;
		case EPortableObjectFinalizeAction::AlreadyOpen:
			Result.FilesAlreadyOpen.Add(Change.FilePath);
			break;
		case EPortableObjectFinalizeAction::Revert:
			Result.FilesReverted.Add(Change.FilePath);
			break;
		case EPortableObjectFinalizeAction::LeaveModified:
			Result.FilesLeftModified.Add(Change.FilePath);
			break;
		case EPortableObjectFinalizeAction::LeaveAlone:
			Result.FilesLeftAlone.Add(Change.FilePath);
			break;
		}
	}

	UE_LOGF(LogLocalizationSourceControl, Display, "Finalizing %d localization file(s): %d to add, %d to edit, %d already open, %d unchanged and reverted, %d unchanged and never opened, %d left alone.",
		Changes.Num(), Result.FilesAdded.Num(), Result.FilesEdited.Num(), Result.FilesAlreadyOpen.Num(), Result.FilesReverted.Num(), Result.FilesLeftModified.Num(), Result.FilesLeftAlone.Num());

	if (!Result.FilesLeftAlone.IsEmpty())
	{
		UE_LOGF(LogLocalizationSourceControl, Warning, "%d localization file(s) were open in this workspace without this run opening them, so they are left out of its change, for example '%ls'.",
			Result.FilesLeftAlone.Num(), *Result.FilesLeftAlone[0]);
	}

	// Opening files is what the run is for, so failing at it fails the run.
	Result.bSucceeded &= Private::RunOperation(Provider, ISourceControlOperation::Create<FMarkForAdd>(), Result.FilesAdded);
	Result.bSucceeded &= Private::RunOperation(Provider, ISourceControlOperation::Create<FCheckOut>(), Result.FilesEdited);

	// Reverting is housekeeping: a failure is logged with the files but does not fail the run, and such a file is then
	// submitted with only its header changed. Reverted files stay tracked by the wrapper on purpose: its check-in asks
	// each file's state first and drops what is no longer open.
	Private::RunOperation(Provider, ISourceControlOperation::Create<FRevert>(), Result.FilesReverted);

	// Opened above by provider operations, which the wrapper knows nothing about, so it is told. Without
	// this the check-in at the end of the run would cover what the steps wrote and silently leave out
	// every .po file the download brought back - which is most of what a localization update is.
	SourceControlInfo->TrackCheckedOutFiles(Result.FilesAdded);
	SourceControlInfo->TrackCheckedOutFiles(Result.FilesEdited);

	// Tracked too, even though nothing here opened them. The job opened them while writing, but only
	// this comparison knows their translations really changed, and a file left untracked is a file the
	// check-in leaves out.
	SourceControlInfo->TrackCheckedOutFiles(Result.FilesAlreadyOpen);

	// Everything else the job touched - manifests, archives, locres - needs no judgement here: those
	// have no header to discount, and the check-in reverts whatever of them turned out unchanged.
	return Result;
}

}
