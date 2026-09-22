// Copyright Epic Games, Inc. All Rights Reserved.

#include "FileSystemToolset.h"
#include "FileSystemToolsetAsync.h"
#include "FileSystemToolsetUtils.h"

#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Base64.h"
#include "Misc/Guid.h"
#include "Misc/MountPoint.h"
#include "Misc/PackageName.h"
#include "Misc/PathViews.h"
#include "Misc/Paths.h"
#include "SourceControlHelpers.h"
#include "Serialization/Archive.h"
#include "ToolsetRegistry/RaiseScriptError.h"

#if WITH_EDITOR
#include "ToolsetRegistry/ToolsetLibrary.h"
#endif

#if PLATFORM_UNIX || PLATFORM_MAC
#include <sys/stat.h>
#endif

namespace UE::FileSystemToolset::Private
{
	thread_local const FString* CurrentWorkingDirectory = nullptr;
}

namespace UE::FileSystemToolset
{
	FScopedWorkingDirectory::FScopedWorkingDirectory(const FString& WorkingDirectory) : ScopedWorkingDirectory(WorkingDirectory), PreviousWorkingDirectory(UE::FileSystemToolset::Private::CurrentWorkingDirectory)
	{
		UE::FileSystemToolset::Private::CurrentWorkingDirectory = &ScopedWorkingDirectory;
	}

	FScopedWorkingDirectory::~FScopedWorkingDirectory()
	{
		UE::FileSystemToolset::Private::CurrentWorkingDirectory = PreviousWorkingDirectory;
	}

}

namespace UE::FileSystemToolset::Private
{
	FString GetWorkingDirectory()
	{
		return CurrentWorkingDirectory && !CurrentWorkingDirectory->IsEmpty() ? *CurrentWorkingDirectory : FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	}

	bool IsSymbolicLinkOrJunction(const FString& Path)
	{
#if PLATFORM_UNIX || PLATFORM_MAC
		struct stat FileInfo;
		return lstat(TCHAR_TO_UTF8(*Path), &FileInfo) == 0 && S_ISLNK(FileInfo.st_mode);
#else
		return IFileManager::Get().IsSymlink(*Path);
#endif
	}

	bool ContainsSymbolicLinkOrJunction(const FString& RootDirectory, const FString& FullPath)
	{
		FString RelativePath = FullPath;
		FString RelativeRoot = RootDirectory;
		FPaths::NormalizeDirectoryName(RelativeRoot);
		RelativeRoot += TEXT("/");
		if (!FPaths::MakePathRelativeTo(RelativePath, *RelativeRoot))
		{
			return true;
		}
		TArray<FString> PathComponents;
		RelativePath.ParseIntoArray(PathComponents, TEXT("/"), true);
		FString CurrentPath = RootDirectory;
		for (const FString& PathComponent : PathComponents)
		{
			CurrentPath = FPaths::Combine(CurrentPath, PathComponent);
			if (IsSymbolicLinkOrJunction(CurrentPath))
			{
				return true;
			}
		}
		return false;
	}

