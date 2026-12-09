// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaHumanResourceArchiveData.h"
#include "MetaHumanCoreTechLibGlobals.h"
#include "MetaHumanResourceArchive.h"

#include "Containers/Map.h"
#include "HAL/FileManager.h"
#include "Logging/StructuredLog.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Serialization/Archive.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITOR
#include "DesktopPlatformModule.h"
#include "EditorDirectories.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/FileHelper.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanResourceArchiveData)

namespace UE::MetaHuman::Private
{
	class FBulkDataResourceArchive final : public IMetaHumanResourceArchive
	{
	public:
		struct FRange
		{
			int64 Offset = 0;
			int64 Size = 0;
		};

		FBulkDataResourceArchive(const UMetaHumanResourceArchiveData& InData, TMap<FString, FRange>&& InRangesByPath)
			: Data(&InData)
			, RangesByPath(MoveTemp(InRangesByPath))
		{
		}

		virtual int64 GetFileSize(FStringView InRelativePath) const override
		{
			const FRange* Range = FindRange(InRelativePath);
			return Range ? Range->Size : -1;
		}

		virtual bool ReadFile(FStringView InRelativePath, TArrayView64<uint8> OutData) const override
		{
			const FRange* Range = FindRange(InRelativePath);
			if (!Range || OutData.Num() != Range->Size)
			{
				return false;
			}

			return Data->ReadPayloadRange(Range->Offset, OutData);
		}

		virtual TArray<FString> GetFileNames() const override
		{
			TArray<FString> FileNames;
			RangesByPath.GenerateKeyArray(FileNames);
			return FileNames;
		}

	private:
		const FRange* FindRange(FStringView InRelativePath) const
		{
			// The map is immutable after construction, so lookups need no lock.
			return RangesByPath.FindByHash(GetTypeHash(InRelativePath), InRelativePath);
		}

		// Strong rather than weak: the asset must stay alive while mounted, even if its owner lets go first, and
		// resolving a weak pointer from a worker thread can fail during garbage collection.
		TStrongObjectPtr<const UMetaHumanResourceArchiveData> Data;
		TMap<FString, FRange> RangesByPath;
	};
}

TSharedRef<IMetaHumanResourceArchive> UMetaHumanResourceArchiveData::CreateArchive() const
{
	using UE::MetaHuman::Private::FBulkDataResourceArchive;

	FScopeLock Lock(&PayloadLock);

	const int64 PayloadSize = Payload.GetBulkDataSize();

	TMap<FString, FBulkDataResourceArchive::FRange> RangesByPath;
	RangesByPath.Reserve(Entries.Num());

	for (const FMetaHumanResourceArchiveEntry& Entry : Entries)
	{
		const bool bIsInPayload = Entry.Offset >= 0 && Entry.Size >= 0 && Entry.Offset <= PayloadSize - Entry.Size;
		if (!bIsInPayload)
		{
			UE_LOGFMT(LogMetaHumanCoreTechLib, Error,
				"Resource archive '{Archive}': entry '{Path}' (offset {Offset}, size {Size}) lies outside the {PayloadSize} byte payload; skipping it",
				GetPathName(), Entry.Path, Entry.Offset, Entry.Size, PayloadSize);
			continue;
		}

		RangesByPath.Add(Entry.Path, { Entry.Offset, Entry.Size });
	}

	return MakeShared<FBulkDataResourceArchive>(*this, MoveTemp(RangesByPath));
}

bool UMetaHumanResourceArchiveData::ReadPayloadRange(int64 InOffset, TArrayView64<uint8> OutData) const
{
	FScopeLock Lock(&PayloadLock);

	const int64 Size = OutData.Num();
	if (Size == 0)
	{
		return true;
	}

	// Guards the copy below against a table of contents that does not match the payload.
	if (InOffset < 0 || InOffset > Payload.GetBulkDataSize() - Size)
	{
		UE_LOGFMT(LogMetaHumanCoreTechLib, Error,
			"Resource archive '{Archive}': range {Offset}+{Size} is outside the {PayloadSize} byte payload",
			GetPathName(), InOffset, Size, Payload.GetBulkDataSize());
		return false;
	}

	// In memory, e.g. right after an ingest: there is no saved chunk to stream from yet, so copy from memory.
	if (Payload.IsBulkDataLoaded())
	{
		const uint8* PayloadBytes = static_cast<const uint8*>(Payload.LockReadOnly());
		if (PayloadBytes)
		{
			FMemory::Memcpy(OutData.GetData(), PayloadBytes + InOffset, Size);
		}
		Payload.Unlock();

		return PayloadBytes != nullptr;
	}

	// Loaded from disk: read only this file's bytes rather than loading the whole payload.
	FBulkDataIoCompletionCallback* NoCallback = nullptr;
	const TUniquePtr<IBulkDataIORequest> Request(Payload.CreateStreamingRequest(InOffset, Size, AIOP_Normal, NoCallback, OutData.GetData()));

	// GetSize() reports -1 unless the read succeeded.
	if (Request.IsValid() && Request->WaitCompletion() && Request->GetSize() == Size)
	{
		return true;
	}

	// Not retried through LockReadOnly: it reads the same chunk, so it would fail the same way.
	UE_LOGFMT(LogMetaHumanCoreTechLib, Error,
		"Resource archive '{Archive}': failed to read {Size} bytes at offset {Offset} from the payload",
		GetPathName(), Size, InOffset);
	return false;
}

