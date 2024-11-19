// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

/**
 * Search the given FDirectoryIndex for all files under the given Directory.  Helper for FindFilesAtPath, called separately on the DirectoryIndex or Pruned DirectoryIndex. Does not use
 * FScopedPakDirectoryIndexAccess internally; caller is responsible for calling from within a lock.
 * Returned paths are full paths (include the mount point)
 */
template <typename ShouldVisitFunc, class ContainerType>
void FPakFile::FindFilesAtPathInIndex(const FDirectoryIndex& TargetIndex, const FDirectoryTreeIndex& TargetTreeIndex, ContainerType& OutFiles,
	const FString& Directory, const FVisitFilter<ShouldVisitFunc>& VisitFilter) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FindFilesAtPathInIndex);

	FStringView RelativeSearch;
	if (Directory.StartsWith(MountPoint))
	{
		RelativeSearch = FStringView(Directory).RightChop(MountPoint.Len());
	}
	else
	{
		// Directory is unnormalized and might not end with /; MountPoint is guaranteed to end with /.
		// Act as if we were called with a normalized directory if adding slash makes it match MountPoint.
		if (FStringView(Directory).StartsWith(FStringView(MountPoint).LeftChop(1)))
		{
			RelativeSearch = FStringView();
		}
		else
		{
			// Early out; directory does not start with MountPoint and so will not match any of files in this pakfile.
			return;
		}
	}

	TArray<FString> DirectoriesInPak; // List of all unique directories at path

#if ENABLE_PAKFILE_USE_DIRECTORY_TREE
	// DirectoryTree does not work with an empty RelativePath as SearchIndex. Fallback to the index search in this case as there is no performance benefit from the DirectoryTree anyway.
	if (GPak_UseDirectoryTreeForPakSearch && !RelativeSearch.IsEmpty())
	{
		FindFilesAtPathInTreeIndexInternal(FString(RelativeSearch), TargetTreeIndex, OutFiles, DirectoriesInPak, Directory, VisitFilter);
		
#if !UE_BUILD_SHIPPING
		if (GPak_ValidateDirectoryTreeSearchConsistency)
		{
			ContainerType OutFilesIndexed;
			TArray<FString> OutDirectoriesInPakIndexed;
			FindFilesAtPathInIndexInternal(RelativeSearch, TargetIndex, OutFilesIndexed, OutDirectoriesInPakIndexed, Directory, VisitFilter);
			if (!ValidateDirectoryTreeSearchConsistency(OutFiles, DirectoriesInPak, OutFilesIndexed, OutDirectoriesInPakIndexed))
			{
				UE_LOG(LogPakFile, Fatal, TEXT("Mismatch between directoryindex and directorytreeindex search when searching for [%s] in pak [%s]"), *FString(RelativeSearch), *GetFilename());
			}
		}
#endif	// !UE_BUILD_SHIPPING
	}
	else
#endif	// ENABLE_PAKFILE_USE_DIRECTORY_TREE
	{
		FindFilesAtPathInIndexInternal(RelativeSearch, TargetIndex, OutFiles, DirectoriesInPak, Directory, VisitFilter);
	}
	OutFiles.Append(MoveTemp(DirectoriesInPak));
}

#if ENABLE_PAKFILE_USE_DIRECTORY_TREE
template <typename ShouldVisitFunc, class ContainerType>
void FPakFile::FindFilesAtPathInTreeIndexInternal(const FString& Path, const FDirectoryTreeIndex& TargetTreeIndex, ContainerType& OutFiles, TArray<FString>& OutDirectories,
	const FString& Directory, const FVisitFilter<ShouldVisitFunc>& VisitFilter) const
{
	check(!Path.IsEmpty());
	FPakDirectory* const* PakDirectory = TargetTreeIndex.Find(Path);
	if (PakDirectory)
	{
		FindFilesAtPathInPakDirectoryInternal(MountPoint, Path, **PakDirectory, OutFiles, OutDirectories, Directory, VisitFilter);

		if (VisitFilter.bRecursive || VisitFilter.bIncludeDirectories)
		{
			TArray<FString> OutChildDirectories;
			TargetTreeIndex.TryGetChildren(Path, OutChildDirectories, VisitFilter.bRecursive ? EDirectoryTreeGetFlags::Recursive : EDirectoryTreeGetFlags::None);
			for (const FString& ChildDirectoryPath : OutChildDirectories)
			{
				FString ChildDirectoryPathFull = PakPathCombine(FString(Path), ChildDirectoryPath);
				MakeDirectoryFromPath(ChildDirectoryPathFull);
				if (FPakDirectory* const* PakDirectoryChild = TargetTreeIndex.Find(ChildDirectoryPathFull))
				{
					FindFilesAtPathInPakDirectoryInternal(MountPoint, ChildDirectoryPathFull, **PakDirectoryChild, OutFiles, OutDirectories, Directory, VisitFilter);
				}
			}
		}
	}
}

#if !UE_BUILD_SHIPPING
template <class ContainerType>
bool FPakFile::ValidateDirectoryTreeSearchConsistency(const ContainerType& FilesTree, const TArray<FString>& DirectoriesInPakTree, const ContainerType& FilesIndexed, const TArray<FString>& DirectoriesInPakIndexed) const
{
	if (FilesTree.Num() == FilesIndexed.Num())
	{
		for (const FString& File : FilesTree)
		{
			if (!FilesIndexed.Contains(File))
			{
				return false;
			}
		}
	}
	else
	{
		return false;
	}

	if (DirectoriesInPakTree.Num() == DirectoriesInPakIndexed.Num())
	{
		for (const FString& Dir : DirectoriesInPakTree)
		{
			if (!DirectoriesInPakIndexed.Contains(Dir))
			{
				return false;
			}
		}
	}
	else
	{
		return false;
	}

	return true;
}
#endif // UE_BUILD_SHIPPING