	bool TryResolvePath(const FString& Path, bool bRequireWritable, FString& OutFullPath)
	{
		if (Path.IsEmpty())
		{
			RaiseFileSystemError(TEXT("Path must not be empty."));
			return false;
		}

		FString NormalizedPath = Path.Replace(TEXT("\\"), TEXT("/"));
		if (NormalizedPath.StartsWith(TEXT("file://"), ESearchCase::IgnoreCase))
		{
			FString NativePath = NormalizedPath.Mid(7);
#if PLATFORM_WINDOWS
			if (NativePath.Len() >= 3 && NativePath[0] == TEXT('/') && FChar::IsAlpha(NativePath[1]) && NativePath[2] == TEXT(':'))
			{
				NativePath.RightChopInline(1);
			}
#endif
			if (NativePath.IsEmpty() || FPaths::IsRelative(NativePath))
			{
				RaiseFileSystemError(FString::Printf(TEXT("File URI '%s' must contain an absolute native path."), *Path));
				return false;
			}
			OutFullPath = FPaths::ConvertRelativePathToFull(NativePath);
			return true;
		}
		if (NormalizedPath.Equals(TEXT("/Saved"), ESearchCase::IgnoreCase) || NormalizedPath.StartsWith(TEXT("/Saved/"), ESearchCase::IgnoreCase))
		{
			const FString SavedDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
			OutFullPath = NormalizedPath.Len() == 6 ? SavedDirectory : FPaths::ConvertRelativePathToFull(SavedDirectory, NormalizedPath.Mid(7));
			if (!FPaths::IsUnderDirectory(OutFullPath, SavedDirectory) && !FPaths::IsSamePath(OutFullPath, SavedDirectory))
			{
				RaiseFileSystemError(FString::Printf(TEXT("Path '%s' escapes the project Saved directory."), *Path));
				return false;
			}
			if (!FPaths::IsSamePath(OutFullPath, SavedDirectory) && ContainsSymbolicLinkOrJunction(SavedDirectory, OutFullPath))
			{
				RaiseFileSystemError(FString::Printf(TEXT("Path '%s' contains a symbolic link or junction."), *Path));
				return false;
			}
			return true;
		}

		if (NormalizedPath.StartsWith(TEXT("/")))
		{
			const FStringView PluginPath = FStringView(NormalizedPath).RightChop(1);
			FStringView PluginName;
			FStringView RelativePath;
			FPathViews::SplitFirstComponent(PluginPath, PluginName, RelativePath);
			const TSharedPtr<IPlugin> Plugin = PluginName.IsEmpty() ? nullptr : IPluginManager::Get().FindPlugin(PluginName);
			if (Plugin)
			{
				const FString PluginDirectory = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir());
				const FString PluginFullPath = RelativePath.IsEmpty() ? PluginDirectory : FPaths::ConvertRelativePathToFull(PluginDirectory, FString(RelativePath));
				if (!FPaths::IsSamePath(PluginFullPath, PluginDirectory) && !FPaths::IsUnderDirectory(PluginFullPath, PluginDirectory))
				{
					RaiseFileSystemError(FString::Printf(TEXT("Plugin path '%s' escapes its plugin directory."), *Path));
					return false;
				}
				if (!Plugin->IsMounted())
				{
					if (ContainsSymbolicLinkOrJunction(PluginDirectory, PluginFullPath))
					{
						RaiseFileSystemError(FString::Printf(TEXT("Plugin path '%s' contains a symbolic link or junction."), *Path));
						return false;
					}
					OutFullPath = PluginFullPath;
					return true;
				}
			}
		}

#if WITH_EDITOR
		NormalizedPath = UToolsetLibrary::ResolveAssetPath(NormalizedPath);
#endif

		const TRefCountPtr<UE::PackageName::IMountPoint> MountPoint = NormalizedPath.StartsWith(TEXT("/")) ? FPackageName::FindMountPointByChildLongPackageName(NormalizedPath) : nullptr;
		if (MountPoint && MountPoint->IsMounted())
		{
			FString PackageFilename;
			if (!FPackageName::TryConvertLongPackageNameToFilename(NormalizedPath, PackageFilename))
			{
				RaiseFileSystemError(FString::Printf(TEXT("Unreal virtual path '%s' is invalid."), *Path));
				return false;
			}
			const FString MountDirectory = FPaths::ConvertRelativePathToFull(FString(MountPoint->GetLocalPathAbsolute()));
			OutFullPath = FPaths::ConvertRelativePathToFull(PackageFilename);
			if (!FPaths::IsSamePath(OutFullPath, MountDirectory) && !FPaths::IsUnderDirectory(OutFullPath, MountDirectory))
			{
				RaiseFileSystemError(FString::Printf(TEXT("Unreal virtual path '%s' escapes its mount point."), *Path));
				return false;
			}
			if (ContainsSymbolicLinkOrJunction(MountDirectory, OutFullPath))
			{
				RaiseFileSystemError(FString::Printf(TEXT("Unreal virtual path '%s' contains a symbolic link or junction."), *Path));
				return false;
			}
#if WITH_EDITOR
			if (!UToolsetLibrary::IsPathVisible(NormalizedPath))
			{
				RaiseFileSystemError(FString::Printf(TEXT("Asset or folder does not exist: %s"), *NormalizedPath));
				return false;
			}
			if (!UToolsetLibrary::ValidateAssetPath(NormalizedPath, bRequireWritable))
			{
				return false;
			}
#endif
			return true;
		}

