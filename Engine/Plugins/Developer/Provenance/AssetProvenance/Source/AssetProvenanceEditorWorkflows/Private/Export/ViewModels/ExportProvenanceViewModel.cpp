// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Export/ViewModels/ExportProvenanceViewModel.h"

#include "CoreGlobals.h"
#include "Export/Data/EExportTarget.h"
#include "Export/Data/ExportedAsset.h"
#include "Export/Models/ExportedFileProvenanceWriter.h"
#include "Export/Models/ExportRollback.h"
#include "Export/ViewModels/SidecarConflictWorkflow.h"
#include "HAL/FileManager.h"
#include "IAssetProvenanceModule.h"
#include "LogAssetProvenanceEditorWorkflows.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Provenance/Data/ProvenanceStandardRef.h"
#include "Provenance/Interface/Asset/IUnrealAssetProvenance.h"
#include "Provenance/Interface/Asset/IUnrealAssetProvenanceManager.h"
#include "Provenance/Interface/IProvenanceStandard.h"
#include "Provenance/Utils/ContentFileProvenanceUtils.h"
#include "Settings/ProvenanceEditorWorkflowUserSettings.h"

namespace UE::AssetProvenanceEditorWorkflows::ExportViewModelDetail
{
static bool IsUnattended(bool bInIsAutomatedExport)
{
	return bInIsAutomatedExport || FApp::IsUnattended() || UE::IsRunningUnattendedScript() || IsRunningCommandlet();
}

/** @return The sidecar path for InFile, or empty when InProvenance's standard is not registered. */
static FString GetSidecarPath(
	const AssetProvenance::IAssetProvenanceModule& InProvenanceModule, const AssetProvenance::IUnrealAssetProvenance& InProvenance,
	const FString& InFile
	)
{
	using namespace AssetProvenance;

	const TOptional<FProvenanceStandardRef> Standard = InProvenanceModule.GetStandardByName(InProvenance.GetStandardIdentifier());
	return Standard ? AssetProvenance::ContentFileProvenanceUtils::GetSidecarPath(*Standard->Standard, InFile) : FString();
}

/** @return Whether -ExportedProvenanceOverwritesSidecars[=true|false] says to overwrite existing sidecars, or unset when it is absent. */
static TOptional<bool> GetCommandLineSidecarConflictChoice()
{
	const TCHAR* const CommandLine = FCommandLine::Get();

	bool bOverwrite = false;
	if (FParse::Bool(CommandLine, TEXT("ExportedProvenanceOverwritesSidecars="), bOverwrite))
	{
		return bOverwrite;
	}

	return FParse::Param(CommandLine, TEXT("ExportedProvenanceOverwritesSidecars")) ? TOptional<bool>(true) : TOptional<bool>();
}

static TOptional<bool> SkipUnattendedSidecarConflict(const FString& InSidecarPath)
{
	UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning,
		"The provenance sidecar '%ls' already exists, and unattended exports do not ask to overwrite it. "
		"Pass -ExportedProvenanceOverwritesSidecars to overwrite it.",
		*InSidecarPath
		);
	return false;
}
}

namespace UE::AssetProvenanceEditorWorkflows
{
FExportProvenanceViewModel::FExportProvenanceViewModel(
	AssetProvenance::IAssetProvenanceModule& InProvenanceModule,
	AssetProvenance::IUnrealAssetProvenanceManager& InProvenanceManager,
	const FExportSettings& InSettings,
	UProvenanceEditorWorkflowUserSettings& InUserSettings
	)
	: ProvenanceModule(InProvenanceModule)
	, ProvenanceManager(InProvenanceManager)
	, Settings(InSettings)
	, UserSettings(&InUserSettings)
{
}

FExportProvenanceViewModel::~FExportProvenanceViewModel()
{
	FCoreDelegates::OnEndFrame.RemoveAll(this);
}

void FExportProvenanceViewModel::HandleAssetExportStarting(const FExportedAsset& InAsset)
{
	using namespace AssetProvenance;

	// We do not support multiple file export for now so exports to several files are not rolled back
	UObject* const Asset = InAsset.Object.Get();
	if (Settings.Mode == EExportMode::Disabled || !Asset || InAsset.bExportsSeveralFiles)
	{
		return;
	}

	const TValueOrError<TSharedRef<IUnrealAssetProvenance>, FFindProvenanceError> Found = ProvenanceManager.FindProvenance(*Asset);
	if (Found.HasError())
	{
		return;
	}

	const FString SidecarPath = ExportViewModelDetail::GetSidecarPath(ProvenanceModule, *Found.GetValue(), InAsset.Filename);
	PendingRollbacks.Add(InAsset.ExportId, MakeUnique<FExportRollback>(InAsset.Filename, SidecarPath));
}

void FExportProvenanceViewModel::HandleAssetExportEnded(const FExportedAsset& InAsset, bool bInSucceeded)
{
	// Exports to several files are not backed up, so success is all that tells whether they wrote anything.
	if (InAsset.bExportsSeveralFiles)
	{
		if (bInSucceeded)
		{
			ReportSeveralFilesNotSupported(InAsset);
		}
		return;
	}

	// Every return that does not roll back keeps the export and deletes the backups.
	TUniquePtr<FExportRollback> Rollback;
	PendingRollbacks.RemoveAndCopyValue(InAsset.ExportId, Rollback);
	if (!Rollback || !Rollback->HasFileChanged())
	{
		return;
	}

	if (!bInSucceeded)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning, "The export of '%ls' failed after it changed the file.", *InAsset.Filename);
		Rollback->RollBack();
		return;
	}

	ExportProvenanceOrRollBack(InAsset, MoveTemp(Rollback));
}

