// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/MathFwd.h"
#include "Templates/SharedPointer.h"

class ANavigationData;
class ARecastNavMesh;
enum class ENavigationDebugTileState : uint8;
class FNavigationDebugRecordQueue;
class FNavigationTileDebugRecorder;
class FNavigationDirtyDebugRecorder;
class FNavMeshDirtyStats;
class UNavigationSystemV1;
struct FNavigationDebugRecord;
struct FNavigationPathTileRequest;

namespace UE::Navigation
{
	bool IsNavigationInsightsFrameRegistered();
	bool IsNavigationInsightsWorldTickRegistered();
	uint64 GetNavigationEditorViewpointStorageBytes();
	struct FNavigationInsightsTestStorage
	{
		uint64 Collection = 0;
		uint64 NavData = 0;
		uint64 Recorders = 0;
		uint64 PendingTiles = 0;
		uint64 RunningTiles = 0;
		uint64 RecentTiles = 0;
		uint64 BaselineAreas = 0;
		uint64 Stats = 0;
		uint64 RecorderHistory = 0;
		uint64 Recording = 0;
		uint64 Backlog = 0;
		TWeakPtr<uint8> CollectionLifetime;
		TWeakPtr<uint8> RecordingLifetime;

		uint64 GetObservedBytes() const
		{
			return Collection + NavData + Recorders + PendingTiles
				+ RunningTiles + RecentTiles + BaselineAreas + Stats + RecorderHistory + Recording + Backlog;
		}
	};

	/** Game-thread inspection captures test-only lifetime tokens; byte counts exclude allocator overhead and shared tokens. */
	FNavigationInsightsTestStorage GetNavigationInsightsTestStorage();
	void AppendNavigationRecordingTestStorage(FNavigationInsightsTestStorage& OutStorage);

	struct FNavigationInsightsTestAccess
	{
		static void SeedBaselineTile(const ARecastNavMesh& NavMesh, const FIntPoint& Tile, ENavigationDebugTileState TileState);
		static bool HasRecorderHistory(UNavigationSystemV1& NavigationSystem);
		static uint64 GetAllocatedSize(const FNavigationDebugRecordQueue& Queue);
		static int32 GetDroppedOwnerCount(const FNavigationDebugRecordQueue& Queue);
		static uint64 GetAllocatedSize(const FNavigationTileDebugRecorder& Recorder);
		static int32 GetRetryCoordinateCount(const FNavigationTileDebugRecorder& Recorder);
		static void ScheduleTileCoordinate(FNavigationTileDebugRecorder& Recorder,
			const FIntPoint& Coordinate, double TimeStamp);
		static int32 GetCoordinateVisits(const FNavigationTileDebugRecorder& Recorder);
		static void InvalidateTileLayer(FNavigationTileDebugRecorder& Recorder, const FIntPoint& Tile, int32 Layer);
		static int32 GetTileHashCoordinateCount(const FNavigationTileDebugRecorder& Recorder);
		static int32 GetPinnedPathTileCount(const FNavigationTileDebugRecorder& Recorder);
		static bool IsPathTilePinned(const FNavigationTileDebugRecorder& Recorder, const FIntPoint& Coordinate);
		static int32 GetPendingPathTileCount(const FNavigationTileDebugRecorder& Recorder);
		static int32 GetPathTileBuilds(const FNavigationTileDebugRecorder& Recorder);
		static uint64 GetPathTileBytes(const FNavigationTileDebugRecorder& Recorder);
		static int32 GetPathTilesDropped(const FNavigationTileDebugRecorder& Recorder);
		static int32 GetPathTileRequestCount();
		static void ClearPathTileRequests();
		static void EnqueuePathTileRequestAcrossClear(const FNavigationPathTileRequest& Request);
		static uint64 GetAllocatedSize(const FNavigationDirtyDebugRecorder& Recorder);
		static uint64 GetAllocatedSize(const FNavMeshDirtyStats& Stats);
		static void RequestSample(FNavigationDirtyDebugRecorder& Recorder, const ANavigationData& NavData);
		static bool DequeueRecordingRecord(FNavigationDebugRecord& OutRecord);
	};
}
