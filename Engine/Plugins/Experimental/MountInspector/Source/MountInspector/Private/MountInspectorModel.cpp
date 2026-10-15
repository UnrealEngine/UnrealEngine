// Copyright Epic Games, Inc. All Rights Reserved.

#include "MountInspectorModel.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Set.h"
#include "Misc/Paths.h"
#include "MountDebugInfoGatherer.h"
#include "MountInspectorDiskScan.h"
#include "MountInspectorSnapshotBuilder.h"

FMountInspectorModel::FMountInspectorModel()
	: Gatherer(MakeUnique<FMountDebugInfoGatherer>())
{
}

FMountInspectorModel::~FMountInspectorModel() = default;

void FMountInspectorModel::Refresh(bool bScanDisk)
{
	Gatherer->Gather();

	if (bScanDisk)
	{
		ScanDisk();
	}

	Rebuild();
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
	++SnapshotVersion;
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
