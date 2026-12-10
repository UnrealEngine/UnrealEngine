// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCache.h"

#include "Async/Async.h"
#include "Misc/CoreDelegates.h"

// stat SkinningCache: one storage serves raster and ray tracing entries. Accumulators: each scene's cache reports its changes, so the
// stats total all scenes instead of the last scene updated. CSV values are per scene update.
DECLARE_MEMORY_STAT(TEXT("Storage: Used"), STAT_SkinningCache_StorageUsed, STATGROUP_SkinningCache);
DECLARE_MEMORY_STAT(TEXT("Storage: Committed"), STAT_SkinningCache_StorageCommitted, STATGROUP_SkinningCache);

DECLARE_MEMORY_STAT(TEXT("Raster: Budget"), STAT_SkinningCacheRaster_Budget, STATGROUP_SkinningCache);
DECLARE_MEMORY_STAT(TEXT("Raster: Entry Memory"), STAT_SkinningCacheRaster_EntryMemory, STATGROUP_SkinningCache);
DECLARE_MEMORY_STAT(TEXT("Raster: Adjacency Memory"), STAT_SkinningCacheRaster_AdjacencyMemory, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Cached Primitives"), STAT_SkinningCacheRaster_CachedPrimitives, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Over Budget Primitives (required)"), STAT_SkinningCacheRaster_OverBudgetPrimitives, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Rejected Primitives (over budget)"), STAT_SkinningCacheRaster_RejectedPrimitives, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Ineligible Primitives"), STAT_SkinningCacheRaster_IneligiblePrimitives, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Cached Instances"), STAT_SkinningCacheRaster_CachedInstances, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Entries"), STAT_SkinningCacheRaster_Entries, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Skinned Entries"), STAT_SkinningCacheRaster_SkinnedEntries, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Held Entries (not visible)"), STAT_SkinningCacheRaster_HeldEntries, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Missing Adjacencies (skinned tangents)"), STAT_SkinningCacheRaster_MissingAdjacencies, STATGROUP_SkinningCache);

#if RHI_RAYTRACING
DECLARE_MEMORY_STAT(TEXT("Ray Tracing: Budget"), STAT_SkinningCacheRayTracing_Budget, STATGROUP_SkinningCache);
DECLARE_MEMORY_STAT(TEXT("Ray Tracing: Vertex Memory (own entries)"), STAT_SkinningCacheRayTracing_VertexMemory, STATGROUP_SkinningCache);
DECLARE_MEMORY_STAT(TEXT("Ray Tracing: BLAS Memory"), STAT_SkinningCacheRayTracing_BLASMemory, STATGROUP_SkinningCache);
DECLARE_MEMORY_STAT(TEXT("Ray Tracing: Admitted Memory"), STAT_SkinningCacheRayTracing_AdmittedMemory, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Admitted Slots"), STAT_SkinningCacheRayTracing_AdmittedSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Over Budget Slots"), STAT_SkinningCacheRayTracing_OverBudgetSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Static Pose Instances"), STAT_SkinningCacheRayTracing_StaticPoseInstances, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Missing Views (not ray traced)"), STAT_SkinningCacheRayTracing_MissingViews, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Missing Entries (storage full)"), STAT_SkinningCacheRayTracing_MissingEntries, STATGROUP_SkinningCache);
#endif

CSV_DEFINE_CATEGORY(SkinningRasterCache, true);
CSV_DEFINE_CATEGORY(SkinningCache, true);

namespace UE::SkinningCache
{
	// Required primitives cached over the raster budget in all scenes, shown on screen like other out-of-budget warnings.
	static std::atomic<int64> GOverBudgetPrimitives = 0;

	static FCriticalSection GOnScreenMessageLock;
	static int32 GNumCaches = 0;
	static FDelegateHandle GOnScreenMessageHandle;

	static void AddOnScreenMessages(FCoreDelegates::FSeverityMessageMap& OutMessages)
	{
		static const IConsoleVariable* BudgetMB = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Skinning.Cache.Raster.BudgetMB"));
		const int64 NumPrimitives = GOverBudgetPrimitives.load(std::memory_order_relaxed);
		if (NumPrimitives > 0)
		{
			OutMessages.Add(FCoreDelegates::EOnScreenMessageSeverity::Warning, FText::FromString(FString::Printf(
				TEXT("Skinning cache raster budget exceeded (r.Skinning.Cache.Raster.BudgetMB %d): %lld required primitives cached over budget."),
				BudgetMB ? BudgetMB->GetInt() : 0, NumPrimitives)));
		}
	}

	static void ReconcileOnScreenMessage()
	{
		FScopeLock Lock(&GOnScreenMessageLock);
		if (GNumCaches > 0 && !GOnScreenMessageHandle.IsValid())
		{
			GOnScreenMessageHandle = FCoreDelegates::OnGetOnScreenMessages.AddStatic(&AddOnScreenMessages);
		}
		else if (GNumCaches == 0 && GOnScreenMessageHandle.IsValid())
		{
			FCoreDelegates::OnGetOnScreenMessages.Remove(GOnScreenMessageHandle);
			GOnScreenMessageHandle.Reset();
		}
	}

	static void ChangeNumCaches(int32 Delta)
	{
		{
			FScopeLock Lock(&GOnScreenMessageLock);
			GNumCaches += Delta;
		}

		if (IsInGameThread())
		{
			ReconcileOnScreenMessage();
		}
		else
		{
			AsyncTask(ENamedThreads::GameThread, &ReconcileOnScreenMessage);
		}
	}

