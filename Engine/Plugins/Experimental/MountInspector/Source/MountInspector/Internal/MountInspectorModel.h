// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MountInspectorTypes.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Templates/UniquePtr.h"

class FMountDebugInfoGatherer;
class FMountInspectorBundleGatherer;

#define UE_API MOUNTINSPECTOR_API

/**
 * Builds snapshots of mount state from the registered UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider implementations, the
 * install bundle manager and the files on disk.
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

	/**
	 * Rebuilds the snapshot, without gathering again, when background work started by a refresh has finished. Returns true if
	 * it did. Cheap when there is nothing to do, so tools can call it every frame.
	 */
	UE_API bool UpdateBackgroundWork();

	/** Blocks until background work started by a refresh has finished, then rebuilds the snapshot. For tools that can't wait for a later frame. */
	UE_API void WaitForBackgroundWork();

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
	TUniquePtr<FMountInspectorBundleGatherer> BundleGatherer;
	TArray<FString> ScannedFolders;
	TArray<FString> DiskFiles;
	FMountInspectorSnapshot Snapshot;
	uint32 SnapshotVersion = 0;
};

/** The model owned by the MountInspector module, which must be loaded. */
UE_API FMountInspectorModel& GetMountInspectorModel();

#undef UE_API

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
