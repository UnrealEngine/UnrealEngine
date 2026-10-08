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
	 * DiskFiles must be full, normalized paths, as produced by FMountInspectorDiskScan.
	 */
	static void Build(
		TConstArrayView<FMountDebugInfoGatherer::FProviderReport> Reports,
		TConstArrayView<FString> DiskFiles,
		TConstArrayView<FString> ScannedFolders,
		FMountInspectorSnapshot& OutSnapshot);
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
