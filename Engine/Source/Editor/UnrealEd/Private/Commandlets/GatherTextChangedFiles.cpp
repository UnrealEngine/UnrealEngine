// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GatherTextChangedFiles.h"

#include "Containers/Set.h"
#include "LocalizationSourceControlUtil.h"
#include "Misc/Paths.h"

namespace UE::GatherText
{
	bool GetChangedFiles(const FLocalizationSCC& InSourceControlInfo, const FString& InBaseRevision, const FString& InTargetRevision, const TArray<FString>& InFiles, TArray<FGetChangedFiles::FChangedFile>& OutChangedFiles, FText& OutError)
	{
		OutChangedFiles.Reset();

		// Nothing to check (and revision control would list the whole workspace if given no folders)
		if (InFiles.IsEmpty())
		{
			return true;
		}

		// Make the paths comparable with those that revision control returns
		TSet<FString> Files;
		Files.Reserve(InFiles.Num());
		for (const FString& File : InFiles)
		{
			FString Filename = FPaths::ConvertRelativePathToFull(File);
			FPaths::NormalizeFilename(Filename);
			Files.Add(MoveTemp(Filename));
		}

		// Query the folders that the files are in, rather than every file: sorted, a folder comes right before the folders inside it, which it covers
		TArray<FString> Folders;
		{
			TSet<FString> FileFolders;
			for (const FString& File : Files)
			{
				FileFolders.Add(FPaths::GetPath(File) + TEXT("/"));
			}

			Folders = FileFolders.Array();
			Folders.Sort([](const FString& A, const FString& B)
			{
				return A.Compare(B, ESearchCase::IgnoreCase) < 0;
			});

			int32 NumKeptFolders = 0;
			for (int32 FolderIndex = 0; FolderIndex < Folders.Num(); ++FolderIndex)
			{
				if (NumKeptFolders == 0 || !Folders[FolderIndex].StartsWith(Folders[NumKeptFolders - 1], ESearchCase::IgnoreCase))
				{
					Folders.Swap(NumKeptFolders++, FolderIndex);
				}
			}
			Folders.SetNum(NumKeptFolders);
		}

		TArray<FGetChangedFiles::FChangedFile> FolderChangedFiles;
		if (!InSourceControlInfo.GetChangedFiles(InBaseRevision, InTargetRevision, Folders, FolderChangedFiles, OutError))
		{
			return false;
		}

		// Deleted files can't be in the set, as they're no longer on disk
		for (FGetChangedFiles::FChangedFile& ChangedFile : FolderChangedFiles)
		{
			if (ChangedFile.Action != FGetChangedFiles::EAction::Deleted && Files.Contains(ChangedFile.Filename))
			{
				OutChangedFiles.Add(MoveTemp(ChangedFile));
			}
		}

		return true;
	}
}
