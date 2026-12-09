// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Export/Models/ExportRollback.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "LogAssetProvenanceEditorWorkflows.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "Templates/UniquePtr.h"

namespace UE::AssetProvenanceEditorWorkflows::ExportRollbackDetail
{
static FExportRollback::FFileBackup BackUp(FString InPath)
{
	// MinValue when the file does not exist.
	const FDateTime TimeStamp = InPath.IsEmpty() ? FDateTime::MinValue() : IFileManager::Get().GetTimeStamp(*InPath);
	if (TimeStamp == FDateTime::MinValue())
	{
		return FExportRollback::FFileBackup{ .Path = MoveTemp(InPath) };
	}

	const FString Extension = TEXT(".") + FPaths::GetExtension(InPath);
	const FString BackupPath = FPaths::CreateTempFilename(*FPaths::GetPath(InPath), TEXT("ProvenanceExportBackup"), *Extension);
	// Restoring moves the backup over the file, so the backup carries the read-only flag the file has to get back.
	const uint32 CopyResult = IFileManager::Get().Copy(*BackupPath, *InPath, /*bReplace*/ true, /*bEvenIfReadOnly*/ false, /*bAttributes*/ true);
	if (CopyResult != COPY_OK)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning,
			"Could not back up '%ls'. If its provenance fails to export, its previous content cannot be restored.", *InPath
			);
		IFileManager::Get().Delete(*BackupPath, /*bRequireExists*/ false, /*bEvenReadOnly*/ true, /*bQuiet*/ true);
		return FExportRollback::FFileBackup{ .Path = MoveTemp(InPath), .TimeStamp = TimeStamp, .bIsLost = true };
	}

	return FExportRollback::FFileBackup{ .Path = MoveTemp(InPath), .BackupPath = BackupPath, .TimeStamp = TimeStamp };
}

static bool HaveSameContent(const FString& InPathA, const FString& InPathB)
{
	IFileManager& FileManager = IFileManager::Get();
	const TUniquePtr<FArchive> ReaderA(FileManager.CreateFileReader(*InPathA));
	const TUniquePtr<FArchive> ReaderB(FileManager.CreateFileReader(*InPathB));
	if (!ReaderA || !ReaderB || ReaderA->TotalSize() != ReaderB->TotalSize())
	{
		return false;
	}

	constexpr int64 ChunkSize = 64 * 1024;
	TArray<uint8> ChunkA;
	TArray<uint8> ChunkB;
	ChunkA.SetNumUninitialized(ChunkSize);
	ChunkB.SetNumUninitialized(ChunkSize);

	for (int64 Remaining = ReaderA->TotalSize(); Remaining > 0; Remaining -= ChunkSize)
	{
		const int64 Size = FMath::Min(Remaining, ChunkSize);
		ReaderA->Serialize(ChunkA.GetData(), Size);
		ReaderB->Serialize(ChunkB.GetData(), Size);
		if (ReaderA->IsError() || ReaderB->IsError() || FMemory::Memcmp(ChunkA.GetData(), ChunkB.GetData(), Size) != 0)
		{
			return false;
		}
	}

	return true;
}

static bool HasChanged(const FExportRollback::FFileBackup& InBackup)
{
	const FDateTime TimeStamp = IFileManager::Get().GetTimeStamp(*InBackup.Path);
	if (TimeStamp != InBackup.TimeStamp)
	{
		return true;
	}

	// Unreal's file timestamps have a precision of one second, so a write in the same second as the previous one keeps the timestamp.
	const bool bExists = TimeStamp != FDateTime::MinValue();
	const bool bCanCompare = bExists && !InBackup.BackupPath.IsEmpty();
	return bCanCompare && !HaveSameContent(InBackup.Path, InBackup.BackupPath);
}

/** @return Whether InBackup.Path changed or was deleted after its exported state was recorded. False when none was recorded. */
static bool HasChangedSinceExport(const FExportRollback::FFileBackup& InBackup)
{
	return InBackup.ExportedHash.IsSet() && FMD5Hash::HashFile(*InBackup.Path) != InBackup.ExportedHash.GetValue();
}

static void DeleteBackup(const FExportRollback::FFileBackup& InBackup)
{
	if (!InBackup.BackupPath.IsEmpty())
	{
		IFileManager::Get().Delete(*InBackup.BackupPath, /*bRequireExists*/ false, /*bEvenReadOnly*/ true, /*bQuiet*/ true);
	}
}

/** @return Whether InOutBackup.Path was restored from its backup. */
static bool RestoreFromBackup(FExportRollback::FFileBackup& InOutBackup)
{
	const FString BackupPath = InOutBackup.BackupPath;
	// Cleared even on failure, so that the backup is kept for the user to recover the file from.
	InOutBackup.BackupPath.Reset();

	const bool bMoved = IFileManager::Get().Move(*InOutBackup.Path, *BackupPath, /*bReplace*/ true, /*bEvenIfReadOnly*/ true);
	if (!bMoved)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Error, "Could not restore '%ls' from its backup '%ls'. The backup was kept.",
			*InOutBackup.Path, *BackupPath
			);
		return false;
	}

	return true;
}

