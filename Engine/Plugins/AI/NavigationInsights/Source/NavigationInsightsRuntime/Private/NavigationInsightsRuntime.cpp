// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationInsightsRuntimePrivate.h"

#include "AI/Navigation/NavigationDirtyArea.h"
#include "Async/Async.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CoreDelegates.h"
#include "NavigationData.h"
#include "NavigationDebugObserver.h"
#include "NavigationPathfindingTrace.h"
#include "NavigationPolygonRecordingControl.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshDirtyDebug.h"
#include "NavigationDirtyAreasController.h"
#include "NavMesh/NavMeshDirtyStats.h"
#include "NavMesh/NavigationTileDebug.h"
#include "ObjectTrace.h"
#include "Templates/UniquePtr.h"
#include "Trace/Trace.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_RECAST
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#endif

#include <atomic>

namespace UE::Navigation
{
	struct FNavigationDebugBuildTime
	{
		double Started = -1.;
		double WaitMilliseconds = -1.;
	};

	struct FNavigationInsightsNavData
	{
		FNavMeshDirtyStats Stats;
		/** Tiles a dirty request newly marked; the generator queues them after reporting the dirty areas. */
		TSet<FIntPoint> DirtyMarkedTiles;
		TSet<FIntPoint> InvokerRequestedTiles;
		/** Pending tiles that no dirty request marked. */
		TSet<FIntPoint> InvokerTiles;
		TMap<FIntPoint, double> Pending;
		TMap<FIntPoint, FNavigationDebugBuildTime> Running;
#if WITH_RECAST
		TMap<FNavTileRef, double> RecentTiles;
#endif
		TArray<FNavMeshDirtyDebugBox> BaselineAreas;
		double HistoryStart = 0.;
		double HistoryStartWorldTime = 0.;
		uint64 OmittedBaselineAreas = 0;
		bool bHasBaseline = false;
	};

	struct FNavigationInsightsState
	{
#if WITH_DEV_AUTOMATION_TESTS
		TSharedPtr<uint8> TestLifetime;
#endif
		TMap<TWeakObjectPtr<const ANavigationData>, FNavigationInsightsNavData> NavData;
		TMap<TWeakObjectPtr<UNavigationSystemV1>, FNavigationDirtyDebugRecorder> Recorders;
		float RecentTileDuration = 0.f;
	};

	static TUniquePtr<FNavigationInsightsState> CollectionState;
	static FDelegateHandle CollectionFrameHandle;
	static FDelegateHandle CollectionWorldTickHandle;
	static std::atomic<bool> bGateNotificationsEnabled{false};
	static std::atomic<bool> bGateUpdatePending{false};
	static std::atomic<bool> bNavigationInsightsEnabled{true};

	static void OnNavigationInsightsEnabledChanged(IConsoleVariable* Variable)
	{
		bNavigationInsightsEnabled.store(Variable->GetInt() != 0, std::memory_order_relaxed);
		if (IsInGameThread())
		{
			if (bGateNotificationsEnabled.load(std::memory_order_relaxed))
			{
				PollNavigationInsightsGates();
			}
		}
		else
		{
			RequestNavigationInsightsGateUpdate();
		}
	}

	static TAutoConsoleVariable<int32> CVarNavigationInsightsEnabled(
		TEXT("ai.debug.nav.Insights.Enabled"),
		1,
		TEXT("0 disables all Navigation Insights collection and channel enabling, hotfixable."),
		FConsoleVariableDelegate::CreateStatic(&OnNavigationInsightsEnabledChanged),
		ECVF_Default);

	bool IsNavigationInsightsEnabled()
	{
		return bNavigationInsightsEnabled.load(std::memory_order_relaxed);
	}

	void RequestNavigationInsightsGateUpdate()
	{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
		if (!bGateNotificationsEnabled.load(std::memory_order_relaxed)
			|| bGateUpdatePending.exchange(true, std::memory_order_relaxed))
		{
			return;
		}

		AsyncTask(ENamedThreads::GameThread, []()
		{
			bGateUpdatePending.store(false, std::memory_order_relaxed);
			if (bGateNotificationsEnabled.load(std::memory_order_relaxed))
			{
				PollNavigationInsightsGates();
			}
		});
#endif
	}

#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	void FNavigationInsightsChannel::OnToggled(bool bNewState)
	{
		RequestNavigationInsightsGateUpdate();
	}