void FExportProvenanceViewModel::ReportSeveralFilesNotSupported(const FExportedAsset& InAsset)
{
	using namespace AssetProvenance;

	UObject* const Asset = InAsset.Object.Get();
	if (Settings.Mode == EExportMode::Disabled || !Asset)
	{
		return;
	}

	const TValueOrError<TSharedRef<IUnrealAssetProvenance>, FFindProvenanceError> Found = ProvenanceManager.FindProvenance(*Asset);
	if (Found.HasError())
	{
		return;
	}

	// In this case, we don't know where to place provenance data. We'll implement this if it's needed.
	UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning,
		"Provenance was not exported for '%ls', because exporting provenance is not supported yet for assets that export to several files.",
		*Asset->GetPathName()
		);

	RequestFinishOperationAtEndOfFrame();
	const bool bIsAttended = !ExportViewModelDetail::IsUnattended(InAsset.bAutomated);
	NumNotSupportedInOperation += bIsAttended ? 1 : 0;
}

void FExportProvenanceViewModel::ExportProvenanceOrRollBack(const FExportedAsset& InAsset, TUniquePtr<FExportRollback> InRollback)
{
	using namespace AssetProvenance;

	UObject* const Asset = InAsset.Object.Get();
	if (!Asset)
	{
		return;
	}

	const TValueOrError<TSharedRef<IUnrealAssetProvenance>, FFindProvenanceError> Found = ProvenanceManager.FindProvenance(*Asset);
	if (Found.HasError())
	{
		return;
	}

	RequestFinishOperationAtEndOfFrame();
	const bool bIsAttended = !ExportViewModelDetail::IsUnattended(InAsset.bAutomated);

	const bool bExported = ExportProvenance(Found.GetValue(), InAsset, bIsAttended, InRollback);
	if (!bExported)
	{
		RollBackExport(InAsset, MoveTemp(InRollback), bIsAttended);
	}
}

bool FExportProvenanceViewModel::ExportProvenance(
	const TSharedRef<AssetProvenance::IUnrealAssetProvenance>& InProvenance, const FExportedAsset& InAsset, bool bInIsAttended,
	TUniquePtr<FExportRollback>& InOutRollback
	)
{
	using namespace AssetProvenance;

	const FString& File = InAsset.Filename;
	const TOptional<FProvenanceStandardRef> Standard = ProvenanceModule.GetStandardByName(InProvenance->GetStandardIdentifier());
	if (!Standard)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning, "Provenance was not exported to '%ls', because its standard '%ls' is not registered.",
			*File, *InProvenance->GetStandardIdentifier().ToString()
			);
		return false;
	}

	const TOptional<EExportTarget> Target = ExportedFileProvenanceWriter::GetTarget(Settings.Mode, *Standard->Standard, File);
	// Unset only when exporting provenance is disabled, so nothing was asked for.
	if (!Target)
	{
		return true;
	}

	const FString SidecarPath = AssetProvenance::ContentFileProvenanceUtils::GetSidecarPath(*Standard->Standard, File);

	static_assert(static_cast<int32>(EExportTarget::Count) == 3, "EExportTarget gained a value; handle it below.");
	switch (*Target)
	{
	case EExportTarget::Embed:
		return ExportedFileProvenanceWriter::Embed(*InProvenance, File);
	case EExportTarget::Sidecar:
		return ExportSidecar(InProvenance, InAsset, SidecarPath, bInIsAttended, InOutRollback);
	case EExportTarget::EmbedAndSidecar:
		// Embedded first: the sidecar binds to the file's bytes, which embedding changes.
		return ExportedFileProvenanceWriter::Embed(*InProvenance, File)
			&& ExportSidecar(InProvenance, InAsset, SidecarPath, bInIsAttended, InOutRollback);
	default:
		checkNoEntry();
		return false;
	}
}

