// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

	bool FNavigationInsightsTestAccess::HasRecorderHistory(UNavigationSystemV1& NavigationSystem)
	{
		const FNavigationDirtyDebugRecorder* const Recorder = CollectionState ?
			CollectionState->Recorders.Find(&NavigationSystem) : nullptr;

		return Recorder && GetAllocatedSize(*Recorder) > 0;
	}

	void FNavigationInsightsTestAccess::SeedBaselineTile(const ARecastNavMesh& NavMesh, const FIntPoint& Tile, ENavigationDebugTileState TileState)
	{
#if WITH_RECAST
		if (CollectionState)
		{
			AddBaselineTile(CollectionState->NavData.FindOrAdd(&NavMesh), Tile, TileState);
		}
#endif
	}

	bool IsNavigationInsightsWorldTickRegistered()
	{
		return CollectionWorldTickHandle.IsValid();
	}

	bool IsNavigationInsightsFrameRegistered()
	{
		return CollectionFrameHandle.IsValid();
	}

	FNavigationInsightsTestStorage GetNavigationInsightsTestStorage()
	{
		FNavigationInsightsTestStorage Storage;
		if (CollectionState)
		{
			if (!CollectionState->TestLifetime)
			{
				CollectionState->TestLifetime = MakeShared<uint8>(0);
			}
			Storage.CollectionLifetime = CollectionState->TestLifetime;
			Storage.Collection = sizeof(FNavigationInsightsState);
			Storage.NavData = CollectionState->NavData.GetAllocatedSize();
			Storage.Recorders = CollectionState->Recorders.GetAllocatedSize();
			for (const TPair<TWeakObjectPtr<const ANavigationData>, FNavigationInsightsNavData>& Entry : CollectionState->NavData)
			{
				const FNavigationInsightsNavData& Data = Entry.Value;
				Storage.PendingTiles += Data.Pending.GetAllocatedSize() + Data.DirtyMarkedTiles.GetAllocatedSize()
					+ Data.InvokerTiles.GetAllocatedSize();
				Storage.RunningTiles += Data.Running.GetAllocatedSize();
#if WITH_RECAST
				Storage.RecentTiles += Data.RecentTiles.GetAllocatedSize();
#endif
				Storage.BaselineAreas += Data.BaselineAreas.GetAllocatedSize();
				for (const FNavMeshDirtyDebugBox& Area : Data.BaselineAreas)
				{
					Storage.BaselineAreas += Area.SourceName.GetAllocatedSize() + Area.SourcePath.GetAllocatedSize()
						+ Area.MarkedTiles.GetAllocatedSize();
				}
				Storage.Stats += FNavigationInsightsTestAccess::GetAllocatedSize(Data.Stats);
			}
			for (const TPair<TWeakObjectPtr<UNavigationSystemV1>, FNavigationDirtyDebugRecorder>& Recorder : CollectionState->Recorders)
			{
				Storage.RecorderHistory += FNavigationInsightsTestAccess::GetAllocatedSize(Recorder.Value);
			}
		}
		AppendNavigationRecordingTestStorage(Storage);

		return Storage;
	}