		OutFullPath = FPaths::IsRelative(Path) ? FPaths::ConvertRelativePathToFull(GetWorkingDirectory(), Path) : FPaths::ConvertRelativePathToFull(Path);
		return true;
	}

	bool TryPrepareFileForWrite(const FString& FullPath, FString& OutError)
	{
		OutError.Reset();
		if (!IFileManager::Get().IsReadOnly(*FullPath))
		{
			return true;
		}
		if (USourceControlHelpers::CheckOutFile(FullPath, true))
		{
			return true;
		}
		OutError = FString::Printf(TEXT("File '%s' is read-only and could not be checked out."), *FullPath);
		return false;
	}

	bool MoveTemporaryFile(const FString& FullPath, const FString& TemporaryPath, bool bFileExists, FString& OutError)
	{
		IFileManager& FileManager = IFileManager::Get();
		if (!bFileExists)
		{
			if (FileManager.Move(*FullPath, *TemporaryPath, false, false, false, true))
			{
				return true;
			}
			OutError = FString::Printf(TEXT("Could not write '%s'."), *FullPath);
			return false;
		}

#if PLATFORM_UNIX || PLATFORM_MAC
		struct stat OriginalFileInfo;
		if (stat(TCHAR_TO_UTF8(*FullPath), &OriginalFileInfo) != 0 || chmod(TCHAR_TO_UTF8(*TemporaryPath), OriginalFileInfo.st_mode & 07777) != 0)
		{
			OutError = FString::Printf(TEXT("Could not preserve the permissions of '%s'."), *FullPath);
			return false;
		}
#endif
		const FString BackupPath = FPaths::Combine(FPaths::GetPath(FullPath), FString::Printf(TEXT("%s.%s.backup"), *FPaths::GetCleanFilename(FullPath), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		if (!FileManager.Move(*BackupPath, *FullPath, false, false, false, true))
		{
			OutError = FString::Printf(TEXT("Could not prepare '%s' for replacement."), *FullPath);
			return false;
		}
		if (FileManager.Move(*FullPath, *TemporaryPath, false, false, false, true))
		{
			FileManager.Delete(*BackupPath, false, true, true);
			return true;
		}
		if (!FileManager.Move(*FullPath, *BackupPath, false, false, false, true))
		{
			OutError = FString::Printf(TEXT("Could not replace '%s'. Its original content remains at '%s'."), *FullPath, *BackupPath);
			return false;
		}
		OutError = FString::Printf(TEXT("Could not replace '%s'."), *FullPath);
		return false;
	}

	FString MakeDirectoryEntryPath(const FString& DirectoryPath, const FString& EntryName)
	{
		FString Result = DirectoryPath.Replace(TEXT("\\"), TEXT("/"));
		while (Result.Len() > 1 && !Result.Equals(TEXT("file:///"), ESearchCase::IgnoreCase) && Result.EndsWith(TEXT("/"), ESearchCase::CaseSensitive))
		{
			Result.LeftChopInline(1);
		}
		return Result.EndsWith(TEXT("/"), ESearchCase::CaseSensitive) ? Result + EntryName : Result + TEXT("/") + EntryName;
	}

	void RaiseFileSystemError(const FString& Message)
	{
		UE::ToolsetRegistry::RaiseScriptError(FString::Printf(TEXT("FileSystemToolset: %s"), *Message));
	}

	void SetAsyncError(UAsyncFunctionResult& Result, const FString& Message)
	{
		Result.SetError(FString::Printf(TEXT("FileSystemToolset: %s"), *Message));
	}

	bool TryReadImageFile(const FString& FullPath, TFunctionRef<bool()> IsCancellationRequested, FToolsetImage& OutImage, FString& OutError)
	{
		TUniquePtr<FArchive> Archive(IFileManager::Get().CreateFileReader(*FullPath));
		if (!Archive)
		{
			OutError = FString::Printf(TEXT("Could not read '%s'."), *FullPath);
			return false;
		}
		const int64 FileSize = Archive->TotalSize();
		if (FileSize < 0)
		{
			OutError = FString::Printf(TEXT("Could not read '%s'."), *FullPath);
			return false;
		}
		if (FileSize > MaximumImageFileBytes)
		{
			OutError = FString::Printf(TEXT("Image file '%s' exceeds 64 MiB."), *FullPath);
			return false;
		}
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(static_cast<int32>(FileSize));
		int64 BytesRead = 0;
		while (BytesRead < FileSize)
		{
			if (IsCancellationRequested())
			{
				OutError = TEXT("Image read was canceled.");
				return false;
			}
			const int64 BytesToRead = FMath::Min<int64>(FileReadBufferBytes, FileSize - BytesRead);
			Archive->Serialize(Bytes.GetData() + BytesRead, BytesToRead);
			if (Archive->IsError())
			{
				OutError = FString::Printf(TEXT("Could not read '%s'."), *FullPath);
				return false;
			}
			BytesRead += BytesToRead;
		}
		if (IsCancellationRequested())
		{
			OutError = TEXT("Image read was canceled.");
			return false;
		}
		if (Bytes.Num() >= 8 && FMemory::Memcmp(Bytes.GetData(), "\x89PNG\r\n\x1a\n", 8) == 0)
		{
			OutImage.MimeType = TEXT("image/png");
		}
		else if (Bytes.Num() >= 3 && Bytes[0] == 0xff && Bytes[1] == 0xd8 && Bytes[2] == 0xff)
		{
			OutImage.MimeType = TEXT("image/jpeg");
		}
		else if (Bytes.Num() >= 6 && (FMemory::Memcmp(Bytes.GetData(), "GIF87a", 6) == 0 || FMemory::Memcmp(Bytes.GetData(), "GIF89a", 6) == 0))
		{
			OutImage.MimeType = TEXT("image/gif");
		}
		else if (Bytes.Num() >= 2 && Bytes[0] == 'B' && Bytes[1] == 'M')
		{
			OutImage.MimeType = TEXT("image/bmp");
		}
		else if (Bytes.Num() >= 12 && FMemory::Memcmp(Bytes.GetData(), "RIFF", 4) == 0 && FMemory::Memcmp(Bytes.GetData() + 8, "WEBP", 4) == 0)
		{
			OutImage.MimeType = TEXT("image/webp");
		}
		if (OutImage.MimeType.IsEmpty())
		{
			OutError = FString::Printf(TEXT("File '%s' is not a PNG, JPEG, GIF, BMP, or WebP image."), *FullPath);
			return false;
		}
		OutImage.Data = FBase64::Encode(Bytes);
		return true;
	}

	bool TryListDirectory(const FString& Path, const FString& FullPath, TFunctionRef<bool()> IsCancellationRequested, TArray<FFileSystemEntry>& Entries, FString& OutError)
	{
		IFileManager& FileManager = IFileManager::Get();
		if (!FileManager.DirectoryExists(*FullPath))
		{
			OutError = FString::Printf(TEXT("Directory '%s' does not exist."), *FullPath);
			return false;
		}
		FString FailedEntryPath;
		bool bEntryLimitExceeded = false;
		bool bCanceled = false;
		auto VisitEntry = [&Entries, &FailedEntryPath, &Path, IsCancellationRequested, &bEntryLimitExceeded, &bCanceled](const TCHAR* EntryPath, const FFileStatData& FileStatData)
		{
			if (IsCancellationRequested())
			{
				bCanceled = true;
				return false;
			}
			if (Entries.Num() >= MaximumScannedDirectoryEntryCount)
			{
				bEntryLimitExceeded = true;
				return false;
			}
			const int64 FileSize = FileStatData.bIsDirectory ? 0 : FileStatData.FileSize;
			if (!FileStatData.bIsValid || FileSize < 0)
			{
				FailedEntryPath = EntryPath;
				return false;
			}
			FFileSystemEntry& Entry = Entries.AddDefaulted_GetRef();
			Entry.Name = FPaths::GetCleanFilename(EntryPath);
			Entry.Path = MakeDirectoryEntryPath(Path, Entry.Name);
			Entry.bIsDirectory = FileStatData.bIsDirectory;
			Entry.Size = FileSize;
			return true;
		};
#if PLATFORM_WINDOWS
		const bool bTraversalSucceeded = FileManager.IterateDirectoryStat(*FullPath, VisitEntry);
#else
		// Unix stat iteration skips unreadable entries, so query metadata separately to report failures.
		const bool bTraversalSucceeded = FileManager.IterateDirectory(*FullPath, [&FileManager, &VisitEntry](const TCHAR* EntryPath, bool) { return VisitEntry(EntryPath, FileManager.GetStatData(EntryPath)); });
#endif
		if (bCanceled)
		{
			OutError = TEXT("Directory listing was canceled.");
			return false;
		}
		if (bEntryLimitExceeded)
		{
			OutError = FString::Printf(TEXT("Directory '%s' contains more than %d entries."), *FullPath, MaximumScannedDirectoryEntryCount);
			return false;
		}
		if (!FailedEntryPath.IsEmpty())
		{
			OutError = FString::Printf(TEXT("Could not read metadata for '%s'."), *FailedEntryPath);
			return false;
		}
		if (!bTraversalSucceeded)
		{
			OutError = FString::Printf(TEXT("Could not list directory '%s'."), *FullPath);
			return false;
		}

		return true;
	}

}

bool UToolCallAsyncResultFileSystemTextRead::SetValue(const FFileSystemTextReadResult& InValue)
{
	return MaybeBroadcastSuccessfulCompletion(FFileSystemTextReadResult(InValue), Value);
}

bool UToolCallAsyncResultFileSystemDirectoryList::SetValue(const FFileSystemDirectoryListResult& InValue)
{
	return MaybeBroadcastSuccessfulCompletion(FFileSystemDirectoryListResult(InValue), Value);
}

TArray<FName> UFileSystemToolset::GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	if (!Provider->IsRestricted())
	{
		return {};
	}

	// Native paths bypass asset permissions, including for read-only tools.
	return {
		GET_FUNCTION_NAME_CHECKED(UFileSystemToolset, ResolvePath),
		GET_FUNCTION_NAME_CHECKED(UFileSystemToolset, ReadTextFile),
		GET_FUNCTION_NAME_CHECKED(UFileSystemToolset, ReadImageFile),
		GET_FUNCTION_NAME_CHECKED(UFileSystemToolset, ListDirectory),
		GET_FUNCTION_NAME_CHECKED(UFileSystemToolset, WriteTextFile),
		GET_FUNCTION_NAME_CHECKED(UFileSystemToolset, EditTextByAnchor),
		GET_FUNCTION_NAME_CHECKED(UFileSystemToolset, EditTextByLineRange),
		GET_FUNCTION_NAME_CHECKED(UFileSystemToolset, DownloadUrl),
		GET_FUNCTION_NAME_CHECKED(UFileSystemToolset, DeleteFile),
		GET_FUNCTION_NAME_CHECKED(UFileSystemToolset, CreateDirectory)
	};
}

