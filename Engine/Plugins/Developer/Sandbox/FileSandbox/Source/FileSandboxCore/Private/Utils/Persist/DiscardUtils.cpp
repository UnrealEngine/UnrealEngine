// Copyright Epic Games, Inc. All Rights Reserved.

#include "DiscardUtils.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Sandbox/Platform/SandboxMountPoint.h"
#include "UObject/NameTypes.h"
#include "Utils/FileChange/FileChange.h"
#include "Utils/SandboxUtils.h"

namespace UE::FileSandboxCore
{
void DiscardRemovedPaths(
	const TSet<FSandboxPath>& InDeletedSandboxPaths, IPlatformFile& InLowerLevel, 
	TArray<FName>& OutPackagesPendingPurge,
	TFunctionRef<void(const FFileChange&)> InProcessFileChangeCallback
	)
{
	for (const FSandboxPath& NonSandboxPath : InDeletedSandboxPaths)
	{
		// If this file maps to a package then we need to flush its linker so that we can remove the file from the sandbox
		FName PackageName;
		FlushPackageFile(NonSandboxPath, &PackageName);

		if (InLowerLevel.FileExists(*NonSandboxPath))
		{
			if (!PackageName.IsNone())
			{
				OutPackagesPendingPurge.Add(PackageName);
			}
			
			InProcessFileChangeCallback(FFileChange{ NonSandboxPath, EFileChangeAction::Added });
		}
	}
}

void DiscardAddedAndModifiedPaths(
	TConstArrayView<FSandboxMountPoint> InMountPoints, IPlatformFile& InLowerLevel, 
	TArray<FName>& OutPackagesPendingHotReload,
	TArray<FName>& OutPackagesPendingPurge,
	TFunctionRef<void(const FFileChange&)> InProcessFileChangeCallback
	)
{
	for (const FSandboxMountPoint& SandboxMountPoint : InMountPoints)
	{
		// Modify any files that exist in both the non-sandbox and sandbox directories
		// Delete any files that exist in the sandbox but don't exist in the non-sandbox directory
		InLowerLevel.IterateDirectoryRecursively(*SandboxMountPoint.Path.GetSandboxPath(), 
			[&InLowerLevel, &SandboxMountPoint, &OutPackagesPendingHotReload, &OutPackagesPendingPurge, &InProcessFileChangeCallback]
			(const TCHAR* InFilenameOrDirectory, const bool InIsDirectory) -> bool
		{
			if (!InIsDirectory)
			{
				const FSandboxedPlatformFilePath RemappedFilePath = FSandboxedPlatformFilePath::CreateNonSandboxPath(FPaths::ConvertRelativePathToFull(InFilenameOrDirectory), SandboxMountPoint.Path);

				// If this file maps to a package then we need to flush its linker so that we can remove the file from the sandbox
				FName PackageName;
				FlushPackageFile(RemappedFilePath.GetNonSandboxPath(), &PackageName, false);

				if (InLowerLevel.FileExists(*RemappedFilePath.GetNonSandboxPath()))
				{
					if (!PackageName.IsNone())
					{
						OutPackagesPendingHotReload.Add(PackageName);
						OutPackagesPendingPurge.Remove(PackageName);
					}
					
					InProcessFileChangeCallback(FFileChange{ RemappedFilePath.GetNonSandboxPath(), EFileChangeAction::Modified });
				}
				else
				{
					if (!PackageName.IsNone())
					{
						OutPackagesPendingPurge.Add(PackageName);
						OutPackagesPendingHotReload.Remove(PackageName);
					}
					
					InProcessFileChangeCallback(FFileChange{ RemappedFilePath.GetNonSandboxPath(), EFileChangeAction::Removed });
				}
			}
			return true; // Continue iteration
		});

		//FString SandboxRootPath = GetSandboxRootPath();
		//FString Stashed = SandboxRootPath.Replace(TEXT("Sandbox"), TEXT("Stashed"));
		//LowerLevel->MoveFile(SandboxRootPath, Stashed);
		// Delete everything under the mount point
		//LowerLevel->IterateDirectory(*SandboxMountPoint.Path.GetSandboxPath(), [this](const TCHAR* InFilenameOrDirectory, const bool InIsDirectory) -> bool
		//{
		//	if (InIsDirectory)
		//	{
		//		LowerLevel->DeleteDirectoryRecursively(InFilenameOrDirectory);
		//	}
		//	else
		//	{
		//		LowerLevel->DeleteFile(InFilenameOrDirectory);
		//	}
		//	return true; // Continue iteration
		//});
	}
}
}