bool FExportProvenanceViewModel::ExportSidecar(
	const TSharedRef<AssetProvenance::IUnrealAssetProvenance>& InProvenance, const FExportedAsset& InAsset, const FString& InSidecarPath,
	bool bInIsAttended, TUniquePtr<FExportRollback>& InOutRollback
	)
{
	if (!IFileManager::Get().FileExists(*InSidecarPath))
	{
		return ExportedFileProvenanceWriter::WriteSidecar(*InProvenance, InAsset.Filename, InSidecarPath);
	}

	const TOptional<bool> bOverwrite = GetSidecarConflictChoice(InSidecarPath, bInIsAttended);
	if (!bOverwrite)
	{
		StartSidecarConflictWorkflow(InProvenance, InAsset, InSidecarPath, MoveTemp(InOutRollback));
		return true;
	}

	return ResolveSidecarConflict(*InProvenance, InAsset.Filename, InSidecarPath, *bOverwrite);
}

TOptional<bool> FExportProvenanceViewModel::GetSidecarConflictChoice(const FString& InSidecarPath, bool bInIsAttended) const
{
	using namespace ExportViewModelDetail;

	const TOptional<bool> CommandLineChoice = GetCommandLineSidecarConflictChoice();
	if (CommandLineChoice)
	{
		return CommandLineChoice;
	}

	const UProvenanceEditorWorkflowUserSettings* const ResolvedUserSettings = UserSettings.Get();
	const ESidecarConflictHandling Handling = ResolvedUserSettings ? ResolvedUserSettings->Export.SidecarConflict : ESidecarConflictHandling::Ask;

	static_assert(static_cast<int32>(ESidecarConflictHandling::Count) == 3, "ESidecarConflictHandling gained a value; handle it below.");
	switch (Handling)
	{
	case ESidecarConflictHandling::Ask:
		return bInIsAttended ? TOptional<bool>() : SkipUnattendedSidecarConflict(InSidecarPath);
	case ESidecarConflictHandling::Overwrite:
		return true;
	case ESidecarConflictHandling::Skip:
		return false;
	default:
		checkNoEntry();
		return false;
	}
}

void FExportProvenanceViewModel::StartSidecarConflictWorkflow(
	const TSharedRef<AssetProvenance::IUnrealAssetProvenance>& InProvenance, const FExportedAsset& InAsset, const FString& InSidecarPath,
	TUniquePtr<FExportRollback> InRollback
	)
{
	const FSidecarConflictWorkflow::FOnResolved OnResolved = FSidecarConflictWorkflow::FOnResolved::CreateRaw(
		this, &FExportProvenanceViewModel::HandleSidecarConflictResolved
		);

	// Until the user answers, other exports or processes may write the files, and rolling back must not undo that.
	if (InRollback)
	{
		InRollback->RecordExportedState();
	}

	PendingSidecarConflicts.Add(
		FPendingSidecarConflict{
			.Workflow = MakeUnique<FSidecarConflictWorkflow>(InSidecarPath, OnResolved),
			.Provenance = InProvenance,
			.Asset = InAsset,
			.Rollback = MoveTemp(InRollback)
		}
	);

	// Last: a view may answer straight away, which removes the pending conflict again.
	OnSidecarConflictDelegate.Broadcast(*PendingSidecarConflicts.Last().Workflow);
}

