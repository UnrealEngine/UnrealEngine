// Copyright Epic Games, Inc. All Rights Reserved.

#include "DiffUtils.h"

#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Misc/Paths.h"
#include "Sandbox/Platform/SandboxMountPoint.h"
#include "Templates/Function.h"

namespace UE::FileSandboxCore
{
void AnalyzeFilesMarkedRemoved(
	IPlatformFile& InPlatformFile,
	const TSet<FNonSandboxPath>& InFilesMarkedForRemove, 
	TFunctionRef<void(const FNonSandboxPath&)> InHandleRemovedFile)
{
	for (const FNonSandboxPath& PathMarkedRemoved : InFilesMarkedForRemove)
	{
		if (InPlatformFile.FileExists(*PathMarkedRemoved))
		{
			InHandleRemovedFile(PathMarkedRemoved);
		}
	}
}

void ScanForEditedOrAddedFiles(
	IPlatformFile& InPlatformFile,
	TConstArrayView<FSandboxMountPoint> InSandboxMountPoints, 
	TFunctionRef<FHandleFilePathSignature> InHandleEditedFile,
	TFunctionRef<FHandleFilePathSignature> InHandleAddedFile
	)
{
	for (const FSandboxMountPoint& MountPoint : InSandboxMountPoints)
	{
		InPlatformFile.IterateDirectoryRecursively(*MountPoint.Path.GetSandboxPath(), 
			[&InPlatformFile, &MountPoint, &InHandleEditedFile, &InHandleAddedFile]
			(const TCHAR* InFilenameOrDirectory, const bool InIsDirectory) -> bool
		{
			if (InIsDirectory)
			{
				return true;
			}

			const FSandboxedPlatformFilePath Path = FSandboxedPlatformFilePath::CreateNonSandboxPath(
				FPaths::ConvertRelativePathToFull(InFilenameOrDirectory), MountPoint.Path
				);
			const FString& NonSandboxPath = Path.GetNonSandboxPath();
					
			const bool bWasEdited = InPlatformFile.FileExists(*NonSandboxPath);
			if (bWasEdited)
			{
				InHandleEditedFile(Path);
			}
			else
			{
				InHandleAddedFile(Path);
			}
					
			return true; // continue iteration
		});
	}
}
}
