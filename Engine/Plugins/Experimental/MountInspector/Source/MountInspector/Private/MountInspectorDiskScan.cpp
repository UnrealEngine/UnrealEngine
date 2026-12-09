// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MountInspectorDiskScan.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/PathViews.h"
#include "Misc/Paths.h"

namespace UE::MountInspector::Private
{

IPlatformFile& GetScanFile()
{
	IPlatformFile* PakLayer = FPlatformFileManager::Get().FindPlatformFile(TEXT("PakFile"));
	IPlatformFile* LayerBelowPak = PakLayer != nullptr ? PakLayer->GetLowerLevel() : nullptr;
	return LayerBelowPak != nullptr ? *LayerBelowPak : FPlatformFileManager::Get().GetPlatformPhysical();
}

} // namespace UE::MountInspector::Private

bool FMountInspectorDiskScan::FileExists(const FString& FullPath)
{
	using namespace UE::MountInspector::Private;

	return GetScanFile().FileExists(*FullPath);
}

void FMountInspectorDiskScan::Scan(TConstArrayView<FString> Folders, TArray<FString>& OutFiles)
{
	using namespace UE::MountInspector::Private;

	IPlatformFile& ScanFile = GetScanFile();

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

				const FStringView Extension = FPathViews::GetExtension(FilenameOrDirectory);
				if (Extension.Equals(TEXT("pak"), ESearchCase::IgnoreCase)
					|| Extension.Equals(TEXT("utoc"), ESearchCase::IgnoreCase)
					|| Extension.Equals(TEXT("uondemandtoc"), ESearchCase::IgnoreCase)
					|| Extension.Equals(TEXT("ucas"), ESearchCase::IgnoreCase)
					|| Extension.Equals(TEXT("sig"), ESearchCase::IgnoreCase))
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