	void FNavigationTilesChannel::OnToggled(bool bNewState)
	{
		if (!bNewState)
		{
			ClearNavigationEditorViewpoints();
		}
		FNavigationInsightsChannel::OnToggled(bNewState);
	}
#endif

	void InitializeNavigationInsightsGates()
	{
		bNavigationInsightsEnabled.store(CVarNavigationInsightsEnabled.GetValueOnGameThread() != 0, std::memory_order_relaxed);
		InitializeNavMeshDirtyStatsRequest();
		bGateNotificationsEnabled.store(true, std::memory_order_relaxed);
		PollNavigationInsightsGates();
	}

	void ShutdownNavigationInsightsGates()
	{
		bGateNotificationsEnabled.store(false, std::memory_order_relaxed);
		StopNavigationInsightsCollection();
	}
#if WITH_RECAST
	static void AddBaselineTile(FNavigationInsightsNavData& Data, const FIntPoint& Tile, ENavigationDebugTileState TileState)
	{
		if (TileState == ENavigationDebugTileState::Queued)
		{
			Data.Pending.FindOrAdd(Tile, -1.);
		}
		else
		{
			Data.Running.FindOrAdd(Tile);
		}
	}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationInsightsCollectionTestAccess.inl"
#endif
	static std::atomic<bool> bCollectionActive{false};
	static_assert(std::atomic<uint64>::is_always_lock_free);
	static_assert(std::atomic<bool>::is_always_lock_free);

	class FNavigationInsightsObserver final : public INavigationDebugObserver
	{
	public:
		void SampleNavigationSystem(UNavigationSystemV1& NavigationSystem);
		virtual void OnNavDataRegistered(ANavigationData* NavData) override;
		virtual void OnNavDataRemoved(ANavigationData* NavData) override;
		virtual void OnBeforeNavMeshReset(const ARecastNavMesh* NavMesh) override;
		virtual void OnDirtyAreaMarked(const ARecastNavMesh* NavMesh, const FNavigationDirtyArea& Area,
			TConstArrayView<FIntPoint> MarkedTiles) override;
		virtual void OnInvokerTilesRequested(const ARecastNavMesh* NavMesh, TConstArrayView<FNavMeshDirtyTileElement> Tiles) override;
		virtual void OnTileQueued(const ARecastNavMesh* NavMesh, const FIntPoint& Tile) override;
		virtual void OnTileBuildStarted(const ARecastNavMesh* NavMesh, const FIntPoint& Tile) override;
		virtual void OnTileBuildFinished(const ARecastNavMesh* NavMesh, const FIntPoint& Tile, double ActiveBuildSeconds) override;
		virtual void OnTileBuildCancelled(const ARecastNavMesh* NavMesh, const FIntPoint& Tile, ENavigationDebugTileState TileState) override;
		virtual void OnTileAdded(const ARecastNavMesh* NavMesh, const FNavTileRef& TileRef) override;
		virtual void OnTileRemoved(const ARecastNavMesh* NavMesh, const FNavTileRef& TileRef) override;
	};

	static FNavigationInsightsObserver InsightsObserver;

	static void SampleNavigationInsightsWorld(UWorld* World, ELevelTick TickType, float DeltaSeconds)
	{
		UNavigationSystemV1* const NavigationSystem = World ? UNavigationSystemV1::GetCurrent(World) : nullptr;
		if (NavigationSystem)
		{
			InsightsObserver.SampleNavigationSystem(*NavigationSystem);
		}
	}

	bool IsNavigationInsightsActive()
	{
		return bCollectionActive.load(std::memory_order_relaxed);
	}

	INavigationDebugObserver& GetNavigationInsightsObserver()
	{
		return InsightsObserver;
	}

	void CloseNavigationViewerWindows()
	{
		if (!CollectionState)
		{
			return;
		}

		for (TPair<TWeakObjectPtr<UNavigationSystemV1>, FNavigationDirtyDebugRecorder>& Recorder : CollectionState->Recorders)
		{
			Recorder.Value.CloseViewerWindows();
		}
	}

	double GetNavigationInsightsHistoryStart(const ANavigationData& NavData)
	{
		const FNavigationInsightsNavData* const Data = CollectionState ? CollectionState->NavData.Find(&NavData) : nullptr;

		return Data ? Data->HistoryStartWorldTime : 0.;
	}

	float GetNavMeshDirtyDebugRecentTileDuration()
	{
		const IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(
			TEXT("ai.nav.RecentlyBuildTileDisplayTime"));

		return Variable ? FMath::Clamp(Variable->GetFloat(), 0.f, 10.f) : 0.f;
	}