void UMetaHumanResourceArchiveData::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	FScopeLock Lock(&PayloadLock);

	if (Ar.IsSaving())
	{
		// Ranged reads index raw bytes in a payload that is not loaded with the export.
		Payload.SetBulkDataFlags(BULKDATA_Force_NOT_InlinePayload);
		Payload.ClearBulkDataFlags(BULKDATA_SerializeCompressed);
	}

	Payload.Serialize(Ar, this);
}

#if WITH_EDITOR
namespace UE::MetaHuman::Private
{
	/** Shows a directory picker that starts in, and then remembers, the editor's last directory of InKind. */
	bool PickDirectory(const TCHAR* InTitle, ELastDirectory::Type InKind, FString& OutDirectory)
	{
		IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
		if (!DesktopPlatform)
		{
			return false;
		}

		const bool bIsPicked = DesktopPlatform->OpenDirectoryDialog(
			FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
			InTitle,
			FEditorDirectories::Get().GetLastDirectory(InKind),
			OutDirectory);

		if (bIsPicked)
		{
			FEditorDirectories::Get().SetLastDirectory(InKind, OutDirectory);
		}

		return bIsPicked;
	}
}

void UMetaHumanResourceArchiveData::PickAndIngestDirectory()
{
	// Cancelling the dialog leaves the contents as they are.
	FString Directory;
	if (UE::MetaHuman::Private::PickDirectory(TEXT("Choose the directory to ingest"), ELastDirectory::GENERIC_IMPORT, Directory))
	{
		IngestDirectory(Directory);
	}
}

void UMetaHumanResourceArchiveData::PickAndUnpackToDirectory() const
{
	FString Directory;
	if (UE::MetaHuman::Private::PickDirectory(TEXT("Choose the directory to unpack into"), ELastDirectory::GENERIC_EXPORT, Directory))
	{
		UnpackToDirectory(Directory);
	}
}

bool UMetaHumanResourceArchiveData::UnpackToDirectory(const FString& InDirectory) const
{
	// Checked before resolving: an empty path would resolve to the working directory.
	if (InDirectory.IsEmpty())
	{
		UE_LOGFMT(LogMetaHumanCoreTechLib, Error, "Resource archive '{Archive}': cannot unpack to an empty directory path", GetPathName());
		return false;
	}

	FString Root = FPaths::ConvertRelativePathToFull(InDirectory);
	FPaths::NormalizeDirectoryName(Root);

	// Read through the archive interface, so unpacking sees exactly what a mount serves and skips invalid entries.
	const TSharedRef<IMetaHumanResourceArchive> Archive = CreateArchive();
	TArray<FString> FileNames = Archive->GetFileNames();
	if (FileNames.IsEmpty())
	{
		UE_LOGFMT(LogMetaHumanCoreTechLib, Error, "Resource archive '{Archive}': holds no files to unpack", GetPathName());
		return false;
	}

	FileNames.Sort();

	// Reused across files: one allocation sized to the largest file rather than one per file.
	TArray64<uint8> Buffer;
	int64 TotalSize = 0;

	for (const FString& FileName : FileNames)
	{
		// Entry paths come from the saved asset, so reject any that would land outside the chosen directory.
		FString TargetPath = FPaths::Combine(Root, FileName);
		FPaths::NormalizeFilename(TargetPath);
		if (!FPaths::CollapseRelativeDirectories(TargetPath) || !FPaths::IsUnderDirectory(TargetPath, Root))
		{
			UE_LOGFMT(LogMetaHumanCoreTechLib, Error,
				"Resource archive '{Archive}': entry '{File}' would unpack outside '{Directory}'", GetPathName(), FileName, Root);
			return false;
		}

		const int64 Size = Archive->GetFileSize(FileName);
		Buffer.SetNumUninitialized(Size, EAllowShrinking::No);
		if (!Archive->ReadFile(FileName, Buffer))
		{
			UE_LOGFMT(LogMetaHumanCoreTechLib, Error, "Resource archive '{Archive}': failed to read '{File}'", GetPathName(), FileName);
			return false;
		}

		if (!FFileHelper::SaveArrayToFile(Buffer, *TargetPath))
		{
			UE_LOGFMT(LogMetaHumanCoreTechLib, Error, "Resource archive '{Archive}': failed to write '{File}'", GetPathName(), TargetPath);
			return false;
		}

		TotalSize += Size;
	}

	UE_LOGFMT(LogMetaHumanCoreTechLib, Log,
		"Resource archive '{Archive}': unpacked {NumFiles} files ({Size} bytes) to '{Directory}'",
		GetPathName(), FileNames.Num(), TotalSize, Root);
	return true;
}