void FExportProvenanceViewModel::HandleSidecarConflictResolved(FSidecarConflictWorkflow& InWorkflow)
{
	const int32 PendingIndex = PendingSidecarConflicts.IndexOfByPredicate([&InWorkflow](const FPendingSidecarConflict& InPending)
	{
		return InPending.Workflow.Get() == &InWorkflow;
	});
	if (PendingIndex == INDEX_NONE)
	{
		return;
	}

	// Moved out, so the workflow lives until this returns and the array may change while the sidecar is written.
	FPendingSidecarConflict Pending = MoveTemp(PendingSidecarConflicts[PendingIndex]);
	PendingSidecarConflicts.RemoveAt(PendingIndex);

	const bool bOverwrite = InWorkflow.ShouldOverwrite();
	if (InWorkflow.ShouldNotAskAgain())
	{
		RememberSidecarConflictChoice(bOverwrite);
	}

	// Only attended exports ask the user.
	constexpr bool bIsAttended = true;

	if (Pending.Provenance->IsStale())
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning, "The provenance sidecar '%ls' was not written, because its asset is gone.",
			*InWorkflow.GetSidecarPath()
			);
		RollBackExport(Pending.Asset, MoveTemp(Pending.Rollback), bIsAttended);
		return;
	}

	// The sidecar would describe content this export did not write.
	const bool bFileChangedMeanwhile = bOverwrite && Pending.Rollback && Pending.Rollback->HasFileChangedSinceExport();
	if (bFileChangedMeanwhile)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning, "The provenance sidecar '%ls' was not written, because '%ls' changed after the export.",
			*InWorkflow.GetSidecarPath(), *Pending.Asset.Filename
			);
		RollBackExport(Pending.Asset, MoveTemp(Pending.Rollback), bIsAttended);
		return;
	}

	const bool bResolved = ResolveSidecarConflict(*Pending.Provenance, Pending.Asset.Filename, InWorkflow.GetSidecarPath(), bOverwrite);
	if (!bResolved)
	{
		RollBackExport(Pending.Asset, MoveTemp(Pending.Rollback), bIsAttended);
	}
}

void FExportProvenanceViewModel::RememberSidecarConflictChoice(bool bInOverwrite)
{
	UProvenanceEditorWorkflowUserSettings* const ResolvedUserSettings = UserSettings.Get();
	if (!ResolvedUserSettings)
	{
		return;
	}

	ResolvedUserSettings->Export.SidecarConflict = bInOverwrite ? ESidecarConflictHandling::Overwrite : ESidecarConflictHandling::Skip;
	ResolvedUserSettings->SaveConfig();
}

bool FExportProvenanceViewModel::ResolveSidecarConflict(
	AssetProvenance::IUnrealAssetProvenance& InProvenance, const FString& InFile, const FString& InSidecarPath, bool bInOverwrite
	)
{
	if (!bInOverwrite)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning, "Kept the existing provenance sidecar '%ls', so '%ls' is not exported.",
			*InSidecarPath, *InFile
			);
		return false;
	}

	return ExportedFileProvenanceWriter::WriteSidecar(InProvenance, InFile, InSidecarPath);
}

void FExportProvenanceViewModel::RollBackExport(const FExportedAsset& InAsset, TUniquePtr<FExportRollback> InRollback, bool bInIsAttended)
{
	// Removing or restoring the file would break the export that runs this one, if that export references the file.
	if (InAsset.bIsNested)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning,
			"Kept '%ls', although its provenance could not be exported, because the export that started its export may reference it.",
			*InAsset.Filename
			);
	}
	else if (!InRollback)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Error, "Could not roll back the export of '%ls', because it was not backed up.",
			*InAsset.Filename
			);
	}

	const bool bRolledBack = !InAsset.bIsNested && InRollback && InRollback->RollBack();
	if (!bInIsAttended)
	{
		return;
	}

	// Also reports rollbacks that come after their export operation ended, e.g. once the user answered a sidecar conflict.
	RequestFinishOperationAtEndOfFrame();
	if (bRolledBack)
	{
		++NumRolledBackInOperation;
		return;
	}

	++NumRollbackFailedInOperation;
}

void FExportProvenanceViewModel::RequestFinishOperationAtEndOfFrame()
{
	if (bIsOperationInProgress)
	{
		return;
	}

	bIsOperationInProgress = true;
	FCoreDelegates::OnEndFrame.AddRaw(this, &FExportProvenanceViewModel::FinishOperation);
}

void FExportProvenanceViewModel::FinishOperation()
{
	FCoreDelegates::OnEndFrame.RemoveAll(this);

	if (NumRolledBackInOperation > 0)
	{
		OnRequestRolledBackNotificationDelegate.Broadcast(NumRolledBackInOperation);
	}

	if (NumRollbackFailedInOperation > 0)
	{
		OnRequestRollbackFailedNotificationDelegate.Broadcast(NumRollbackFailedInOperation);
	}

	if (NumNotSupportedInOperation > 0)
	{
		OnRequestNotSupportedNotificationDelegate.Broadcast(NumNotSupportedInOperation);
	}

	bIsOperationInProgress = false;
	NumRolledBackInOperation = 0;
	NumRollbackFailedInOperation = 0;
	NumNotSupportedInOperation = 0;
}
}