/** @return Whether InOutBackup.Path is as it was before the export. */
static bool Restore(FExportRollback::FFileBackup& InOutBackup)
{
	// Replacing an untouched file with its backup would lose the file's permissions.
	if (InOutBackup.Path.IsEmpty() || !HasChanged(InOutBackup))
	{
		return true;
	}

	// A deleted file has no newer content to keep, e.g. a sidecar that failed to be overwritten.
	const bool bHasNewerContent = IFileManager::Get().FileExists(*InOutBackup.Path) && HasChangedSinceExport(InOutBackup);
	if (bHasNewerContent)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning, "'%ls' changed after the export, so it was not rolled back.", *InOutBackup.Path);
		return false;
	}

	if (!InOutBackup.BackupPath.IsEmpty())
	{
		return RestoreFromBackup(InOutBackup);
	}

	const bool bDeleted = IFileManager::Get().Delete(*InOutBackup.Path, /*bRequireExists*/ false, /*bEvenReadOnly*/ true, /*bQuiet*/ true);
	if (!bDeleted)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Error, "Could not delete '%ls' to roll back its export.", *InOutBackup.Path);
		return false;
	}

	if (InOutBackup.bIsLost)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Error, "Deleted '%ls', but could not restore its previous content, because it was not backed up.",
			*InOutBackup.Path
			);
		return false;
	}

	return true;
}

/** @return The timestamps of the files in InFile's folder, by filename. */
static TMap<FString, FDateTime> ListFolder(const FString& InFile)
{
	// The backups, and the file Embed writes before it replaces the export, are temporary and not written by the exporter.
	constexpr const TCHAR* TemporaryFilePrefix = TEXT("ProvenanceExport");

	TMap<FString, FDateTime> TimeStamps;
	IFileManager::Get().IterateDirectoryStat(*FPaths::GetPath(InFile), [&TimeStamps](const TCHAR* InPath, const FFileStatData& InStat)
	{
		FString Name = FPaths::GetCleanFilename(InPath);
		if (!InStat.bIsDirectory && !Name.StartsWith(TemporaryFilePrefix))
		{
			TimeStamps.Add(MoveTemp(Name), InStat.ModificationTime);
		}
		return true;
	});
	return TimeStamps;
}

/** @return The files in InFile's folder that were created or changed since InTimeStampsBefore was listed, except InFile and InSidecarPath. */
static TArray<FString> FindOtherWrittenFiles(
	const FString& InFile, const FString& InSidecarPath, const TMap<FString, FDateTime>& InTimeStampsBefore
	)
{
	const FString FileName = FPaths::GetCleanFilename(InFile);
	const FString SidecarName = FPaths::GetCleanFilename(InSidecarPath);
	const FString Folder = FPaths::GetPath(InFile);

	TArray<FString> WrittenFiles;
	for (const TPair<FString, FDateTime>& Entry : ListFolder(InFile))
	{
		const FDateTime* const TimeStampBefore = InTimeStampsBefore.Find(Entry.Key);
		const bool bIsWritten = !TimeStampBefore || *TimeStampBefore != Entry.Value;
		if (bIsWritten && Entry.Key != FileName && Entry.Key != SidecarName)
		{
			WrittenFiles.Add(FPaths::Combine(Folder, Entry.Key));
		}
	}
	return WrittenFiles;
}
}

namespace UE::AssetProvenanceEditorWorkflows
{
FExportRollback::FExportRollback(FString InFile, FString InSidecarPath)
	: File(ExportRollbackDetail::BackUp(MoveTemp(InFile)))
	, Sidecar(ExportRollbackDetail::BackUp(MoveTemp(InSidecarPath)))
	, FolderTimeStamps(ExportRollbackDetail::ListFolder(File.Path))
{
}

FExportRollback::~FExportRollback()
{
	ExportRollbackDetail::DeleteBackup(File);
	ExportRollbackDetail::DeleteBackup(Sidecar);
}

bool FExportRollback::HasFileChanged() const
{
	return ExportRollbackDetail::HasChanged(File);
}

void FExportRollback::RecordExportedState()
{
	File.ExportedHash = FMD5Hash::HashFile(*File.Path);
	if (!Sidecar.Path.IsEmpty())
	{
		Sidecar.ExportedHash = FMD5Hash::HashFile(*Sidecar.Path);
	}
}

bool FExportRollback::HasFileChangedSinceExport() const
{
	return ExportRollbackDetail::HasChangedSinceExport(File);
}

bool FExportRollback::RollBack()
{
	using namespace ExportRollbackDetail;

	const bool bIsFileRestored = Restore(File);
	const bool bIsSidecarRestored = Restore(Sidecar);

	// Exporters may write files of their own next to the exported one. They were not backed up, so they cannot be restored.
	const TArray<FString> OtherWrittenFiles = FindOtherWrittenFiles(File.Path, Sidecar.Path, FolderTimeStamps);
	for (const FString& OtherFile : OtherWrittenFiles)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning, "The export of '%ls' also wrote '%ls', which was not rolled back.",
			*File.Path, *OtherFile
			);
	}

	if (!bIsFileRestored || !bIsSidecarRestored || !OtherWrittenFiles.IsEmpty())
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Error, "The export of '%ls' was only partly rolled back.", *File.Path);
		return false;
	}

	UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning, "Rolled back the export of '%ls'.", *File.Path);
	return true;
}
}
