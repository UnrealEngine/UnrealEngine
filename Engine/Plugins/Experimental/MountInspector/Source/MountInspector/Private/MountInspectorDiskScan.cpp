// Copyright Epic Games, Inc. All Rights Reserved.

#include "MountInspectorDiskScan.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/PathViews.h"
#include "Misc/Paths.h"

void FMountInspectorDiskScan::Scan(TConstArrayView<FString> Folders, TArray<FString>& OutFiles)
{
	IPlatformFile* PakLayer = FPlatformFileManager::Get().FindPlatformFile(TEXT("PakFile"));
	IPlatformFile* LayerBelowPak = PakLayer != nullptr ? PakLayer->GetLowerLevel() : nullptr;
	IPlatformFile& ScanFile = LayerBelowPak != nullptr ? *LayerBelowPak : FPlatformFileManager::Get().GetPlatformPhysical();

	for (const FString& Folder : Folders)
	{
		if (!ScanFile.DirectoryExists(*Folder))
		{
			continue;
		}

		ScanFile.IterateDirectoryRecursively(*Folder, [&OutFiles](const TCHAR* FilenameOrDirectory, bool bIsDirectory)
			{
				if (bIsDirectory)
				{
					return true;
				}

				/**
				 * .uondemandtoc files are deliberately not listed. Nothing reports their mount state until IoStoreOnDemand
				 * implements IIoDispatcherDebugInfoProvider, so every TOC on disk would show as Unmounted, mounted or not.
				 * Add the extension here when that provider exists.
				 */
				const FStringView Extension = FPathViews::GetExtension(FilenameOrDirectory);
				if (Extension.Equals(TEXT("pak"), ESearchCase::IgnoreCase)
					|| Extension.Equals(TEXT("utoc"), ESearchCase::IgnoreCase))
				{
					FString FullPath = FPaths::ConvertRelativePathToFull(FilenameOrDirectory);
					FPaths::NormalizeFilename(FullPath);
					OutFiles.Add(MoveTemp(FullPath));
				}
				return true;
			});
	}
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
