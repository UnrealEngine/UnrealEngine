// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

int32 UE::Navigation::FNavigationInsightsTestAccess::GetTileHashCoordinateCount(const FNavigationTileDebugRecorder& Recorder)
{
	return Recorder.TileHashes.Num();
}

uint64 UE::Navigation::FNavigationInsightsTestAccess::GetAllocatedSize(const FNavigationTileDebugRecorder& Recorder)
{
	uint64 Bytes = Recorder.TileHashes.GetAllocatedSize() + Recorder.RetryCoordinates.GetAllocatedSize()
		+ Recorder.CoordinateQueue.GetAllocatedSize()
		+ Recorder.RetryAfterTimes.GetAllocatedSize()
		+ Recorder.PeriodicCaptureAfterTimes.GetAllocatedSize()
		+ Recorder.PendingRebuiltCoordinates.GetAllocatedSize()
		+ Recorder.VisibleCoordinates.GetAllocatedSize() + Recorder.VisibleTileRefs.GetAllocatedSize()
		+ Recorder.ScratchViewerCenters.GetAllocatedSize()
		+ Recorder.ScratchViewerSources.GetAllocatedSize()
		+ Recorder.ScratchUniqueViewerCenters.GetAllocatedSize()
		+ Recorder.ScratchVisibleCoordinates.GetAllocatedSize()
		+ Recorder.ScratchBlockedReturningViewers.GetAllocatedSize()
		+ Recorder.CoordinateScan.GetAllocatedSize()
		+ Recorder.ViewerCenters.GetAllocatedSize() + Recorder.ViewerWindows.GetAllocatedSize()
		+ Recorder.PinnedPathTiles.GetAllocatedSize() + Recorder.PendingPathTiles.GetAllocatedSize()
		+ Recorder.PathTileBuildTimes.GetAllocatedSize();
	for (const TPair<FIntPoint, FNavigationPinnedPathTile>& Tile : Recorder.PinnedPathTiles)
	{
		Bytes += Tile.Value.TileRefs.GetAllocatedSize();
	}
	for (const FNavigationPendingPathTile& Tile : Recorder.PendingPathTiles)
	{
		Bytes += Tile.TileRefs.GetAllocatedSize();
	}
	for (const TPair<FIntPoint, Private::FTileLayerHashes>& Tile : Recorder.TileHashes)
	{
		Bytes += Tile.Value.GetAllocatedSize();
		Bytes += Tile.Value.Num() * (sizeof(FNavigationTileSnapshotDeliveryToken) + 2 * sizeof(void*));
	}
	for (const TPair<FIntPoint, TArray<uint64>>& Coordinate : Recorder.VisibleTileRefs)
	{
		Bytes += Coordinate.Value.GetAllocatedSize();
	}
	for (const TPair<uint64, FNavigationTileDebugRecord>& Window : Recorder.ViewerWindows)
	{
		Bytes += Window.Value.Data.GetAllocatedSize() + Window.Value.ViewerSource.DisplayName.GetAllocatedSize();
	}
	for (const TPair<uint64, FNavigationViewerSource>& Source : Recorder.ScratchViewerSources)
	{
		Bytes += Source.Value.DisplayName.GetAllocatedSize();
	}

	return Bytes;
}

int32 UE::Navigation::FNavigationInsightsTestAccess::GetRetryCoordinateCount(const FNavigationTileDebugRecorder& Recorder)
{
	return Recorder.RetryCoordinates.Num();
}

void UE::Navigation::FNavigationInsightsTestAccess::ScheduleTileCoordinate(
	FNavigationTileDebugRecorder& Recorder, const FIntPoint& Coordinate, double TimeStamp)
{
	Recorder.ScheduleCoordinate(Coordinate, TimeStamp);
}

int32 UE::Navigation::FNavigationInsightsTestAccess::GetCoordinateVisits(
	const FNavigationTileDebugRecorder& Recorder)
{
	return Recorder.LastCoordinateVisits;
}

void UE::Navigation::FNavigationInsightsTestAccess::InvalidateTileLayer(
	FNavigationTileDebugRecorder& Recorder, const FIntPoint& Tile, int32 Layer)
{
	if (!ensureMsgf(IsInGameThread(), TEXT("Navigation tile invalidation requires the game thread.")))
	{
		return;
	}

	if (UE::Navigation::Private::FTileLayerHashes* const Layers = Recorder.TileHashes.Find(Tile))
	{
		Layers->Remove(Layer);
	}
}

int32 UE::Navigation::FNavigationInsightsTestAccess::GetPinnedPathTileCount(const FNavigationTileDebugRecorder& Recorder)
{
	return Recorder.PinnedPathTiles.Num();
}

bool UE::Navigation::FNavigationInsightsTestAccess::IsPathTilePinned(
	const FNavigationTileDebugRecorder& Recorder, const FIntPoint& Coordinate)
{
	return Recorder.PinnedPathTiles.Contains(Coordinate);
}

int32 UE::Navigation::FNavigationInsightsTestAccess::GetPendingPathTileCount(const FNavigationTileDebugRecorder& Recorder)
{
	return Recorder.PendingPathTiles.Num();
}

int32 UE::Navigation::FNavigationInsightsTestAccess::GetPathTileBuilds(const FNavigationTileDebugRecorder& Recorder)
{
	return Recorder.TotalPathTileBuilds;
}

uint64 UE::Navigation::FNavigationInsightsTestAccess::GetPathTileBytes(const FNavigationTileDebugRecorder& Recorder)
{
	return Recorder.TotalPathTileBytes;
}

int32 UE::Navigation::FNavigationInsightsTestAccess::GetPathTilesDropped(const FNavigationTileDebugRecorder& Recorder)
{
	return Recorder.TotalPathTilesDropped;
}

int32 UE::Navigation::FNavigationInsightsTestAccess::GetPathTileRequestCount()
{
	return Private::GetPathTileRequestCount();
}

void UE::Navigation::FNavigationInsightsTestAccess::ClearPathTileRequests()
{
	ClearNavigationPathTileRequests();
}

void UE::Navigation::FNavigationInsightsTestAccess::EnqueuePathTileRequestAcrossClear(const FNavigationPathTileRequest& Request)
{
	const uint64 Generation = Private::PathTileRequestGeneration.load(std::memory_order_acquire);
	ClearNavigationPathTileRequests();
	EnqueuePathTileRequestForGeneration(Request, Generation);
}