	bool StartNavigationInsightsCollection()
	{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
		if (!IsNavigationInsightsEnabled())
		{
			return false;
		}
		if (CollectionState)
		{
			return true;
		}

		CollectionState = MakeUnique<FNavigationInsightsState>();
		CollectionState->RecentTileDuration = GetNavMeshDirtyDebugRecentTileDuration();
		StartNavigationDirtyDebugRecording();
		if (!RegisterNavigationDebugObserver(InsightsObserver))
		{
			StopNavigationDirtyDebugRecording();
			CollectionState.Reset();

			return false;
		}

		bCollectionActive.store(true, std::memory_order_relaxed);
		CollectionWorldTickHandle = FWorldDelegates::OnWorldTickEnd.AddStatic(&SampleNavigationInsightsWorld);
		if (!CollectionFrameHandle.IsValid())
		{
			CollectionFrameHandle = FCoreDelegates::OnBeginFrame.AddStatic(&PollNavigationInsightsGates);
		}
		for (TObjectIterator<UNavigationSystemV1> NavigationSystem; NavigationSystem; ++NavigationSystem)
		{
			if (NavigationSystem->HasAnyFlags(RF_ClassDefaultObject))
			{
				continue;
			}

			CollectionState->Recorders.FindOrAdd(*NavigationSystem);
			for (ANavigationData* const NavData : NavigationSystem->NavDataSet)
			{
				if (NavData)
				{
					InsightsObserver.OnNavDataRegistered(NavData);
				}
			}

		}

		return true;
#else
		return false;
#endif
	}

	void StopNavigationInsightsCollection()
	{
		StopNavigationPathfindingRecording();
		FCoreDelegates::OnBeginFrame.Remove(CollectionFrameHandle);
		CollectionFrameHandle.Reset();
		FWorldDelegates::OnWorldTickEnd.Remove(CollectionWorldTickHandle);
		CollectionWorldTickHandle.Reset();
		ClearNavigationEditorViewpoints();
		IModularFeatures& Features = IModularFeatures::Get();
		const FName FeatureName = FNavigationPolygonRecordingExtension::LocalControlFeatureName;
		const int32 Count = Features.GetModularFeatureImplementationCount(FeatureName);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FNavigationPolygonRecordingExtension* const Extension =
				static_cast<FNavigationPolygonRecordingExtension*>(
					Features.GetModularFeatureImplementation(FeatureName, Index));
			if (Extension)
			{
				Extension->ReleaseIdleControl();
			}
		}

		if (!CollectionState)
		{
			return;
		}

