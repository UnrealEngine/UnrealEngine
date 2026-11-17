// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactLocalStore.h"

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Dom/JsonObject.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AsciiSet.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"
#include "Templates/SharedPointer.h"

#include "ArtifactDownloadManagerLog.h"

namespace UE::ArtifactDownloadManager::LocalStorePrivate
{
const TCHAR* const PartEnding = TEXT(".part");

IPlatformFile& Disk()
{
	return FPlatformFileManager::Get().GetPlatformFile();
}

bool IsLowerHex(const FStringView Text)
{
	constexpr FAsciiSet LowerHex("0123456789abcdef");
	return FAsciiSet::HasOnly(Text, LowerHex);
}

/** True when Suffix is .<8 lowercase hex>.part */
bool IsPartSuffix(const FStringView Suffix)
{
	const FStringView Ending(PartEnding);
	return Suffix.Len() == 1 + PartHashLength + Ending.Len() && Suffix[0] == TEXT('.') && IsLowerHex(Suffix.Mid(1, PartHashLength))
	    && Suffix.EndsWith(Ending, ESearchCase::CaseSensitive);
}

/** Deletes a file, read-only or not. True when it is gone or never existed. */
bool DeleteStoreFile(const FString& Path, uint32& OutOsError)
{
	IPlatformFile& PlatformFile = Disk();
	OutOsError = 0;
	if (!PlatformFile.FileExists(*Path) || PlatformFile.DeleteFile(*Path))
	{
		return true;
	}

	PlatformFile.SetReadOnly(*Path, false);
	if (PlatformFile.DeleteFile(*Path))
	{
		return true;
	}
	OutOsError = FPlatformMisc::GetLastError();
	return !PlatformFile.FileExists(*Path);
}

/** Full paths of the files and folders next to the target that are named exactly like one of its parts. */
void FindParts(const FString& TargetPath, TArray<FString>& OutFiles, TArray<FString>& OutFolders)
{
	const FString TargetName = FPaths::GetCleanFilename(TargetPath);
	if (TargetName.IsEmpty())
	{
		return;
	}

	Disk().IterateDirectory(
	    *FPaths::GetPath(TargetPath),
	    [&TargetPath, &TargetName, &OutFiles, &OutFolders](const TCHAR* FoundPath, const bool bIsDirectory) -> bool
	    {
		    const FString FoundName = FPaths::GetCleanFilename(FoundPath);
		    if (FoundName.StartsWith(TargetName, ESearchCase::CaseSensitive))
		    {
			    const FStringView Suffix = FStringView(FoundName).RightChop(TargetName.Len());
			    if (IsPartSuffix(Suffix))
			    {
				    (bIsDirectory ? OutFolders : OutFiles).Add(TargetPath + FString(Suffix));
			    }
		    }
		    return true;
	    }
	);
}

/** True when a folder sits where the target, the record, its temp file or the old copy goes. */
bool FindFolderInPlace(const FString& TargetPath, FString& OutDetail)
{
	const FString Paths[] = { TargetPath,
		                      FArtifactLocalStore::RecordPath(TargetPath),
		                      FArtifactLocalStore::RecordTempPath(TargetPath),
		                      FArtifactLocalStore::OldPath(TargetPath) };
	for (const FString& Path : Paths)
	{
		if (Disk().DirectoryExists(*Path))
		{
			OutDetail = FString::Printf(TEXT("A folder is in the way: %s"), *Path);
			return true;
		}
	}
	return false;
}

/** The record next to the target if it can be read and is for ItemId. Anything else counts as missing. */
TOptional<FArtifactRecord> ReadRecord(const FString& ItemId, const FString& TargetPath)
{
	IPlatformFile& PlatformFile = Disk();
	const FString RecordPath = FArtifactLocalStore::RecordPath(TargetPath);
	if (!PlatformFile.FileExists(*RecordPath) && !PlatformFile.DirectoryExists(*RecordPath))
	{
		return TOptional<FArtifactRecord>();
	}

	FArtifactRecord Record;
	FString Text;
	const TSharedPtr<FJsonObject> Object = FFileHelper::LoadFileToString(Text, *RecordPath) ? ParseJsonObject(Text) : nullptr;
	const TCHAR* Problem = nullptr;
	if (!Object.IsValid() || !Object->TryGetStringField(TEXT("item"), Record.ItemId) || !Object->TryGetStringField(TEXT("version"), Record.Version)
	    || !Object->TryGetNumberField(TEXT("size"), Record.Size))
	{
		Problem = TEXT("it cannot be read");
	}
	else if (!Record.ItemId.Equals(ItemId, ESearchCase::CaseSensitive))
	{
		Problem = TEXT("it is for another item");
	}
	else if (PlatformFile.FileSize(*TargetPath) != Record.Size)
	{
		Problem = TEXT("the target is missing or has another size");
	}

	if (Problem != nullptr)
	{
		UE_LOGF(LogArtifactDownloadManager, Log, "Record not trusted, %ls: %ls", Problem, *RecordPath);
		return TOptional<FArtifactRecord>();
	}

	Object->TryGetStringField(TEXT("sha256"), Record.Sha256);
	Object->TryGetStringField(TEXT("plugin"), Record.PluginName);
	return Record;
}

/** The record as the JSON text of its file. */
FString RecordToJson(const FArtifactRecord& Record)
{
	const FDateTime WrittenAt = Record.WrittenAt.GetTicks() > 0 ? Record.WrittenAt : FDateTime::UtcNow();

	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXTVIEW("item"), FStringView(Record.ItemId));
	Writer->WriteValue(TEXTVIEW("version"), FStringView(Record.Version));
	Writer->WriteValue(TEXTVIEW("size"), Record.Size);
	Writer->WriteValue(TEXTVIEW("sha256"), FStringView(Record.Sha256.ToLower()));
	Writer->WriteValue(TEXTVIEW("plugin"), FStringView(Record.PluginName));
	Writer->WriteValue(TEXTVIEW("writtenAt"), FStringView(WrittenAt.ToIso8601()));
	Writer->WriteObjectEnd();
	Writer->Close();
	return Text;
}
} // namespace UE::ArtifactDownloadManager::LocalStorePrivate

