// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MountDebugInfoGatherer.h"
#include "MountInspectorTypes.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

class FMountInspectorSnapshotBuilder
{
public:
	/**
	 * Merges provider reports and the files found on disk into containers, keyed by directory and base filename.
	 * DiskFiles and ReportedFilesOnDisk must be full, normalized paths. DiskFiles come from FMountInspectorDiskScan.
	 * ReportedFilesOnDisk are files a provider reported that the scan did not find but that exist.
	 */
	static void Build(
		TConstArrayView<FMountDebugInfoGatherer::FProviderReport> Reports,
		TConstArrayView<FString> DiskFiles,
		TConstArrayView<FString> ReportedFilesOnDisk,
		TConstArrayView<FString> ScannedFolders,
		FMountInspectorSnapshot& OutSnapshot);
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