		UnregisterNavigationDebugObserver(InsightsObserver);
		bCollectionActive.store(false, std::memory_order_relaxed);
		StopNavigationDirtyDebugRecording();
		CollectionState.Reset();
	}

	void PollNavigationInsightsGates()
	{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
		const bool bEnabled = IsNavigationInsightsEnabled();
		if (!bEnabled)
		{
			// Close any active viewer windows even when NavigationTiles was enabled directly without a recording control.
			CloseNavigationViewerWindows();
			ClearNavigationEditorViewpoints();
			FNavigationPolygonRecordingExtension::DisableAllOwnedChannels();
		}
		PollNavigationPathfindingRecording();
		PollNavigationPathfindingIdentities();
		const bool bWanted = bEnabled && (IsNavigationEventsChannelEnabled() || IsNavigationTileDebugEnabled()
			|| IsNavigationPathfindingEnabled()
			|| IsNavigationInsightsCollectionRequested());
		if (!bWanted)
		{
			StopNavigationInsightsCollection();

			return;
		}

		if (!StartNavigationInsightsCollection())
		{
			// An enabled request retries when another observer releases the slot.
			if (!CollectionFrameHandle.IsValid())
			{
				CollectionFrameHandle = FCoreDelegates::OnBeginFrame.AddStatic(&PollNavigationInsightsGates);
			}
			return;
		}

		PollNavigationDirtyDebugRecording();
		for (TPair<TWeakObjectPtr<UNavigationSystemV1>, FNavigationDirtyDebugRecorder>& Recorder : CollectionState->Recorders)
		{
			Recorder.Value.PollRecordingSinks();
		}

		CollectionState->RecentTileDuration = GetNavMeshDirtyDebugRecentTileDuration();
		for (auto Recorder = CollectionState->Recorders.CreateIterator(); Recorder; ++Recorder)
		{
			if (!Recorder.Key().IsValid())
			{
				Recorder.RemoveCurrent();
			}
		}

		for (auto NavData = CollectionState->NavData.CreateIterator(); NavData; ++NavData)
		{
			if (!NavData.Key().IsValid())
			{
				NavData.RemoveCurrent();
			}
		}
#endif
	}

	void FNavigationInsightsObserver::OnNavDataRegistered(ANavigationData* NavData)
	{
		if (!CollectionState)
		{
			return;
		}

		FNavigationInsightsNavData& Data = CollectionState->NavData.FindOrAdd(NavData);
		if (Data.bHasBaseline)
		{
			return;
		}

		Data.bHasBaseline = true;
		Data.HistoryStart = FPlatformTime::Seconds();
#if OBJECT_TRACE_ENABLED
		Data.HistoryStartWorldTime = FObjectTrace::GetObjectWorldElapsedTime(NavData);
#endif
#if WITH_RECAST
		const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(NavData);
		const FNavDataGenerator* const Generator = NavMesh ? NavMesh->GetGenerator() : nullptr;
		if (Generator)
		{
			static_cast<const FRecastNavMeshGenerator*>(Generator)->ForEachQueuedOrRunningTile(
				[&Data](const FIntPoint& Tile, ENavigationDebugTileState TileState)
				{
					AddBaselineTile(Data, Tile, TileState);
				});
		}
#endif
		const UNavigationSystemV1* const NavigationSystem = UNavigationSystemV1::GetCurrent(NavData->GetWorld());
		if (NavigationSystem)
		{
			for (const FNavigationDirtyArea& Area : NavigationSystem->GetDefaultDirtyAreasController().DirtyAreas)
			{
				AddNavigationInsightsBaselineDirtyArea(*NavData, Area.Bounds, static_cast<int32>(Area.Flags));
			}
		}
	}

	void FNavigationInsightsObserver::OnNavDataRemoved(ANavigationData* NavData)
	{
		if (!CollectionState)
		{
			return;
		}

		for (TPair<TWeakObjectPtr<UNavigationSystemV1>, FNavigationDirtyDebugRecorder>& Recorder : CollectionState->Recorders)
		{
			Recorder.Value.RecordRemoval(*NavData);
		}

		CollectionState->NavData.Remove(NavData);
	}

	void FNavigationInsightsObserver::SampleNavigationSystem(UNavigationSystemV1& NavigationSystem)
	{
		if (!CollectionState)
		{
			return;
		}

		FNavigationDirtyDebugRecorder& Recorder = CollectionState->Recorders.FindOrAdd(&NavigationSystem);
		for (ANavigationData* const NavData : NavigationSystem.NavDataSet)
		{
			if (NavData)
			{
				OnNavDataRegistered(NavData);
			}
		}

		const double Now = FPlatformTime::Seconds();
		const UWorld* const World = NavigationSystem.GetWorld();
		for (TPair<TWeakObjectPtr<const ANavigationData>, FNavigationInsightsNavData>& Data : CollectionState->NavData)
		{
			const ANavigationData* const NavData = Data.Key.Get();
			if (!NavData || NavData->GetWorld() != World)
			{
				continue;
			}

#if WITH_RECAST
			for (auto Tile = Data.Value.RecentTiles.CreateIterator(); Tile; ++Tile)
			{
				if (Now - Tile.Value() >= CollectionState->RecentTileDuration)
				{
					Tile.RemoveCurrent();
				}
			}
#endif

			Data.Value.Stats.RecordQueueSample(Now, Data.Value.Pending.Num() + Data.Value.Running.Num());
		}

		Recorder.Tick(NavigationSystem);
	}

