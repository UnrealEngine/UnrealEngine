// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProfilingDebugging/MetricsTrace.h"
#include "UObject/ObjectTrace.h"

#if UE_TRACE_METRICS_ENABLED

#include "DeviceProfiles/DeviceProfileManager.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Misc/App.h"
#include "Misc/DelayedAutoRegister.h"
#include "RHIFeatureLevel.h"
#include "RHIGlobals.h"
#include "RHIStats.h"
#include "RHIStrings.h"
#include "UnrealEngine.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "WorldPartition/WorldPartitionRuntimeHash.h"

namespace UE::Trace::Private
{

static void OutputRHIMetrics(const FMetricsCollectionContext& Context)
{
	if (!GDynamicRHI || GUsingNullRHI)
	{
		return;
	}

	Context.OutputMetricText("Identity.RHI", GDynamicRHI->GetName());
	Context.OutputMetricText("Identity.GPUAdapter", GRHIAdapterName);

	FString FeatureLevelName;
	GetFeatureLevelName(GMaxRHIFeatureLevel, FeatureLevelName);
	Context.OutputMetricText("Identity.FeatureLevel", FeatureLevelName);

	Context.OutputMetric("RHI.TexturePoolBytes", int64(GRHIGlobals.StreamingTextureMemorySizeInKB) * 1024, EMetricUnit::Bytes);
	Context.OutputMetric("RHI.NonPoolTextureBytes", int64(GRHIGlobals.NonStreamingTextureMemorySizeInKB) * 1024, EMetricUnit::Bytes);
	Context.OutputMetric("RHI.BufferBytes", int64(GRHIGlobals.BufferMemorySize), EMetricUnit::Bytes);
	// Only some RHIs track uniform buffers; the others leave this at 0.
	if (GRHIGlobals.UniformBufferMemorySize > 0)
	{
		Context.OutputMetric("RHI.UniformBufferBytes", int64(GRHIGlobals.UniformBufferMemorySize), EMetricUnit::Bytes);
	}

	// A cached copy: it does not query the driver or wait on the RHI thread.
	FRHIMemoryStats MemoryStats;
	RHIGetMemoryStats(MemoryStats);
	if (MemoryStats.IsValid())
	{
		Context.OutputMetric("GPU.LocalBudget", int64(MemoryStats.BudgetLocal), EMetricUnit::Bytes);
		Context.OutputMetric("GPU.LocalUsed", int64(MemoryStats.UsedLocal), EMetricUnit::Bytes);
		Context.OutputMetric("GPU.LocalDemoted", int64(MemoryStats.DemotedLocal), EMetricUnit::Bytes);
		Context.OutputMetric("GPU.SystemBudget", int64(MemoryStats.BudgetSystem), EMetricUnit::Bytes);
		Context.OutputMetric("GPU.SystemUsed", int64(MemoryStats.UsedSystem), EMetricUnit::Bytes);
	}
}

static void OutputDeviceMetrics(const FMetricsCollectionContext& Context)
{
	Context.OutputMetricText("Identity.DeviceProfile", UDeviceProfileManager::Get().GetActiveDeviceProfileName());

	// In the editor GSystemResolution follows r.SetRes, which its viewports ignore.
	if (GIsEditor)
	{
		return;
	}

	Context.OutputMetric("Display.ResolutionX", int64(GSystemResolution.ResX), EMetricUnit::Count);
	Context.OutputMetric("Display.ResolutionY", int64(GSystemResolution.ResY), EMetricUnit::Count);
}

static UWorld* FindGameWorld()
{
	if (!GEngine)
	{
		return nullptr;
	}

	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		// Not IsGameWorld, which also accepts the preview worlds of editor tools. Single-process PIE runs its server world next
		// to the client worlds.
		UWorld* World = WorldContext.World();
		if (World
			&& (WorldContext.WorldType == EWorldType::Game || WorldContext.WorldType == EWorldType::PIE)
			&& World->GetNetMode() != NM_DedicatedServer)
		{
			return World;
		}
	}
	return nullptr;
}