void UMetaHumanResourceArchiveData::ClearContents()
{
	{
		FScopeLock Lock(&PayloadLock);

		// Frees the payload without loading it from disk first.
		Payload.RemoveBulkData();
		Entries.Reset();
	}

	MarkPackageDirty();

	UE_LOGFMT(LogMetaHumanCoreTechLib, Log, "Resource archive '{Archive}': cleared", GetPathName());
}

bool UMetaHumanResourceArchiveData::IngestDirectory(const FString& InDirectory)
{
	// Checked before resolving: an empty path would resolve to the working directory and ingest everything under it.
	if (InDirectory.IsEmpty())
	{
		UE_LOGFMT(LogMetaHumanCoreTechLib, Error, "Resource archive '{Archive}': cannot ingest an empty directory path", GetPathName());
		return false;
	}

	FString Root = FPaths::ConvertRelativePathToFull(InDirectory);
	FPaths::NormalizeDirectoryName(Root);

	if (!IFileManager::Get().DirectoryExists(*Root))
	{
		UE_LOGFMT(LogMetaHumanCoreTechLib, Error,
			"Resource archive '{Archive}': cannot ingest '{Directory}', the directory does not exist", GetPathName(), InDirectory);
		return false;
	}

	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), /*Files=*/ true, /*Directories=*/ false);

	if (Files.IsEmpty())
	{
		UE_LOGFMT(LogMetaHumanCoreTechLib, Error,
			"Resource archive '{Archive}': cannot ingest '{Directory}', the directory contains no files", GetPathName(), InDirectory);
		return false;
	}

	// Sorted so ingesting the same files always produces the same asset.
	Files.Sort();

	// Lay out the table and open every file before touching the payload, so that the likely failures (a bad
	// directory, a locked or oversized file) leave the current contents intact.
	TArray<FMetaHumanResourceArchiveEntry> NewEntries;
	NewEntries.Reserve(Files.Num());
	TArray<TUniquePtr<FArchive>> Readers;
	Readers.Reserve(Files.Num());
	int64 PayloadSize = 0;

	for (const FString& File : Files)
	{
		FString RelativePath = File;
		FPaths::NormalizeFilename(RelativePath);
		if (!RelativePath.RemoveFromStart(Root + TEXT("/")))
		{
			UE_LOGFMT(LogMetaHumanCoreTechLib, Error,
				"Resource archive '{Archive}': found '{File}' outside the ingested directory '{Directory}'", GetPathName(), File, Root);
			return false;
		}

		TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*File));
		if (!Reader.IsValid())
		{
			UE_LOGFMT(LogMetaHumanCoreTechLib, Error, "Resource archive '{Archive}': failed to open '{File}'", GetPathName(), File);
			return false;
		}

		FMetaHumanResourceArchiveEntry& Entry = NewEntries.AddDefaulted_GetRef();
		Entry.Path = MoveTemp(RelativePath);
		Entry.Offset = PayloadSize;
		Entry.Size = Reader->TotalSize();
		PayloadSize += Entry.Size;

		// Keeps the payload within FByteBulkData's 32-bit size path.
		if (PayloadSize > MAX_int32)
		{
			UE_LOGFMT(LogMetaHumanCoreTechLib, Error,
				"Resource archive '{Archive}': '{Directory}' holds over 2 GB of files, the archive limit", GetPathName(), Root);
			return false;
		}

		Readers.Add(MoveTemp(Reader));
	}

	{
		FScopeLock Lock(&PayloadLock);

		// Files are read straight into the payload, so only one copy of the data is ever in memory. Removing first
		// frees the old contents and stops Lock() from loading them from disk only to be overwritten.
		Payload.RemoveBulkData();
		Payload.Lock(LOCK_READ_WRITE);
		ON_SCOPE_EXIT
		{
			Payload.Unlock();
		};
		uint8* PayloadBytes = Payload.Realloc(PayloadSize);

		bool bIsRead = true;
		for (int32 Index = 0; Index < NewEntries.Num() && bIsRead; ++Index)
		{
			FArchive& Reader = *Readers[Index];
			Reader.Serialize(PayloadBytes + NewEntries[Index].Offset, NewEntries[Index].Size);
			bIsRead = !Reader.IsError() && Reader.Close();
			if (!bIsRead)
			{
				UE_LOGFMT(LogMetaHumanCoreTechLib, Error,
					"Resource archive '{Archive}': failed to read '{File}'; the archive is now empty", GetPathName(), Files[Index]);
			}
		}

		if (!bIsRead)
		{
			// The old contents are already overwritten, so publish nothing rather than a partial payload.
			Payload.Realloc(0);
			NewEntries.Reset();
		}

		Entries = MoveTemp(NewEntries);
	}

	MarkPackageDirty();

	if (Entries.IsEmpty())
	{
		return false;
	}

	UE_LOGFMT(LogMetaHumanCoreTechLib, Log,
		"Resource archive '{Archive}': ingested {NumFiles} files ({Size} bytes) from '{Directory}'",
		GetPathName(), Entries.Num(), PayloadSize, Root);
	return true;
}
#endif