#endif // ENABLE_PAKFILE_USE_DIRECTORY_TREE

template <typename ShouldVisitFunc, class ContainerType>
void FPakFile::FindFilesAtPathInIndexInternal(const FStringView& Path, const FDirectoryIndex& TargetIndex, ContainerType& OutFiles, TArray<FString>& OutDirectories,
	const FString& Directory, const FVisitFilter<ShouldVisitFunc>& VisitFilter) const
{
	for (TMap<FString, FPakDirectory>::TConstIterator It(TargetIndex); It; ++It)
	{
		// Check if the file is under the specified path.
		if (FStringView(It.Key()).StartsWith(Path))
		{
			FindFilesAtPathInPakDirectoryInternal(MountPoint, It.Key(), It.Value(), OutFiles, OutDirectories, Directory, VisitFilter);
		}
	}
}

template <typename ShouldVisitFunc, class ContainerType>
void FPakFile::FindFilesAtPathInPakDirectoryInternal(const FString& MountPoint, const FString& Path, const FPakDirectory& PakDirectory, ContainerType& OutFiles, TArray<FString>& OutDirectoriesInPak,
	const FString& Directory, const FVisitFilter<ShouldVisitFunc>& VisitFilter)
{
	FString PakPath = PakPathCombine(MountPoint, Path);
	if (VisitFilter.bRecursive == true)
	{
		// Add everything
		if (VisitFilter.bIncludeFiles)
		{
			for (FPakDirectory::TConstIterator DirectoryIt(PakDirectory); DirectoryIt; ++DirectoryIt)
			{
				const FString& FilePathUnderDirectory = DirectoryIt.Key();
				if (VisitFilter.ShouldVisit(FilePathUnderDirectory))
				{
					OutFiles.Add(PakPathCombine(PakPath, FilePathUnderDirectory));
				}
			}
		}
		if (VisitFilter.bIncludeDirectories)
		{
			if (Directory != PakPath)
			{
				if (VisitFilter.ShouldVisit(PakPath))
				{
					OutDirectoriesInPak.Add(MoveTemp(PakPath));
				}
			}
		}
	}
	else
	{
		int32 SubDirIndex = PakPath.Len() > Directory.Len() ? PakPath.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Directory.Len() + 1) : INDEX_NONE;
		// Add files in the specified folder only.
		if (VisitFilter.bIncludeFiles && SubDirIndex == INDEX_NONE)
		{
			for (FPakDirectory::TConstIterator DirectoryIt(PakDirectory); DirectoryIt; ++DirectoryIt)
			{
				const FString& FilePathUnderDirectory = DirectoryIt.Key();
				if (VisitFilter.ShouldVisit(FilePathUnderDirectory))
				{
					OutFiles.Add(PakPathCombine(PakPath, FilePathUnderDirectory));
				}
			}
		}
		// Add sub-folders in the specified folder only
		if (VisitFilter.bIncludeDirectories && SubDirIndex >= 0)
		{
			FString SubDirPath = PakPath.Left(SubDirIndex + 1);
			if (VisitFilter.ShouldVisit(SubDirPath))
			{
				OutDirectoriesInPak.AddUnique(MoveTemp(SubDirPath));
			}
		}
	}
}

template <typename ShouldVisitFunc>
FPakFile::FVisitFilter<ShouldVisitFunc>::FVisitFilter(const ShouldVisitFunc& InShouldVisit, bool bInIncludeFiles, bool bInIncludeDirectories, bool bInRecursive)
	: ShouldVisit(InShouldVisit)
	, bIncludeFiles(bInIncludeFiles)
	, bIncludeDirectories(bInIncludeDirectories)
	, bRecursive(bInRecursive)
{

}

template <typename ShouldVisitFunc, class ContainerType>
void FPakFile::FindPrunedFilesAtPathInternal(const TCHAR* InPath, ContainerType& OutFiles, const FVisitFilter<ShouldVisitFunc>& VisitFilter) const
{
	// Make sure all directory names end with '/'.
	FString Directory(InPath);
	MakeDirectoryFromPath(Directory);

	// Check the specified path is under the mount point of this pak file.
	// The reverse case (MountPoint StartsWith Directory) is needed to properly handle
	// pak files that are a subdirectory of the actual directory.
	if (!Directory.StartsWith(MountPoint) && !MountPoint.StartsWith(Directory))
	{
		return;
	}

	FScopedPakDirectoryIndexAccess ScopeAccess(*this);
#if ENABLE_PAKFILE_RUNTIME_PRUNING_VALIDATE
	if (ShouldValidatePrunedDirectory())
	{
		TSet<FString> FullFoundFiles, PrunedFoundFiles;
		FindFilesAtPathInIndex(DirectoryIndex, DirectoryTreeIndex, FullFoundFiles, Directory, VisitFilter);
		FindFilesAtPathInIndex(PrunedDirectoryIndex, DirectoryTreeIndex, PrunedFoundFiles, Directory, VisitFilter);
		ValidateDirectorySearch(FullFoundFiles, PrunedFoundFiles, InPath);

		for (const FString& FoundFile : FullFoundFiles)
		{
			OutFiles.Add(FoundFile);
		}
	}
	else
#endif
	{
		FindFilesAtPathInIndex(DirectoryIndex, DirectoryTreeIndex, OutFiles, Directory, VisitFilter);
	}
}