	void AddCacheOnScreenMessage()
	{
		ChangeNumCaches(1);
	}

	void RemoveCacheOnScreenMessage()
	{
		ChangeNumCaches(-1);
	}
}

void FSkinningCache::ReportFrameStats(const FStats& Stats)
{
	// Per-render counters are recorded where they happen.
	CSV_CUSTOM_STAT(SkinningRasterCache, UsedMB, float(double(Stats.Raster.EntryBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, StorageUsedMB, float(double(Stats.StorageUsedBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, StorageCommittedMB, float(double(Stats.StorageCommittedBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, AdjacencyMB, float(double(Stats.Raster.AdjacencyBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, Entries, int32(Stats.Raster.Entries), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, SkinnedEntries, int32(Stats.Raster.SkinnedEntries), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, HeldEntries, int32(Stats.Raster.HeldEntries), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, RestartedEntries, int32(Stats.Raster.RestartedEntries), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, OverBudgetPrimitives, int32(Stats.Raster.OverBudgetPrimitives), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, MissingAdjacencies, int32(Stats.Raster.MissingAdjacencies), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, RepeatedSkins, int32(Stats.Raster.RepeatedSkins), ECsvCustomStatOp::Set);
	ensureMsgf(Stats.Raster.RepeatedSkins == 0, TEXT("Skinning cache: a later plan of the frame skinned %lld entries again without a pose update."), Stats.Raster.RepeatedSkins);
#if !UE_BUILD_SHIPPING
	NumMissingAdjacencies += uint64(Stats.Raster.MissingAdjacencies);
	NumRepeatedSkins += uint64(Stats.Raster.RepeatedSkins);
#endif
#if RHI_RAYTRACING
	CSV_CUSTOM_STAT(SkinningCache, AdmittedMB, float(double(Stats.RayTracing.AdmittedBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, AdmittedSlots, int32(Stats.RayTracing.AdmittedSlots), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, OverBudgetSlots, int32(Stats.RayTracing.OverBudgetSlots), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, StaticPoseInstances, int32(Stats.RayTracing.StaticPoseInstances), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, MissingViews, int32(Stats.RayTracing.MissingViews), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, MissingRayTracingEntries, int32(Stats.RayTracing.MissingEntries), ECsvCustomStatOp::Set);
#if !UE_BUILD_SHIPPING
	NumMissingRayTracingViews += uint64(Stats.RayTracing.MissingViews);
#endif
#endif
	ReportStats(Stats);
}

#define SKINNING_CACHE_REPORT_DWORD(Stat, Field) \
	if (Stats.Field > ReportedStats.Field) \
	{ \
		INC_DWORD_STAT_BY(Stat, uint32(Stats.Field - ReportedStats.Field)); \
	} \
	else if (Stats.Field < ReportedStats.Field) \
	{ \
		DEC_DWORD_STAT_BY(Stat, uint32(ReportedStats.Field - Stats.Field)); \
	}

#define SKINNING_CACHE_REPORT_MEMORY(Stat, Field) \
	if (Stats.Field > ReportedStats.Field) \
	{ \
		INC_MEMORY_STAT_BY(Stat, Stats.Field - ReportedStats.Field); \
	} \
	else if (Stats.Field < ReportedStats.Field) \
	{ \
		DEC_MEMORY_STAT_BY(Stat, ReportedStats.Field - Stats.Field); \
	}

void FSkinningCache::ReportStats(const FStats& Stats)
{
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRaster_Budget, Raster.BudgetBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRaster_EntryMemory, Raster.EntryBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRaster_AdjacencyMemory, Raster.AdjacencyBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCache_StorageUsed, StorageUsedBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCache_StorageCommitted, StorageCommittedBytes);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_CachedPrimitives, Raster.CachedPrimitives);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_OverBudgetPrimitives, Raster.OverBudgetPrimitives);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_RejectedPrimitives, Raster.RejectedPrimitives);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_IneligiblePrimitives, Raster.IneligiblePrimitives);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_CachedInstances, Raster.CachedInstances);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_Entries, Raster.Entries);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_SkinnedEntries, Raster.SkinnedEntries);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_HeldEntries, Raster.HeldEntries);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_MissingAdjacencies, Raster.MissingAdjacencies);

#if RHI_RAYTRACING
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRayTracing_Budget, RayTracing.BudgetBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRayTracing_VertexMemory, RayTracing.EntryBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRayTracing_BLASMemory, RayTracing.BLASBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRayTracing_AdmittedMemory, RayTracing.AdmittedBytes);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_AdmittedSlots, RayTracing.AdmittedSlots);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_OverBudgetSlots, RayTracing.OverBudgetSlots);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_StaticPoseInstances, RayTracing.StaticPoseInstances);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_MissingViews, RayTracing.MissingViews);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_MissingEntries, RayTracing.MissingEntries);
#endif

	UE::SkinningCache::GOverBudgetPrimitives.fetch_add(Stats.Raster.OverBudgetPrimitives - ReportedStats.Raster.OverBudgetPrimitives, std::memory_order_relaxed);

	ReportedStats = Stats;
}

#undef SKINNING_CACHE_REPORT_DWORD
#undef SKINNING_CACHE_REPORT_MEMORY
