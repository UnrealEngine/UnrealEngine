// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "RenderGraphDefinitions.h"
#include "SceneRenderingAllocator.h"
#include "Skinning/SkinningCacheAlgorithms.h"
#include "SkinningSceneExtensionInterface.h"

#if RHI_RAYTRACING
#include "LocalVertexFactory.h"
#include "RayTracingDynamicGeometryUpdateManager.h"
#include "Skinning/SkinningCacheRayTracingGeometry.h"
#endif

namespace UE::SkinningCache
{
	class FLODSources;
}

namespace UE::SkinningCache::Private
{
	struct FRayTracingStats
	{
		uint64 EntryBytes = 0;
		uint64 BLASBytes = 0;
		uint64 AdmittedBytes = 0;
		uint64 BudgetBytes = 0;
		int64 AdmittedSlots = 0;
		int64 SlotsWithBLAS = 0;
		int64 BuiltSlots = 0;
		int64 RebuiltMovedSlots = 0;
		int64 OverBudgetSlots = 0;
		int64 StaticPoseInstances = 0;
		int64 MissingViews = 0;
		int64 UnbuiltWithinBudget = 0;
	};

#if RHI_RAYTRACING
	enum class ERayTracingSetup : uint8
	{
		Pending,
		Ready,
		Unsupported,
	};

	struct FLODRayTracingState
	{
		FRayTracingGeometryPool Geometries;
		TArray<FRayTracingSlotGeometry> Slots;
	};

	struct FRayTracingState
	{
		TBitArray<> ActiveSlots;
		TArray<uint32> SlotGroupInstances;
		TArray<uint32> SlotGroupOffsets;

		static uint32 GetOutOfRangeSlotGroup(uint32 NumSlots)
		{
			return NumSlots;
		}

		static int32 GetNumSlotGroupOffsets(uint32 NumSlots)
		{
			return int32(GetOutOfRangeSlotGroup(NumSlots)) + 2;
		}

		bool HasSlotGroups(uint32 NumSlots) const
		{
			return SlotGroupOffsets.Num() == GetNumSlotGroupOffsets(NumSlots);
		}

		TConstArrayView<uint32> GetGroupInstances(uint32 Group) const
		{
			const uint32 FirstInstance = SlotGroupOffsets[Group];
			return MakeArrayView(SlotGroupInstances).Slice(FirstInstance, SlotGroupOffsets[Group + 1] - FirstInstance);
		}

		TArray<FSkinningRayTracingSlot> RayTracedSlots;
		TArray<uint32> StaticPoseInstanceIndices;
		uint32 NumPlansSinceRelevant = 0;
	};

	struct FPrimitiveLOD;
	struct FPrimitive;
	class FPrimitiveLODs;
	class FPlanDemand;

#endif
}

#if RHI_RAYTRACING
/** Ray traced slots within the ray tracing budget, their BLASes over the cache's entries, initial builds and refits. */
namespace UE::SkinningCache::RayTracing
{
	using Private::FLODRayTracingState;
	using Private::FPlanDemand;
	using Private::FPrimitive;
	using Private::FPrimitiveLOD;
	using Private::FPrimitiveLODs;
	using Private::FRayTracingGeometryPool;
	using Private::FRayTracingStats;
	using FLODs = TSparseArray<TUniquePtr<FPrimitiveLOD>>;
	using FPrimitives = TSparseArray<TUniquePtr<FPrimitive>>;

	/** BLAS work handed between plans and renders, and geometries released once renders no longer read them. */
	class FGeometryUpdates
	{
	public:
		// Registration

		void ResizeLOD(FPrimitiveLOD& LOD, uint32 NumSlots);
		void ReleaseGeometries(FLODRayTracingState& RayTracing);

		/** Initial builds not yet requested by a render go back to unbuilt (their LODs may be removed or reused). */
		void CancelInitialBuilds(FLODs& LODs);

		// Plan

		void Reclaim(FLODs& LODs);

		/** Returns whether a geometry could not be created. */
		bool UpdateBLASes(
			FRHICommandListBase& RHICmdList,
			FPrimitiveLOD& LOD,
			const TBitArray<SceneRenderingBitArrayAllocator>& RayTraceSlots,
			FRHIBuffer* StorageBuffer,
			FRayTracingStats& Stats);

		/** The LOD must have ray tracing state. */
		void AddRefits(
			FPrimitiveLOD& LOD,
			bool bStartsDeformationInputs,
			TConstArrayView<float> SlotPriorities,
			TArray<Budget::FRayTracingBuildCandidate, SceneRenderingAllocator>& OutBuildCandidates,
			FRayTracingStats& Stats);

		/** Returns whether candidates were left out. */
		bool SelectInitialBuilds(FLODs& LODs, TArrayView<Budget::FRayTracingBuildCandidate> BuildCandidates, bool bCompactsStorage);

		// Renders that ray trace

		void SetGatheredPrimitives(TConstArrayView<int32> PrimitiveHandles, int32 MaxPrimitiveHandle, TConstArrayView<SceneData::FPrimitiveId> ScenePrimitiveIds);
		void GetRequests(FLODs& LODs, TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits);
		void AddDispatchPasses(
			FRDGBuilder& GraphBuilder,
			FStorage& Storage,
			FLODs& LODs,
			TConstArrayView<FRayTracingExternalUpdateRequest> BuildRequests,
			TConstArrayView<FRayTracingExternalUpdateRequest> GrantedRefitRequests,
			TArray<FRDGBufferRef, SceneRenderingAllocator>& OutBuildInputs);

	private:
		void ReleaseGeometry(FLODRayTracingState& RayTracing, uint32 Slot);

		TArray<TPair<FRayTracingGeometryPool*, int32>> DeferredGeometryReleases;
		/** Selected by the plan; requested by the next render that ray traces. */
		TArray<FSlotRef> InitialBuilds;
		/** Requested by a render; the next plan marks them built. */
		TArray<FSlotRef> ScheduledBuilds;
		/** Requested by every render while built and marked for update. */
		TArray<FSlotRef> RefitSlots;
		TBitArray<> GatheredPrimitives;
		uint32 NumRefitRequests = 0;
	};

	// Per primitive and LOD (no queued work)

	void SetActiveSlots(FPrimitive& Primitive, const TBitArray<SceneRenderingBitArrayAllocator>& Requested);

	void ResizePrimitive(FPrimitive& Primitive, uint32 NumSlots);

	void SetupLODs(const FPrimitive& Primitive, FPrimitiveLODs PrimitiveLODs, const FLODSources& LODSources, int32 MinResidentLOD);

	void GroupSlotInstances(FPrimitive& Primitive, TConstArrayView<uint32> InstanceSkinningData, int32 NumInstances);

	void UpdateRelevance(FPrimitive& Primitive, bool bIsNearRayTracedView);

	void AdmitSlots(FPrimitives& Primitives, FLODs& LODs, TConstArrayView<FLODRange> SelectableLODs, FPlanDemand& Demand, FRayTracingStats& Stats);

	void RequestEntries(const FPrimitive& Primitive, FLODs& LODs, FPlanDemand& Demand);

	void PublishView(FPrimitive& Primitive, const FLODs& LODs, TConstArrayView<int8> AdmittedLODs, bool bHasUnselectedBuilds, FRayTracingStats& Stats);

	EBLASState GetBLASState(const FPrimitive& Primitive, const FLODs& LODs, int32 LODIndex, uint32 Slot);

#if !UE_BUILD_SHIPPING
	void AuditLOD(const FPrimitiveLOD& LOD, TArray<FString>& OutErrors);
#endif
}
#endif