FString FArtifactLocalStore::RecordPath(const FString& TargetPath)
{
	return TargetPath + TEXT(".artifact");
}

FString FArtifactLocalStore::RecordTempPath(const FString& TargetPath)
{
	return TargetPath + TEXT(".artifact.tmp");
}

FString FArtifactLocalStore::OldPath(const FString& TargetPath)
{
	return TargetPath + TEXT(".old");
}

FString FArtifactLocalStore::PartPath(const FString& TargetPath, const FString& Sha256)
{
	using namespace UE::ArtifactDownloadManager;

	// Only these names, so a bad hash gives no path at all.
	const FString HashPrefix = Sha256.Left(PartHashLength).ToLower();
	if (TargetPath.IsEmpty() || HashPrefix.Len() < PartHashLength || !LocalStorePrivate::IsLowerHex(HashPrefix))
	{
		return FString();
	}
	return FString::Printf(TEXT("%s.%s%s"), *TargetPath, *HashPrefix, LocalStorePrivate::PartEnding);
}

TOptional<FArtifactRecord> FArtifactLocalStore::ReadTrustedRecord(const FString& ItemId, const FString& TargetPath)
{
	return UE::ArtifactDownloadManager::LocalStorePrivate::ReadRecord(ItemId, TargetPath);
}

