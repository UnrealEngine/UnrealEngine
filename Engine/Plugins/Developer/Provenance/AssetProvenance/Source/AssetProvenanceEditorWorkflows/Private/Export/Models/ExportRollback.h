// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"
#include "Misc/SecureHash.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AssetProvenanceEditorWorkflows
{
/** Puts an exported file and its sidecar back the way they were before the export. */
class FExportRollback : public FNoncopyable
{
public:

	/** A file an export may write, as it was before the export. */
	struct FFileBackup
	{
		/** The file the export may write. Empty when unknown. */
		FString Path;

		/** A copy of Path from before the export. Empty when Path did not exist, could not be copied, or was restored. */
		FString BackupPath;

		/** Path's timestamp before the export. MinValue when Path did not exist. */
		FDateTime TimeStamp = FDateTime::MinValue();

		/** Set when Path existed but could not be copied, so its previous content cannot be restored. */
		bool bIsLost = false;

		/** Path's content as the export left it. Unset when not recorded. Invalid when Path did not exist. */
		TOptional<FMD5Hash> ExportedHash;
	};

	/**
	 * Backs up InFile and InSidecarPath next to them, when they exist, and lists the files in InFile's folder.
	 *
	 * @param InSidecarPath Empty when the sidecar is unknown.
	 */
	FExportRollback(FString InFile, FString InSidecarPath);

	/** Deletes the backups that RollBack did not restore. */
	~FExportRollback();

	/**
	 * Compares the file with its backup when its timestamp did not change. Call before RollBack.
	 *
	 * @return Whether the export wrote, changed or deleted the file. False when that cannot be told, because the backup failed.
	 */
	bool HasFileChanged() const;

	/** Records the file and its sidecar as the export left them. RollBack then keeps the files that changed since, unless they were deleted. */
	void RecordExportedState();

	/** @return Whether the file changed or was deleted after RecordExportedState. False when RecordExportedState was not called. */
	bool HasFileChangedSinceExport() const;

	/**
	 * Restores the files the export changed from their backups, and deletes those it created. Logs every step. Call at most once.
	 * Other files the export wrote in the file's folder, e.g. textures an exporter writes on its own, are only logged.
	 *
	 * @return Whether the file and its sidecar are as they were before the export, and no other file in the folder was written.
	 */
	bool RollBack();

private:

	FFileBackup File;

	/** Its Path is empty when the sidecar is unknown. */
	FFileBackup Sidecar;

	/** The timestamps of the files in File's folder before the export, by filename. Tells which other files the export wrote. */
	TMap<FString, FDateTime> FolderTimeStamps;
};
}
