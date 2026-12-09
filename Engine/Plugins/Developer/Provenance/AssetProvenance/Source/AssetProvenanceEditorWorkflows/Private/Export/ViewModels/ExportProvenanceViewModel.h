// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Export/Data/ExportedAsset.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"
#include "Settings/ExportSettings.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/WeakObjectPtr.h"

class UProvenanceEditorWorkflowUserSettings;

namespace UE::AssetProvenance
{
class IAssetProvenanceModule;
class IUnrealAssetProvenance;
class IUnrealAssetProvenanceManager;
}

namespace UE::AssetProvenanceEditorWorkflows
{
class FExportRollback;
class FSidecarConflictWorkflow;

/**
 * Writes an exported asset's provenance into, or next to, the exported file, as FExportSettings asks.
 * Rolls the export back when its provenance cannot be exported.
 */
class FExportProvenanceViewModel : public FNoncopyable
{
public:

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnSidecarConflict, FSidecarConflictWorkflow& /*Workflow*/);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRequestNotification, int32 /*NumFiles*/);

	/** @param InSettings Read on every export, so a change made in Project Settings applies to the next one. Must outlive this. */
	FExportProvenanceViewModel(
		AssetProvenance::IAssetProvenanceModule& InProvenanceModule UE_LIFETIMEBOUND,
		AssetProvenance::IUnrealAssetProvenanceManager& InProvenanceManager UE_LIFETIMEBOUND,
		const FExportSettings& InSettings UE_LIFETIMEBOUND,
		UProvenanceEditorWorkflowUserSettings& InUserSettings
		);
	~FExportProvenanceViewModel();

	/** Backs up the files the export may overwrite, so that the export can be rolled back. */
	void HandleAssetExportStarting(const FExportedAsset& InAsset);

	/**
	 * Exports the asset's provenance with the file it wrote, or rolls the export back when that fails.
	 * Also rolls back an export that failed after it changed the file, without a notification.
	 */
	void HandleAssetExportEnded(const FExportedAsset& InAsset, bool bInSucceeded);

	/**
	 * Asks the user whether an existing sidecar may be overwritten. Not broadcast for unattended exports.
	 *
	 * The workflow stays valid until Overwrite or Skip is called on it, which the view may do after returning.
	 */
	FOnSidecarConflict& OnSidecarConflict() { return OnSidecarConflictDelegate; }

	/** Broadcast at the end of an export operation in which files were rolled back, because their provenance could not be exported. */
	FOnRequestNotification& OnRequestRolledBackNotification() { return OnRequestRolledBackNotificationDelegate; }

	/** Broadcast at the end of an export operation in which files could not be fully rolled back. */
	FOnRequestNotification& OnRequestRollbackFailedNotification() { return OnRequestRollbackFailedNotificationDelegate; }

	/** Broadcast at the end of an export operation in which assets with provenance exported to several files. */
	FOnRequestNotification& OnRequestNotSupportedNotification() { return OnRequestNotSupportedNotificationDelegate; }

private:

	/** A sidecar conflict the user has not answered yet, and what writing the sidecar needs once they do. */
	struct FPendingSidecarConflict
	{
		TUniquePtr<FSidecarConflictWorkflow> Workflow;
		TSharedRef<AssetProvenance::IUnrealAssetProvenance> Provenance;

		/** The export that waits for the answer. */
		FExportedAsset Asset;

		/** Restores the files if the sidecar is not written. Null when the export was not backed up. */
		TUniquePtr<FExportRollback> Rollback;
	};

	AssetProvenance::IAssetProvenanceModule& ProvenanceModule;
	AssetProvenance::IUnrealAssetProvenanceManager& ProvenanceManager;
	const FExportSettings& Settings;
	TWeakObjectPtr<UProvenanceEditorWorkflowUserSettings> UserSettings;

	/** Backups of the exports that are running, by FExportedAsset::ExportId. */
	TMap<uint64, TUniquePtr<FExportRollback>> PendingRollbacks;

	TArray<FPendingSidecarConflict> PendingSidecarConflicts;

	bool bIsOperationInProgress = false;

	/** Only counts exports that may show UI. Unattended rollbacks are logged. */
	int32 NumRolledBackInOperation = 0;
	int32 NumRollbackFailedInOperation = 0;
	int32 NumNotSupportedInOperation = 0;

	/** Asks the user whether an existing sidecar may be overwritten. */
	FOnSidecarConflict OnSidecarConflictDelegate;

	/** Broadcast at the end of an export operation in which files were rolled back. */
	FOnRequestNotification OnRequestRolledBackNotificationDelegate;

	/** Broadcast at the end of an export operation in which files could not be fully rolled back. */
	FOnRequestNotification OnRequestRollbackFailedNotificationDelegate;

	/** Broadcast at the end of an export operation in which assets exported to several files. */
	FOnRequestNotification OnRequestNotSupportedNotificationDelegate;

	/** Counts an asset with provenance that was exported to several files, which provenance export does not support yet. */
	void ReportSeveralFilesNotSupported(const FExportedAsset& InAsset);

	/** Exports the asset's provenance with the file the export wrote, or rolls the export back when that fails. */
	void ExportProvenanceOrRollBack(const FExportedAsset& InAsset, TUniquePtr<FExportRollback> InRollback);

	/**
	 * @param InOutRollback Taken when the sidecar waits for the user's answer.
	 * @return Whether the exported file carries InProvenance as the settings ask, as far as is known now. A sidecar that waits for the
	 * user's answer is not a failure.
	 */
	bool ExportProvenance(
		const TSharedRef<AssetProvenance::IUnrealAssetProvenance>& InProvenance, const FExportedAsset& InAsset, bool bInIsAttended,
		TUniquePtr<FExportRollback>& InOutRollback
		);
	bool ExportSidecar(
		const TSharedRef<AssetProvenance::IUnrealAssetProvenance>& InProvenance, const FExportedAsset& InAsset, const FString& InSidecarPath,
		bool bInIsAttended, TUniquePtr<FExportRollback>& InOutRollback
		);

	/** @return Whether to overwrite the existing sidecar, or unset when the user has to be asked. */
	TOptional<bool> GetSidecarConflictChoice(const FString& InSidecarPath, bool bInIsAttended) const;

	void StartSidecarConflictWorkflow(
		const TSharedRef<AssetProvenance::IUnrealAssetProvenance>& InProvenance, const FExportedAsset& InAsset, const FString& InSidecarPath,
		TUniquePtr<FExportRollback> InRollback
		);
	void HandleSidecarConflictResolved(FSidecarConflictWorkflow& InWorkflow);
	void RememberSidecarConflictChoice(bool bInOverwrite);

	/** @return Whether the sidecar now holds InProvenance. False when InOverwrite is false, so the existing sidecar is kept. */
	bool ResolveSidecarConflict(
		AssetProvenance::IUnrealAssetProvenance& InProvenance, const FString& InFile, const FString& InSidecarPath, bool bInOverwrite
		);

	/**
	 * Rolls back an export whose provenance could not be exported, and counts it into the current or a new export operation.
	 * Keeps the file of a nested export, which counts as a failed rollback.
	 *
	 * @param InRollback Null when the export was not backed up, which counts as a failed rollback.
	 */
	void RollBackExport(const FExportedAsset& InAsset, TUniquePtr<FExportRollback> InRollback, bool bInIsAttended);

	/** Schedules FinishOperation at the end of the current frame, once per operation. */
	void RequestFinishOperationAtEndOfFrame();

	/** Requests the operation's notifications and resets its state. */
	void FinishOperation();
};
}