FString UFileSystemToolset::ResolvePath(const FString& Path)
{
	FString FullPath;
	if (!UE::FileSystemToolset::Private::TryResolvePath(Path, false, FullPath))
	{
		return {};
	}
	return FullPath;
}

UToolCallAsyncResultImage* UFileSystemToolset::ReadImageFile(const FString& Path)
{
	UToolCallAsyncResultImage* Result = NewObject<UToolCallAsyncResultImage>();
	FString FullPath;
	if (!UE::FileSystemToolset::Private::TryResolvePath(Path, false, FullPath))
	{
		Result->SetError(TEXT("FileSystemToolset: Path is invalid."));
		return Result;
	}
	TSharedPtr<UE::FileSystemToolset::Private::FTrackedAsyncWork, ESPMode::ThreadSafe> Work = UE::FileSystemToolset::Private::BeginTrackedAsyncWork();
	if (!Work.IsValid())
	{
		Result->SetError(TEXT("FileSystemToolset: File system work is shutting down."));
		return Result;
	}
	TSharedRef<TStrongObjectPtr<UToolCallAsyncResultImage>, ESPMode::ThreadSafe> StrongResult = MakeShared<TStrongObjectPtr<UToolCallAsyncResultImage>, ESPMode::ThreadSafe>(Result);
	Async(EAsyncExecution::ThreadPool, [FullPath = MoveTemp(FullPath), StrongResult, Work = MoveTemp(Work)]()
	{
		FToolsetImage Image;
		FString Error;
		const bool bSucceeded = UE::FileSystemToolset::Private::TryReadImageFile(FullPath, [StrongResult, Work]() { return (*StrongResult)->IsCanceled() || Work->IsCancellationRequested(); }, Image, Error);
		AsyncTask(ENamedThreads::GameThread, [StrongResult, Work, Image = MoveTemp(Image), Error = MoveTemp(Error), bSucceeded]() mutable
		{
			if ((*StrongResult)->IsCanceled() || Work->IsCancellationRequested())
			{
				UE::FileSystemToolset::Private::SetAsyncError(**StrongResult, TEXT("Image read was canceled."));
			}
			else if (bSucceeded)
			{
				(*StrongResult)->SetValue(Image);
			}
			else
			{
				UE::FileSystemToolset::Private::SetAsyncError(**StrongResult, Error);
			}
		});
	});
	return Result;
}

