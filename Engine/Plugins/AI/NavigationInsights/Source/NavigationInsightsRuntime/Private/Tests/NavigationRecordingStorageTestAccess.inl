// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

	void AppendNavigationRecordingTestStorage(FNavigationInsightsTestStorage& OutStorage)
	{
		if (ActiveRecording)
		{
			if (!ActiveRecording->TestLifetime)
			{
				ActiveRecording->TestLifetime = MakeShared<uint8>(0);
			}
			OutStorage.RecordingLifetime = ActiveRecording->TestLifetime;
			OutStorage.Recording = sizeof(FRecordingState) + ActiveRecording->PendingTiles.GetAllocatedSize()
				+ ActiveRecording->PolygonCompletions.GetAllocatedSize()
				+ ActiveRecording->ResendOwners.GetAllocatedSize()
				+ ActiveRecording->InitialDirtyAreas.GetAllocatedSize();
			OutStorage.Recording += ActiveRecording->PendingTileOrder.GetAllocatedSize();
			for (const TPair<TWeakObjectPtr<const ANavigationData>, TDeque<FIntPoint>>& Owner :
				ActiveRecording->PendingTileOrder)
			{
				OutStorage.Recording += Owner.Value.GetAllocatedSize();
			}
			for (const TPair<TWeakObjectPtr<const ANavigationData>, TMap<FIntPoint, FPendingTile>>& Owner :
				ActiveRecording->PendingTiles)
			{
				OutStorage.Recording += Owner.Value.GetAllocatedSize();
				for (const TPair<FIntPoint, FPendingTile>& Tile : Owner.Value)
				{
					OutStorage.Recording += Tile.Value.Rows.GetAllocatedSize() + Tile.Value.PreparedRecords.GetAllocatedSize();
					for (const FNavigationDebugRecord& Record : Tile.Value.PreparedRecords)
					{
						OutStorage.Recording += Record.GetSizeBytes() - sizeof(FNavigationDebugRecord);
					}
				}
			}
			for (const TPair<TWeakObjectPtr<const ANavigationData>, TMap<FIntPoint, FNavMeshDirtyDebugBox>>& Owner :
				ActiveRecording->PolygonCompletions)
			{
				OutStorage.Recording += Owner.Value.GetAllocatedSize();
			}
			OutStorage.Backlog = FNavigationInsightsTestAccess::GetAllocatedSize(ActiveRecording->Backlog);
		}
	}
