// Copyright Epic Games, Inc. All Rights Reserved.

#include "DiscardUtils.h"

#include "DiffUtils.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Sandbox/Platform/SandboxMountPoint.h"
#include "UObject/NameTypes.h"
#include "Utils/FileChange/FileChange.h"
#include "Utils/AssetUtils.h"

namespace UE::FileSandboxCore
{
void DiscardRemovedPaths(
	const TSet<FSandboxPath>& InDeletedSandboxPaths, IPlatformFile& InLowerLevel, 
	TArray<FName>& OutPackagesPendingPurge,
	TFunctionRef<void(const FFileChange&)> InProcessFileChangeCallback
	)
{
	AnalyzeFilesMarkedRemoved(InLowerLevel, InDeletedSandboxPaths,	
		[&OutPackagesPendingPurge, &InProcessFileChangeCallback](const FNonSandboxPath& NonSandboxPath)
		{
			// If this file maps to a package then we need to flush its linker so that we can remove the file from the sandbox
			FName PackageName;
			FlushPackageFile(NonSandboxPath, &PackageName);
				
			if (!PackageName.IsNone())
			{
				OutPackagesPendingPurge.Add(PackageName);
			}
		
			InProcessFileChangeCallback(FFileChange{ NonSandboxPath, EFileChangeAction::Added });
			return EBreakBehavior::Continue;
		});
}

void DiscardAddedAndModifiedPaths(
	TConstArrayView<FSandboxMountPoint> InMountPoints, IPlatformFile& InLowerLevel, 
	TArray<FName>& OutPackagesPendingHotReload,
	TArray<FName>& OutPackagesPendingPurge,
	TFunctionRef<void(const FFileChange&)> InProcessFileChangeCallback
	)
{
	const auto HandleEditedFile = [&](const FSandboxedPlatformFilePath& InPath)
	{
		// If this file maps to a package then we need to flush its linker so that we can remove the file from the sandbox
		FName PackageName;
		FlushPackageFile(InPath.GetNonSandboxPath(), &PackageName, false);
			
		if (!PackageName.IsNone())
		{
			OutPackagesPendingHotReload.Add(PackageName);
			OutPackagesPendingPurge.Remove(PackageName);
		}
				
		InProcessFileChangeCallback(FFileChange{ InPath.GetNonSandboxPath(), EFileChangeAction::Modified });
		return EBreakBehavior::Continue;
	};
	
	const auto HandleAddedFile = [&](const FSandboxedPlatformFilePath& InPath)
	{
		// If this file maps to a package then we need to flush its linker so that we can remove the file from the sandbox
		FName PackageName;
		FlushPackageFile(InPath.GetNonSandboxPath(), &PackageName, false);
			
		if (!PackageName.IsNone())
		{
			OutPackagesPendingPurge.Add(PackageName);
			OutPackagesPendingHotReload.Remove(PackageName);
		}
				
		InProcessFileChangeCallback(FFileChange{ InPath.GetNonSandboxPath(), EFileChangeAction::Removed });
		return EBreakBehavior::Continue;
	};
	
	ScanForEditedOrAddedFiles(InLowerLevel, InMountPoints, HandleEditedFile, HandleAddedFile);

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