UToolCallAsyncResultFileSystemDirectoryList* UFileSystemToolset::ListDirectory(const FString& Path, int32 FirstEntry, int32 MaximumEntries)
{
	UToolCallAsyncResultFileSystemDirectoryList* Result = NewObject<UToolCallAsyncResultFileSystemDirectoryList>();
	if (FirstEntry < 1)
	{
		Result->SetError(TEXT("FileSystemToolset: FirstEntry must be at least 1."));
		return Result;
	}
	if (MaximumEntries < 1 || MaximumEntries > UE::FileSystemToolset::Private::MaximumListedEntryCount)
	{
		Result->SetError(FString::Printf(TEXT("FileSystemToolset: MaximumEntries must be from 1 through %d."), UE::FileSystemToolset::Private::MaximumListedEntryCount));
		return Result;
	}
	FString FullPath;
	if (!UE::FileSystemToolset::Private::TryResolvePath(Path, false, FullPath))
	{
		Result->SetError(TEXT("FileSystemToolset: Path is invalid."));
		return Result;
	}
	TSharedPtr<UE::FileSystemToolset::Private::FTrackedAsyncWork, ESPMode::ThreadSafe> Work = UE::FileSystemToolset::Private::BeginTrackedAsyncWork();
	if (!Work.IsValid())
	{
		Result->SetError(TEXT("FileSystemToolset: File system work is shutting down."));
		return Result;
	}
	TSharedRef<TStrongObjectPtr<UToolCallAsyncResultFileSystemDirectoryList>, ESPMode::ThreadSafe> StrongResult = MakeShared<TStrongObjectPtr<UToolCallAsyncResultFileSystemDirectoryList>, ESPMode::ThreadSafe>(Result);
	Async(EAsyncExecution::ThreadPool, [Path, FullPath = MoveTemp(FullPath), FirstEntry, MaximumEntries, StrongResult, Work = MoveTemp(Work)]()
	{
		TArray<FFileSystemEntry> Entries;
		FString Error;
		const bool bSucceeded = UE::FileSystemToolset::Private::TryListDirectory(Path, FullPath, [StrongResult, Work]() { return (*StrongResult)->IsCanceled() || Work->IsCancellationRequested(); }, Entries, Error);
		AsyncTask(ENamedThreads::GameThread, [Path, FirstEntry, MaximumEntries, StrongResult, Work, Entries = MoveTemp(Entries), Error = MoveTemp(Error), bSucceeded]() mutable
		{
			if ((*StrongResult)->IsCanceled() || Work->IsCancellationRequested())
			{
				UE::FileSystemToolset::Private::SetAsyncError(**StrongResult, TEXT("Directory listing was canceled."));
			}
			else if (bSucceeded)
			{
#if WITH_EDITOR
				const FString NormalizedPath = Path.Replace(TEXT("\\"), TEXT("/"));
				const TRefCountPtr<UE::PackageName::IMountPoint> MountPoint = NormalizedPath.StartsWith(TEXT("/")) ? FPackageName::FindMountPointByChildLongPackageName(NormalizedPath) : nullptr;
				if (MountPoint && MountPoint->IsMounted())
				{
					Entries.RemoveAll([](const FFileSystemEntry& Entry) { return !UToolsetLibrary::IsPathVisible(Entry.Path); });
				}
#endif
				Entries.Sort([](const FFileSystemEntry& Left, const FFileSystemEntry& Right) { return Left.Path < Right.Path; });
				FFileSystemDirectoryListResult DirectoryList;
				const int32 FirstEntryIndex = FirstEntry - 1;
				if (Entries.IsValidIndex(FirstEntryIndex))
				{
					const int32 ReturnedEntryCount = FMath::Min(MaximumEntries, Entries.Num() - FirstEntryIndex);
					DirectoryList.Entries.Append(Entries.GetData() + FirstEntryIndex, ReturnedEntryCount);
					DirectoryList.FirstEntry = FirstEntry;
					DirectoryList.LastEntry = FirstEntry + ReturnedEntryCount - 1;
					DirectoryList.bTruncated = DirectoryList.LastEntry < Entries.Num();
				}
				(*StrongResult)->SetValue(DirectoryList);
			}
			else
			{
				UE::FileSystemToolset::Private::SetAsyncError(**StrongResult, Error);
			}
		});
	});
	return Result;
}