#if WITH_RECAST
	static void RecordTileStateAfterCancellation(const ARecastNavMesh& NavMesh,
		const FIntPoint& Tile, const FNavigationInsightsNavData& Data)
	{
		if (!IsNavigationEventsChannelEnabled())
		{
			return;
		}

		const FNavigationDebugBuildTime* const Running = Data.Running.Find(Tile);
		const bool bPending = Data.Pending.Contains(Tile);
		if (Running || bPending)
		{
			FNavMeshDirtyDebugBox Event;
			Event.Kind = Running ?
				ENavMeshDirtyDebugBoxKind::RunningTile : ENavMeshDirtyDebugBoxKind::QueuedTile;
			Event.bQueuedByInvoker = !Running && Data.InvokerTiles.Contains(Tile);
			Event.bRunningBuildCancelled = !Running;
			Event.Tile = Tile;
			Event.Bounds = NavMesh.GetNavMeshTileBoundsFromCoord(Tile);
			Event.Time = FPlatformTime::Seconds();
			Event.WaitMilliseconds = Running ? Running->WaitMilliseconds : -1.;
			RecordNavMeshDirtyDebugEvent(NavMesh, Event);

			return;
		}

		// Cancellation clears work state; concrete geometry changes have their own removal callback.
		RecordNavMeshDirtyDebugTileRemoval(NavMesh, Tile, INDEX_NONE);
		TArray<FNavTileRef> TileRefs;
		NavMesh.GetNavMeshTilesAt(Tile.X, Tile.Y, TileRefs);
		if (!TileRefs.IsEmpty())
		{
			FNavMeshDirtyDebugBox Event;
			Event.Kind = ENavMeshDirtyDebugBoxKind::IdleTile;
			Event.Tile = Tile;
			Event.Bounds = NavMesh.GetNavMeshTileBoundsFromCoord(Tile);
			Event.Time = FPlatformTime::Seconds();
			RecordNavMeshDirtyDebugEvent(NavMesh, Event);
		}
	}
