// Copyright Epic Games, Inc. All Rights Reserved.

#include "MountInspectorModel.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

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
	FMountInspectorSnapshotBuilder::Build(Gatherer->GetReports(), DiskFiles, ScannedFolders, Snapshot);
	++SnapshotVersion;
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
