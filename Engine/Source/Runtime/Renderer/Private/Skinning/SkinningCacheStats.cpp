// Copyright Epic Games, Inc. All Rights Reserved.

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
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Candidate Primitives"), STAT_SkinningCacheRaster_CandidatePrimitives, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Cached Primitives"), STAT_SkinningCacheRaster_CachedPrimitives, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Rejected Primitives (over budget)"), STAT_SkinningCacheRaster_RejectedPrimitives, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Cached Instances"), STAT_SkinningCacheRaster_CachedInstances, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Raster: Reference Pose Entries (over budget)"), STAT_SkinningCacheRaster_ReferencePoseEntries, STATGROUP_SkinningCache);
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
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Active Slots"), STAT_SkinningCacheRayTracing_ActiveSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Built Slots"), STAT_SkinningCacheRayTracing_BuiltSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Shared Slots (read raster entries)"), STAT_SkinningCacheRayTracing_SharedSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Over Budget Slots"), STAT_SkinningCacheRayTracing_OverBudgetSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Fallback Instances (static geometry)"), STAT_SkinningCacheRayTracing_FallbackInstances, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Missing Views (not ray traced)"), STAT_SkinningCacheRayTracing_MissingViews, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing: Unbuilt Within Budget (static reference pose)"), STAT_SkinningCacheRayTracing_UnbuiltWithinBudget, STATGROUP_SkinningCache);
#endif

CSV_DEFINE_CATEGORY(SkinningRasterCache, true);
CSV_DEFINE_CATEGORY(SkinningCache, true);

namespace UE::SkinningCache::Private
{
	// Instances drawing the reference pose over all scenes, shown on screen like other out-of-budget warnings.
	static std::atomic<int64> GReferencePoseEntries = 0;

	static FCriticalSection GOnScreenMessageLock;
	static int32 GNumCaches = 0;
	static FDelegateHandle GOnScreenMessageHandle;

	static void AddOnScreenMessages(FCoreDelegates::FSeverityMessageMap& OutMessages)
	{
		static const IConsoleVariable* BudgetMB = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Skinning.Cache.Raster.BudgetMB"));
		const int64 NumEntries = GReferencePoseEntries.load(std::memory_order_relaxed);
		if (NumEntries > 0)
		{
			OutMessages.Add(FCoreDelegates::EOnScreenMessageSeverity::Warning, FText::FromString(FString::Printf(
				TEXT("Skinning cache raster budget exceeded (r.Skinning.Cache.Raster.BudgetMB %d): %lld cache entries missing, their instances draw in the reference pose."),
				BudgetMB ? BudgetMB->GetInt() : 0, NumEntries)));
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

void FSkinningCache::ReportFrameStats()
{
	// Per-render counters are recorded where they happen.
	CSV_CUSTOM_STAT(SkinningRasterCache, UsedMB, float(double(CurrentStats.Raster.EntryBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, StorageUsedMB, float(double(CurrentStats.StorageUsedBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, StorageCommittedMB, float(double(CurrentStats.StorageCommittedBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, AdjacencyMB, float(double(CurrentStats.Raster.AdjacencyBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, Entries, int32(CurrentStats.Raster.Entries), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, SkinnedEntries, int32(CurrentStats.Raster.SkinnedEntries), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, HeldEntries, int32(CurrentStats.Raster.HeldEntries), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, ReferencePoseEntries, int32(CurrentStats.Raster.ReferencePoseEntries), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, MissingAdjacencies, int32(CurrentStats.Raster.MissingAdjacencies), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningRasterCache, RepeatedSkins, int32(CurrentStats.Raster.RepeatedSkins), ECsvCustomStatOp::Set);
	ensureMsgf(CurrentStats.Raster.RepeatedSkins == 0, TEXT("Skinning cache: a later plan of the frame skinned %lld entries again without a pose update."), CurrentStats.Raster.RepeatedSkins);
#if !UE_BUILD_SHIPPING
	NumMissingAdjacencies += uint64(CurrentStats.Raster.MissingAdjacencies);
	NumRepeatedSkins += uint64(CurrentStats.Raster.RepeatedSkins);
#endif
#if RHI_RAYTRACING
	CSV_CUSTOM_STAT(SkinningCache, AdmittedMB, float(double(CurrentStats.RayTracing.AdmittedBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, AdmittedSlots, int32(CurrentStats.RayTracing.AdmittedSlots), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, OverBudgetSlots, int32(CurrentStats.RayTracing.OverBudgetSlots), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, SharedSlots, int32(CurrentStats.RayTracing.SharedSlots), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, FallbackInstances, int32(CurrentStats.RayTracing.FallbackInstances), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, MissingViews, int32(CurrentStats.RayTracing.MissingViews), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningCache, UnbuiltWithinBudget, int32(CurrentStats.RayTracing.UnbuiltWithinBudget), ECsvCustomStatOp::Set);
#if !UE_BUILD_SHIPPING
	NumMissingRayTracingViews += uint64(CurrentStats.RayTracing.MissingViews);
	NumUnbuiltRayTracingSlots += uint64(CurrentStats.RayTracing.UnbuiltWithinBudget);
#endif
#endif
	ReportStats(CurrentStats);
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
	using namespace UE::SkinningCache::Private;

	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRaster_Budget, Raster.BudgetBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRaster_EntryMemory, Raster.EntryBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRaster_AdjacencyMemory, Raster.AdjacencyBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCache_StorageUsed, StorageUsedBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCache_StorageCommitted, StorageCommittedBytes);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_CandidatePrimitives, Raster.CandidatePrimitives);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_CachedPrimitives, Raster.CachedPrimitives);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_RejectedPrimitives, Raster.RejectedPrimitives);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_CachedInstances, Raster.CachedInstances);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_ReferencePoseEntries, Raster.ReferencePoseEntries);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_Entries, Raster.Entries);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_SkinnedEntries, Raster.SkinnedEntries);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_HeldEntries, Raster.HeldEntries);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRaster_MissingAdjacencies, Raster.MissingAdjacencies);

#if RHI_RAYTRACING
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRayTracing_Budget, RayTracing.BudgetBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRayTracing_VertexMemory, RayTracing.VertexBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRayTracing_BLASMemory, RayTracing.BLASBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCacheRayTracing_AdmittedMemory, RayTracing.AdmittedBytes);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_AdmittedSlots, RayTracing.AdmittedSlots);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_ActiveSlots, RayTracing.ActiveSlots);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_BuiltSlots, RayTracing.BuiltSlots);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_SharedSlots, RayTracing.SharedSlots);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_OverBudgetSlots, RayTracing.OverBudgetSlots);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_FallbackInstances, RayTracing.FallbackInstances);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_MissingViews, RayTracing.MissingViews);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCacheRayTracing_UnbuiltWithinBudget, RayTracing.UnbuiltWithinBudget);
#endif

	GReferencePoseEntries.fetch_add(Stats.Raster.ReferencePoseEntries - ReportedStats.Raster.ReferencePoseEntries, std::memory_order_relaxed);

	ReportedStats = Stats;
}

#undef SKINNING_CACHE_REPORT_DWORD
#undef SKINNING_CACHE_REPORT_MEMORY