static void OutputWorldMetrics(const FMetricsCollectionContext& Context)
{
	const UWorld* World = FindGameWorld();
	if (!World)
	{
		return;
	}

	// Not GetActorCount: destroyed actors leave empty slots in their level until the next garbage collection.
	int32 NumActors = 0;
	for (const ULevel* Level : World->GetLevels())
	{
		for (const TObjectPtr<AActor>& Actor : Level->Actors)
		{
			NumActors += Actor ? 1 : 0;
		}
	}
	Context.OutputMetric("World.NumActors", NumActors, EMetricUnit::Count);
	Context.OutputMetric("World.NumLevels", World->GetLevels().Num(), EMetricUnit::Count);

	int32 NumStreamingLevelsVisible = 0;
	for (const ULevelStreaming* StreamingLevel : World->GetStreamingLevels())
	{
		if (StreamingLevel && StreamingLevel->GetLevelStreamingState() == ELevelStreamingState::LoadedVisible)
		{
			++NumStreamingLevelsVisible;
		}
	}
	Context.OutputMetric("World.NumStreamingLevels", World->GetStreamingLevels().Num(), EMetricUnit::Count);
	Context.OutputMetric("World.NumStreamingLevelsVisible", NumStreamingLevelsVisible, EMetricUnit::Count);
	Context.OutputMetric("World.NumStreamingLevelsLoading", World->GetNumStreamingLevelsBeingLoaded(), EMetricUnit::Count);

	if (const AGameStateBase* GameState = World->GetGameState())
	{
		Context.OutputMetric("World.NumPlayerStates", GameState->PlayerArray.Num(), EMetricUnit::Count);
	}

	const UWorldPartition* WorldPartition = World->GetWorldPartition();
	if (WorldPartition && WorldPartition->RuntimeHash)
	{
		int32 NumCells = 0;
		int32 NumCellsLoaded = 0;
		int32 NumCellsActivated = 0;
		WorldPartition->RuntimeHash->ForEachStreamingCells([&NumCells, &NumCellsLoaded, &NumCellsActivated](const UWorldPartitionRuntimeCell* Cell)
			{
				++NumCells;
				const EWorldPartitionRuntimeCellState State = Cell->GetCurrentState();
				NumCellsLoaded += State != EWorldPartitionRuntimeCellState::Unloaded ? 1 : 0;
				NumCellsActivated += State == EWorldPartitionRuntimeCellState::Activated ? 1 : 0;
				return true;
			});
		Context.OutputMetric("WorldPartition.NumCells", NumCells, EMetricUnit::Count);
		Context.OutputMetric("WorldPartition.NumCellsLoaded", NumCellsLoaded, EMetricUnit::Count);
		Context.OutputMetric("WorldPartition.NumCellsActivated", NumCellsActivated, EMetricUnit::Count);
		Context.OutputMetric("WorldPartition.NumStreamingSources", WorldPartition->GetStreamingSources().Num(), EMetricUnit::Count);
	}
}

/** Cheap reads of cached values; fine for any collection. */
static void OutputEngineMetrics(const FMetricsCollectionContext& Context)
{
	if (!FApp::CanEverRender())
	{
		return;
	}

	OutputRHIMetrics(Context);
	OutputDeviceMetrics(Context);
}

/** Loops over actors, streaming levels and World Partition cells, so memory snapshots only. */
static void OutputEngineSnapshotMetrics(const FMetricsCollectionContext& Context)
{
	// The figures are meant for client and editor snapshots; dedicated servers are left out.
	if (!FApp::CanEverRender())
	{
		return;
	}

	OutputWorldMetrics(Context);
}

static FDelayedAutoRegisterHelper GRegisterEngineMetrics(EDelayedRegisterRunPhase::EndOfEngineInit, []()
	{
		FMetricsTrace::AddContributor(NAME_None, FMetricsContributor::CreateStatic(&OutputEngineMetrics));
#if UE_UOBJECT_TRACE_ENABLED
		FMetricsTrace::AddContributor(FUObjectTrace::GetSnapshotMetricsReason(), FMetricsContributor::CreateStatic(&OutputEngineSnapshotMetrics));
#endif
	});

} // namespace UE::Trace::Private

#endif // UE_TRACE_METRICS_ENABLED
