// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MountInspectorModel.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Set.h"
#include "Misc/Paths.h"
#include "MountDebugInfoGatherer.h"
#include "MountInspectorBundleGatherer.h"
#include "MountInspectorDiskScan.h"
#include "MountInspectorSnapshotBuilder.h"

FMountInspectorModel::FMountInspectorModel()
	: Gatherer(MakeUnique<FMountDebugInfoGatherer>())
	, BundleGatherer(MakeUnique<FMountInspectorBundleGatherer>())
{
}

FMountInspectorModel::~FMountInspectorModel() = default;

void FMountInspectorModel::Refresh(bool bScanDisk)
{
	Gatherer->Gather();
	BundleGatherer->Gather();

	if (bScanDisk)
	{
		ScanDisk();
	}

	Rebuild();
}

bool FMountInspectorModel::UpdateBackgroundWork()
{
	if (!BundleGatherer->IsOwnershipReady())
	{
		return false;
	}

	Rebuild();
	return true;
}

void FMountInspectorModel::WaitForBackgroundWork()
{
	/**
	 * A task launched by an earlier refresh doesn't cover the paths that refresh hadn't seen, so its rebuild can launch
	 * another. Each pass launches at most one task covering every unmatched path, so this ends.
	 */
	while (Snapshot.BundleOwnership == EMountInspectorBundleOwnership::Matching)
	{
		BundleGatherer->WaitForOwnership();
		Rebuild();
	}
}

void FMountInspectorModel::ScanDisk()
{
	ScannedFolders.Reset();
	for (const FMountDebugInfoGatherer::FProviderReport& ProviderReport : Gatherer->GetReports())
	{
		for (const TPair<FString, FString>& Property : ProviderReport.MountInfo.Properties)
		{
			if (Property.Key == TEXT("PakFolder"))
			{
				ScannedFolders.AddUnique(Property.Value);
			}
		}
	}

	DiskFiles.Reset();
	FMountInspectorDiskScan::Scan(ScannedFolders, DiskFiles);
}

void FMountInspectorModel::Rebuild()
{
	/**
	 * The scan only covers the pak folders. A file a provider reports as unmounted can be elsewhere, so check it directly.
	 * Mounted, pending and failed files are not checked, because their state already says more than whether they exist.
	 */
	TArray<FString> ReportedFilesOnDisk;
	TSet<FString> ScannedFiles;
	bool bScannedFilesBuilt = false;
	for (const FMountDebugInfoGatherer::FProviderReport& ProviderReport : Gatherer->GetReports())
	{
		for (const UE::IoDispatcherDebug::FMountFileRecord& Record : ProviderReport.MountInfo.Files)
		{
			if (Record.State != UE::IoDispatcherDebug::EMountState::Unmounted)
			{
				continue;
			}

			FString FullPath = FPaths::ConvertRelativePathToFull(Record.Path);
			FPaths::NormalizeFilename(FullPath);

			if (!bScannedFilesBuilt)
			{
				ScannedFiles.Append(DiskFiles);
				bScannedFilesBuilt = true;
			}

			if (!ScannedFiles.Contains(FullPath) && FMountInspectorDiskScan::FileExists(FullPath))
			{
				ReportedFilesOnDisk.Add(MoveTemp(FullPath));
			}
		}
	}

	FMountInspectorSnapshotBuilder::Build(Gatherer->GetReports(), DiskFiles, ReportedFilesOnDisk, ScannedFolders, Snapshot);
	BundleGatherer->ApplyToSnapshot(Snapshot);
	++SnapshotVersion;
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