FArtifactResult FArtifactLocalStore::CleanStale(const FString& TargetPath, const FString& KeepSha256)
{
	using namespace UE::ArtifactDownloadManager;
	using namespace UE::ArtifactDownloadManager::LocalStorePrivate;

	FString Detail;
	if (FindFolderInPlace(TargetPath, Detail))
	{
		return MakeError(MakeArtifactError(EArtifactOutcome::TargetNotWritable, Detail));
	}

	const FString KeepPart = PartPath(TargetPath, KeepSha256);
	TArray<FString> PartFiles;
	TArray<FString> PartFolders;
	FindParts(TargetPath, PartFiles, PartFolders);
	if (!KeepPart.IsEmpty() && PartFolders.Contains(KeepPart))
	{
		return MakeError(MakeArtifactError(EArtifactOutcome::TargetNotWritable, FString::Printf(TEXT("A folder is in the way: %s"), *KeepPart)));
	}

	uint32 OsError = 0;
	const FString Old = OldPath(TargetPath);
	IPlatformFile& PlatformFile = Disk();
	if (!PlatformFile.FileExists(*TargetPath) && PlatformFile.FileExists(*Old))
	{
		// A swap stopped half way: the old copy is the only one.
		// Its record may not match it, so delete the record first.
		const FString RecordFile = RecordPath(TargetPath);
		if (!DeleteStoreFile(RecordFile, OsError))
		{
			return MakeError(MakeOsError(FString::Printf(TEXT("Cannot delete %s"), *RecordFile), OsError, true));
		}
		if (!PlatformFile.MoveFile(*TargetPath, *Old))
		{
			OsError = FPlatformMisc::GetLastError();
			return MakeError(MakeOsError(FString::Printf(TEXT("Cannot move %s back into place"), *Old), OsError, true));
		}
		UE_LOGF(LogArtifactDownloadManager, Log, "Put the old file back: %ls", *TargetPath);
	}
	else if (!DeleteStoreFile(Old, OsError))
	{
		return MakeError(MakeOsError(FString::Printf(TEXT("Cannot delete %s"), *Old), OsError, true));
	}

	const FString RecordTemp = RecordTempPath(TargetPath);
	if (!DeleteStoreFile(RecordTemp, OsError))
	{
		UE_LOGF(LogArtifactDownloadManager, Warning, "Cannot delete %ls, OS error %u", *RecordTemp, OsError);
	}

	if (!KeepPart.IsEmpty())
	{
		for (const FString& PartFile : PartFiles)
		{
			if (PartFile == KeepPart)
			{
				continue;
			}
			if (DeleteStoreFile(PartFile, OsError))
			{
				UE_LOGF(LogArtifactDownloadManager, Log, "Deleted a part of another file: %ls", *PartFile);
			}
			else
			{
				UE_LOGF(LogArtifactDownloadManager, Warning, "Cannot delete %ls, OS error %u", *PartFile, OsError);
			}
		}
	}
	return MakeValue();
}

bool FArtifactLocalStore::HasPart(const FString& TargetPath, const FString& Sha256)
{
	using namespace UE::ArtifactDownloadManager::LocalStorePrivate;

	if (!Sha256.IsEmpty())
	{
		const FString Part = PartPath(TargetPath, Sha256);
		return !Part.IsEmpty() && Disk().FileExists(*Part);
	}

	TArray<FString> PartFiles;
	TArray<FString> PartFolders;
	FindParts(TargetPath, PartFiles, PartFolders);
	return !PartFiles.IsEmpty();
}

TValueOrError<int64, FArtifactError> FArtifactLocalStore::PreparePart(const FString& TargetPath, const FString& Sha256, const int64 ExpectedSize)
{
	using namespace UE::ArtifactDownloadManager;
	using namespace UE::ArtifactDownloadManager::LocalStorePrivate;

	// The service's fault: its hash cannot name a part.
	const FString Part = PartPath(TargetPath, Sha256);
	if (Part.IsEmpty())
	{
		return MakeError(MakeArtifactError(EArtifactOutcome::ServiceError, TEXT("The sha256 does not start with 8 hex characters")));
	}

	IPlatformFile& PlatformFile = Disk();
	const FString Folder = FPaths::GetPath(TargetPath);
	if (!PlatformFile.CreateDirectoryTree(*Folder))
	{
		return MakeError(MakeArtifactError(
		    EArtifactOutcome::TargetNotWritable, FString::Printf(TEXT("Cannot create %s, OS error %u"), *Folder, FPlatformMisc::GetLastError())
		));
	}
	if (PlatformFile.DirectoryExists(*Part))
	{
		return MakeError(MakeArtifactError(EArtifactOutcome::TargetNotWritable, FString::Printf(TEXT("A folder is in the way: %s"), *Part)));
	}

	const int64 PartSize = PlatformFile.FileSize(*Part);
	if (PartSize <= 0)
	{
		return MakeValue(0);
	}
	if (PartSize <= ExpectedSize)
	{
		return MakeValue(PartSize);
	}

	uint32 OsError = 0;
	if (!DeleteStoreFile(Part, OsError))
	{
		return MakeError(MakeArtifactError(EArtifactOutcome::TargetNotWritable, FString::Printf(TEXT("Cannot delete %s, OS error %u"), *Part, OsError)));
	}
	UE_LOGF(LogArtifactDownloadManager, Log, "Deleted a part bigger than its file, %lld bytes: %ls", PartSize, *Part);
	return MakeValue(0);
}

bool FArtifactLocalStore::DeletePart(const FString& TargetPath, const FString& Sha256)
{
	using namespace UE::ArtifactDownloadManager::LocalStorePrivate;

	const FString Part = PartPath(TargetPath, Sha256);
	uint32 OsError = 0;
	if (Disk().DirectoryExists(*Part) || !DeleteStoreFile(Part, OsError))
	{
		UE_LOGF(LogArtifactDownloadManager, Warning, "Cannot delete %ls, OS error %u", *Part, OsError);
		return false;
	}
	return true;
}