#endif

	void FNavigationInsightsObserver::OnTileRemoved(const ARecastNavMesh* NavMesh, const FNavTileRef& TileRef)
	{
#if WITH_RECAST
		if (!CollectionState)
		{
			return;
		}

		if (FNavigationInsightsNavData* const Data = CollectionState->NavData.Find(NavMesh))
		{
			Data->RecentTiles.Remove(TileRef);
		}

		FIntPoint Tile;
		int32 Layer = INDEX_NONE;
		if (!NavMesh->GetNavMeshTileXY(TileRef, Tile.X, Tile.Y, Layer))
		{
			return;
		}

		if (IsNavigationTileDebugEnabled())
		{
			for (TPair<TWeakObjectPtr<UNavigationSystemV1>, FNavigationDirtyDebugRecorder>& Recorder : CollectionState->Recorders)
			{
				Recorder.Value.RecordTileRemoval(*NavMesh, Tile, Layer);
			}
		}

		RecordNavMeshDirtyDebugTileRemoval(*NavMesh, Tile, Layer);
#endif
	}

	void FNavigationInsightsObserver::OnBeforeNavMeshReset(const ARecastNavMesh* NavMesh)
	{
#if WITH_RECAST
		if (!CollectionState)
		{
			return;
		}

		TArray<FNavTileRef> Tiles;
		NavMesh->GetAllNavMeshTiles(Tiles);
		for (const FNavTileRef& TileRef : Tiles)
		{
			OnTileRemoved(NavMesh, TileRef);
		}

		if (FNavigationInsightsNavData* const Data = CollectionState->NavData.Find(NavMesh))
		{
			Data->InvokerRequestedTiles.Reset();
			Data->RecentTiles.Empty();
			Data->BaselineAreas.Empty();
			Data->OmittedBaselineAreas = 0;
			Data->Stats.ResetTransientGeometry();
		}
#endif
	}

	void FNavigationInsightsObserver::OnDirtyAreaMarked(const ARecastNavMesh* NavMesh, const FNavigationDirtyArea& Area,
		TConstArrayView<FIntPoint> MarkedTiles)
	{
#if WITH_RECAST
		if (!CollectionState || MarkedTiles.IsEmpty())
		{
			return;
		}

		FNavigationInsightsNavData& Data = CollectionState->NavData.FindOrAdd(NavMesh);
		TSet<FIntPoint> UniqueTiles;
		TArray<FIntPoint> Tiles;
		for (const FIntPoint& Tile : MarkedTiles)
		{
			bool bAlreadyMarked = false;
			UniqueTiles.Add(Tile, &bAlreadyMarked);
			if (bAlreadyMarked)
			{
				continue;
			}
			Tiles.Add(Tile);

			const bool bPending = Data.Pending.Contains(Tile);
			if (bPending)
			{
				Data.DirtyMarkedTiles.Remove(Tile);
			}
			else
			{
				Data.DirtyMarkedTiles.Add(Tile);
			}
			const bool bWasInvokerQueued = Data.InvokerTiles.Remove(Tile) > 0;
			if (bWasInvokerQueued && bPending)
			{
				FNavMeshDirtyDebugBox Event;
				Event.Kind = ENavMeshDirtyDebugBoxKind::QueuedTile;
				Event.Tile = Tile;
				Event.Bounds = NavMesh->GetNavMeshTileBoundsFromCoord(Tile);
				Event.Time = FPlatformTime::Seconds();
				RecordNavMeshDirtyDebugEvent(*NavMesh, Event);
			}
		}

		const double Now = FPlatformTime::Seconds();
		FNavMeshDirtyStatsCounts Counts;
		Counts.DirtyEvents = 1;
		Counts.TileMarks = Tiles.Num();
		Data.Stats.RecordDirtyArea(Area, Counts, Now);
		const FNavMeshDirtyDebugBox& Event = Data.Stats.RecordDirtyGeometry(Area, Now, Tiles, Tiles.Num());
		RecordNavMeshDirtyDebugEvent(*NavMesh, Event);
		RecordNavMeshDirtyMarkedTiles(*NavMesh, Event, Tiles);
#endif
	}

	void FNavigationInsightsObserver::OnInvokerTilesRequested(const ARecastNavMesh* NavMesh, TConstArrayView<FNavMeshDirtyTileElement> Tiles)
	{
#if WITH_RECAST
		if (!CollectionState)
		{
			return;
		}

		FNavigationInsightsNavData& Data = CollectionState->NavData.FindOrAdd(NavMesh);
		Data.InvokerRequestedTiles.Reset();
		for (const FNavMeshDirtyTileElement& Tile : Tiles)
		{
			if (!Data.Pending.Contains(Tile.Coordinates))
			{
				Data.InvokerRequestedTiles.Add(Tile.Coordinates);
			}
		}
#endif
	}

	void FNavigationInsightsObserver::OnTileQueued(const ARecastNavMesh* NavMesh, const FIntPoint& Tile)
	{
#if WITH_RECAST
		if (!CollectionState)
		{
			return;
		}

		FNavigationInsightsNavData& Data = CollectionState->NavData.FindOrAdd(NavMesh);
		const bool bHasDirtyArea = Data.DirtyMarkedTiles.Remove(Tile) > 0;
		const bool bQueuedByInvoker = Data.InvokerRequestedTiles.Remove(Tile) > 0 && !bHasDirtyArea;
		if (Data.Pending.Contains(Tile))
		{
			return;
		}

		const double Now = FPlatformTime::Seconds();
		Data.Pending.Add(Tile, Now);
		if (bQueuedByInvoker)
		{
			Data.InvokerTiles.Add(Tile);
		}

		FNavMeshDirtyDebugBox Event;
		Event.Kind = ENavMeshDirtyDebugBoxKind::QueuedTile;
		Event.bQueuedByInvoker = bQueuedByInvoker;
		Event.Tile = Tile;
		Event.Bounds = NavMesh->GetNavMeshTileBoundsFromCoord(Tile);
		Event.Time = Now;
		RecordNavMeshDirtyDebugEvent(*NavMesh, Event);
#endif
	}

	void FNavigationInsightsObserver::OnTileBuildStarted(const ARecastNavMesh* NavMesh, const FIntPoint& Tile)
	{
#if WITH_RECAST
		if (!CollectionState)
		{
			return;
		}

		FNavigationInsightsNavData& Data = CollectionState->NavData.FindOrAdd(NavMesh);
		const double Now = FPlatformTime::Seconds();
		const double* const Queued = Data.Pending.Find(Tile);
		FNavigationDebugBuildTime Timing;
		Timing.Started = Now;
		Timing.WaitMilliseconds = Queued && *Queued >= 0. ? FMath::Max(0., Now - *Queued) * 1000. : -1.;
		Data.Running.Add(Tile, Timing);
		Data.InvokerRequestedTiles.Remove(Tile);
		Data.Pending.Remove(Tile);
		Data.InvokerTiles.Remove(Tile);
		FNavMeshDirtyDebugBox Event;
		Event.Kind = ENavMeshDirtyDebugBoxKind::RunningTile;
		Event.Tile = Tile;
		Event.Bounds = NavMesh->GetNavMeshTileBoundsFromCoord(Tile);
		Event.Time = Now;
		Event.WaitMilliseconds = Timing.WaitMilliseconds;
		RecordNavMeshDirtyDebugEvent(*NavMesh, Event);
#endif
	}

	void FNavigationInsightsObserver::OnTileBuildFinished(const ARecastNavMesh* NavMesh, const FIntPoint& Tile, double ActiveBuildSeconds)
	{
#if WITH_RECAST
		FNavigationInsightsNavData* const Data = CollectionState ? CollectionState->NavData.Find(NavMesh) : nullptr;
		if (!Data)
		{
			return;
		}

		const double Now = FPlatformTime::Seconds();
		const FNavigationDebugBuildTime* const Timing = Data->Running.Find(Tile);
		FNavMeshDirtyDebugBox Event;
		Event.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
		Event.Tile = Tile;
		Event.Bounds = NavMesh->GetNavMeshTileBoundsFromCoord(Tile);
		Event.Time = Now;
#if OBJECT_TRACE_ENABLED
		Event.WorldTimeStamp = FObjectTrace::GetObjectWorldElapsedTime(NavMesh);
#else
		const UWorld* const World = NavMesh->GetWorld();
		Event.WorldTimeStamp = World ? World->GetTimeSeconds() : 0.;
#endif
		Event.BuildMilliseconds = ActiveBuildSeconds >= 0. ? ActiveBuildSeconds * 1000. :
			Timing && Timing->Started >= 0. ? (Now - Timing->Started) * 1000. : -1.;
		Event.WaitMilliseconds = Timing ? Timing->WaitMilliseconds : -1.;
		Data->Stats.RecordTileCompleted(Event.BuildMilliseconds);
		const FNavMeshDirtyDebugBox& Completed = Data->Stats.RecordCompletedGeometry(Event);
		RecordNavMeshDirtyDebugEvent(*NavMesh, Completed);
		Data->Running.Remove(Tile);
		if (Data->Pending.Contains(Tile))
		{
			Event.Kind = ENavMeshDirtyDebugBoxKind::QueuedTile;
			Event.bQueuedByInvoker = Data->InvokerTiles.Contains(Tile);
			Event.BuildMilliseconds = -1.;
			Event.WaitMilliseconds = -1.;
			RecordNavMeshDirtyDebugEvent(*NavMesh, Event);
		}
#endif
	}

	void FNavigationInsightsObserver::OnTileBuildCancelled(const ARecastNavMesh* NavMesh, const FIntPoint& Tile, ENavigationDebugTileState TileState)
	{
#if WITH_RECAST
		FNavigationInsightsNavData* const Data = CollectionState ? CollectionState->NavData.Find(NavMesh) : nullptr;
		if (Data)
		{
			if (TileState == ENavigationDebugTileState::Queued)
			{
				Data->InvokerTiles.Remove(Tile);
				Data->DirtyMarkedTiles.Remove(Tile);
			}

			const int32 Removed = TileState == ENavigationDebugTileState::Queued ?
				Data->Pending.Remove(Tile) : Data->Running.Remove(Tile);
			if (Removed > 0)
			{
				RecordTileStateAfterCancellation(*NavMesh, Tile, *Data);
			}
		}
#endif
	}

	void FNavigationInsightsObserver::OnTileAdded(const ARecastNavMesh* NavMesh, const FNavTileRef& TileRef)
	{
#if WITH_RECAST
		if (CollectionState && TileRef.IsValid() && CollectionState->RecentTileDuration > 0.f)
		{
			CollectionState->NavData.FindOrAdd(NavMesh).RecentTiles.Add(TileRef, FPlatformTime::Seconds());
		}
#endif
	}

	bool IsNavigationInsightsTileRecentlyBuilt(const ARecastNavMesh& NavMesh, uint64 TileRef)
	{
#if WITH_RECAST
		const FNavigationInsightsNavData* const Data = CollectionState ? CollectionState->NavData.Find(&NavMesh) : nullptr;
		const double* const Time = Data ? Data->RecentTiles.Find(FNavTileRef(TileRef)) : nullptr;
		if (Time && CollectionState->RecentTileDuration > 0.f)
		{
			return FPlatformTime::Seconds() - *Time < CollectionState->RecentTileDuration;
		}
#endif
		return false;
	}

	void AddNavigationInsightsBaselineDirtyArea(const ANavigationData& NavData, const FBox& Bounds, int32 Flags)
	{
		if (!CollectionState)
		{
			return;
		}

		FNavigationInsightsNavData& Data = CollectionState->NavData.FindOrAdd(&NavData);
		if (Data.BaselineAreas.Num() >= FNavMeshDirtyStats::MaxDirtyEvents)
		{
			++Data.OmittedBaselineAreas;

			return;
		}

		FNavMeshDirtyDebugBox& Event = Data.BaselineAreas.AddDefaulted_GetRef();
		Event.Bounds = Bounds;
		Event.Flags = Flags;
		Event.Time = -1.;
		Event.SourceName = UE::Navigation::GetSourcelessDirtyAreaName(Flags);
	}

	FNavMeshDirtyStatsSnapshot GetNavMeshDirtyStatsSnapshot(
		const ANavigationData& NavData, double Now, int32 MaxRows)
	{
		const FNavigationInsightsNavData* const Data = CollectionState ? CollectionState->NavData.Find(&NavData) : nullptr;
		if (!Data)
		{
			return FNavMeshDirtyStatsSnapshot();
		}

		FNavMeshDirtyStatsSnapshot Snapshot = Data->Stats.GetSnapshot(Now, MaxRows);
		Snapshot.PendingTiles = Data->Pending.Num();
		Snapshot.RunningTiles = Data->Running.Num();

		return Snapshot;
	}

	FNavMeshDirtyDebugSnapshot GetNavMeshDirtyIssuesSnapshot(const ANavigationData& NavData, double Now)
	{
		return GetNavMeshDirtyDebugSnapshot(NavData, Now, MAX_int32);
	}

	FNavMeshDirtyDebugSnapshot GetNavMeshDirtyDebugSnapshot(const ANavigationData& NavData,
		double Now, int32 MaxBoxes)
	{
		const FNavigationInsightsNavData* const Data = CollectionState ? CollectionState->NavData.Find(&NavData) : nullptr;
		if (!Data)
		{
			return FNavMeshDirtyDebugSnapshot();
		}

		MaxBoxes = FMath::Max(0, MaxBoxes);
		FNavMeshDirtyDebugSnapshot Snapshot = Data->Stats.GetDebugSnapshot(Now, MaxBoxes);
		Snapshot.Stats = GetNavMeshDirtyStatsSnapshot(NavData, Now, MAX_int32);
		TArray<FNavMeshDirtyDebugBox> History = MoveTemp(Snapshot.Boxes);
		const auto AppendBox = [&Snapshot, MaxBoxes](const FNavMeshDirtyDebugBox& Box)
		{
			if (Snapshot.Boxes.Num() < MaxBoxes)
			{
				Snapshot.Boxes.Add(Box);
			}
			else
			{
				++Snapshot.OmittedBoxes;
			}
		};
#if WITH_RECAST
		const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(&NavData);
		if (NavMesh)
		{
			for (const TPair<FIntPoint, double>& Tile : Data->Pending)
			{
				FNavMeshDirtyDebugBox Box;
				Box.Kind = ENavMeshDirtyDebugBoxKind::QueuedTile;
				Box.bQueuedByInvoker = Data->InvokerTiles.Contains(Tile.Key);
				Box.Tile = Tile.Key;
				Box.Time = Tile.Value;
				Box.WaitMilliseconds = Tile.Value >= 0. ? FMath::Max(0., Now - Tile.Value) * 1000. : -1.;
				Box.Bounds = NavMesh->GetNavMeshTileBoundsFromCoord(Tile.Key);
				AppendBox(Box);
			}

			for (const TPair<FIntPoint, FNavigationDebugBuildTime>& Tile : Data->Running)
			{
				FNavMeshDirtyDebugBox Box;
				Box.Kind = ENavMeshDirtyDebugBoxKind::RunningTile;
				Box.Tile = Tile.Key;
				Box.Time = Tile.Value.Started;
				Box.WaitMilliseconds = Tile.Value.WaitMilliseconds;
				Box.Bounds = NavMesh->GetNavMeshTileBoundsFromCoord(Tile.Key);
				AppendBox(Box);
			}
		}
#endif
		for (const FNavMeshDirtyDebugBox& Box : History)
		{
			AppendBox(Box);
		}
		for (const FNavMeshDirtyDebugBox& Area : Data->BaselineAreas)
		{
			const UNavigationSystemV1* const NavigationSystem = UNavigationSystemV1::GetCurrent(NavData.GetWorld());
			if (!NavigationSystem || NavigationSystem->GetDefaultDirtyAreasController().DirtyAreas.ContainsByPredicate(
				[&Area](const FNavigationDirtyArea& PendingArea)
				{
					return PendingArea.Bounds.Equals(Area.Bounds) && static_cast<int32>(PendingArea.Flags) == Area.Flags;
				}))
			{
				AppendBox(Area);
			}
		}

		const UNavigationSystemV1* const NavigationSystem = UNavigationSystemV1::GetCurrent(NavData.GetWorld());
		if (!NavigationSystem || NavigationSystem->HasDirtyAreasQueued())
		{
			Snapshot.OmittedBoxes += static_cast<int32>(FMath::Min<uint64>(
				Data->OmittedBaselineAreas, MAX_int32 - Snapshot.OmittedBoxes));
		}

		return Snapshot;
	}
}