bool UFileSystemToolset::DeleteFile(const FString& Path)
{
	FString FullPath;
	if (!UE::FileSystemToolset::Private::TryResolvePath(Path, true, FullPath))
	{
		return false;
	}
	IFileManager& FileManager = IFileManager::Get();
	// Refused rather than removed: a caller that meant one file must not lose a tree to a typo.
	if (FileManager.DirectoryExists(*FullPath))
	{
		UE::FileSystemToolset::Private::RaiseFileSystemError(FString::Printf(TEXT("'%s' is a directory, and this tool deletes files only."), *FullPath));
		return false;
	}
	if (!FileManager.FileExists(*FullPath))
	{
		UE::FileSystemToolset::Private::RaiseFileSystemError(FString::Printf(TEXT("File '%s' does not exist."), *FullPath));
		return false;
	}
	const bool bDeleted = USourceControlHelpers::IsAvailable() ? USourceControlHelpers::MarkFileForDelete(FullPath, true) : FileManager.Delete(*FullPath);
	if (!bDeleted)
	{
		UE::FileSystemToolset::Private::RaiseFileSystemError(FString::Printf(TEXT("Could not delete '%s'."), *FullPath));
		return false;
	}
	return true;
}

bool UFileSystemToolset::CreateDirectory(const FString& Path)
{
	FString FullPath;
	if (!UE::FileSystemToolset::Private::TryResolvePath(Path, true, FullPath))
	{
		return false;
	}
	IFileManager& FileManager = IFileManager::Get();
	if (FileManager.DirectoryExists(*FullPath))
	{
		return true;
	}
	if (!FileManager.MakeDirectory(*FullPath, /*Tree*/ true))
	{
		UE::FileSystemToolset::Private::RaiseFileSystemError(FString::Printf(TEXT("Could not create directory '%s'."), *FullPath));
		return false;
	}
	return true;
}