FArtifactResult FArtifactLocalStore::Replace(const FString& TargetPath, const FArtifactRecord& Record)
{
	using namespace UE::ArtifactDownloadManager;
	using namespace UE::ArtifactDownloadManager::LocalStorePrivate;

	IPlatformFile& PlatformFile = Disk();
	const FString Part = PartPath(TargetPath, Record.Sha256);
	if (!PlatformFile.FileExists(*Part))
	{
		return MakeError(MakeArtifactError(EArtifactOutcome::InternalError, TEXT("The part is missing")));
	}

	FString Detail;
	if (FindFolderInPlace(TargetPath, Detail))
	{
		return MakeError(MakeArtifactError(EArtifactOutcome::TargetNotWritable, Detail));
	}

	// With no target, an old copy left by a crash is the only copy, so keep it.
	uint32 OsError = 0;
	const FString Old = OldPath(TargetPath);
	const bool bHadTarget = PlatformFile.FileExists(*TargetPath);
	const bool bHasOld = bHadTarget || PlatformFile.FileExists(*Old);
	if (bHadTarget && !DeleteStoreFile(Old, OsError))
	{
		return MakeError(MakeOsError(FString::Printf(TEXT("Cannot delete %s"), *Old), OsError, true));
	}

	// The old file moves first. If it is held open, its record stays and still matches it.
	if (bHadTarget && !PlatformFile.MoveFile(*Old, *TargetPath))
	{
		OsError = FPlatformMisc::GetLastError();
		return MakeError(MakeOsError(FString::Printf(TEXT("Cannot move %s out of the way"), *TargetPath), OsError, true));
	}

	const FString RecordFile = RecordPath(TargetPath);
	bool bSwapped = DeleteStoreFile(RecordFile, OsError);
	if (!bSwapped)
	{
		Detail = FString::Printf(TEXT("Cannot delete %s"), *RecordFile);
	}
	else if (!PlatformFile.MoveFile(*TargetPath, *Part))
	{
		bSwapped = false;
		OsError = FPlatformMisc::GetLastError();
		Detail = FString::Printf(TEXT("Cannot move %s into place"), *Part);
	}

	if (!bSwapped)
	{
		if (bHasOld && !PlatformFile.MoveFile(*TargetPath, *Old))
		{
			UE_LOGF(LogArtifactDownloadManager, Error, "Cannot put the old file back, OS error %u: %ls", FPlatformMisc::GetLastError(), *Old);
		}
		return MakeError(MakeOsError(Detail, OsError, true));
	}

	// The file is in place. A missing record only costs a download.
	WriteRecord(TargetPath, Record);

	if (!DeleteStoreFile(Old, OsError))
	{
		UE_LOGF(LogArtifactDownloadManager, Warning, "Cannot delete %ls, OS error %u", *Old, OsError);
	}
	return MakeValue();
}

bool FArtifactLocalStore::WriteRecord(const FString& TargetPath, const FArtifactRecord& Record)
{
	using namespace UE::ArtifactDownloadManager::LocalStorePrivate;

	const FString RecordFile = RecordPath(TargetPath);
	const FString RecordTemp = RecordTempPath(TargetPath);
	IPlatformFile& PlatformFile = Disk();

	if (PlatformFile.DirectoryExists(*RecordFile) || PlatformFile.DirectoryExists(*RecordTemp))
	{
		UE_LOGF(LogArtifactDownloadManager, Warning, "Record not written, a folder is in the way: %ls", *RecordFile);
		return false;
	}

	// The rename does not replace a file.
	uint32 OsError = 0;
	bool bWritten = DeleteStoreFile(RecordTemp, OsError);
	if (bWritten && !FFileHelper::SaveStringToFile(RecordToJson(Record), *RecordTemp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OsError = FPlatformMisc::GetLastError();
		bWritten = false;
	}
	bWritten = bWritten && DeleteStoreFile(RecordFile, OsError);
	if (bWritten && !PlatformFile.MoveFile(*RecordFile, *RecordTemp))
	{
		OsError = FPlatformMisc::GetLastError();
		bWritten = false;
	}

	if (!bWritten)
	{
		UE_LOGF(LogArtifactDownloadManager, Warning, "Record not written, OS error %u: %ls", OsError, *RecordFile);
		uint32 IgnoredOsError = 0;
		DeleteStoreFile(RecordTemp, IgnoredOsError);
	}
	return bWritten;
}
