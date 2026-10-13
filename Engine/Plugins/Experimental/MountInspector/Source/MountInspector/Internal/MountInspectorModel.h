// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MountInspectorTypes.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Templates/UniquePtr.h"

class FMountDebugInfoGatherer;

#define UE_API MOUNTINSPECTOR_API

/**
 * Builds snapshots of mount state from the registered UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider implementations and the files on disk.
 * Does no work on its own: callers decide when to refresh, so nothing runs while no tool is looking. Game thread only.
 */
class FMountInspectorModel
{
public:
	UE_API FMountInspectorModel();
	UE_API ~FMountInspectorModel();

	/**
	 * Gathers from every provider, optionally rescans the disk, and rebuilds the snapshot.
	 * Without a disk scan, the files found by the previous scan are reused.
	 */
	UE_API void Refresh(bool bScanDisk);

	const FMountInspectorSnapshot& GetSnapshot() const
	{
		return Snapshot;
	}

	/** Incremented every time the snapshot is rebuilt. */
	uint32 GetSnapshotVersion() const
	{
		return SnapshotVersion;
	}

private:
	void ScanDisk();
	void Rebuild();

	TUniquePtr<FMountDebugInfoGatherer> Gatherer;
	TArray<FString> ScannedFolders;
	TArray<FString> DiskFiles;
	FMountInspectorSnapshot Snapshot;
	uint32 SnapshotVersion = 0;
};

/** The model owned by the MountInspector module, which must be loaded. */
UE_API FMountInspectorModel& GetMountInspectorModel();

#undef UE_API

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
