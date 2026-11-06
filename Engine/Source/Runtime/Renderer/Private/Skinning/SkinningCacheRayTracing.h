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
#include "RayTracingGeometry.h"
#endif

namespace UE::SkinningCache
{
	class FLODSources;

	struct FRayTracingStats
	{
		uint64 EntryBytes = 0;
		uint64 BLASBytes = 0;
		uint64 AdmittedBytes = 0;
		uint64 BudgetBytes = 0;
		int64 AdmittedSlots = 0;
		int64 OverBudgetSlots = 0;
		int64 StaticPoseInstances = 0;
		int64 MissingViews = 0;
	};

#if RHI_RAYTRACING
	class FSkinnedRayTracingGeometry final : public FRayTracingGeometry
	{
	public:
		virtual ~FSkinnedRayTracingGeometry() override;

		virtual void InitResource(FRHICommandListBase& RHICmdList) override;

		/** Builds are requested by the cache (initial builds and refits), not at creation. */
		virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
	};

	/** A geometry over the entry at VertexBufferOffset of VertexBuffer, from the LOD's template; null when creation fails. */
	TUniquePtr<FSkinnedRayTracingGeometry> CreateSkinnedRayTracingGeometry(
		FRHICommandListBase& RHICmdList,
		const FRayTracingGeometryInitializer& Template,
		FRHIBuffer* VertexBuffer,
		uint32 VertexBufferOffset,
		int32 LODIndex,
		uint32 Slot);

	/** What every slot's BLAS at a LOD shares. */
	struct FLODRayTracingSetup
	{
		FRayTracingGeometryInitializer GeometryTemplate;
		TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> UniformBuffer;
		uint64 NumBLASBytesPerSlot = 0;
		uint32 NumTrianglesPerSlot = 0;
	};

	struct FRayTracingState
	{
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

		/** Each slot has at most one BLAS, at the LOD the budget admitted. */
		TArray<FRayTracingSlot> Slots;
		TArray<FSkinningRayTracingSlot> RayTracedSlots;
		TArray<uint32> StaticPoseInstanceIndices;
		uint32 NumPlansSinceRelevant = 0;
	};

	struct FPrimitiveLOD;
	class FPrimitiveLODs;
	class FPlanDemand;

#endif
}

#if RHI_RAYTRACING
/** Ray traced slots within the ray tracing budget, their BLASes over the cache's entries, initial builds and refits. */
namespace UE::SkinningCache::RayTracing
{
	using FLODs = TSparseArray<TUniquePtr<FPrimitiveLOD>>;
	using FPrimitives = TSparseArray<TUniquePtr<FPrimitive>>;

	/** BLAS work handed between plans and renders, and geometries released once renders no longer read them. */
	class FGeometryUpdates final : public IRayTracingExternalGeometryUpdater
	{
	public:
		explicit FGeometryUpdates(TSharedRef<FStorage> InStorage);

		// Registration

		void ResizePrimitive(FPrimitive& Primitive, uint32 NumSlots);
		void ReleaseGeometries(FPrimitive& Primitive);

		/** Initial builds not yet requested by a render go back to unbuilt, and refits are dropped (their primitives may be released). */
		void CancelRequests();

		// Plan

		void Reclaim();

		/**
		 * Releases and rebuilds the primitive's BLASes at their admitted LODs (after its entries were resized), and moves slots to
		 * other LODs. Built BLASes refit; unbuilt slots, with or without a geometry, become initial build candidates.
		 */
		void UpdateSlots(
			FPrimitive& Primitive,
			const FLODs& LODs,
			FPlanDemand& Demand,
			TArray<Budget::FRayTracingBuildCandidate, SceneRenderingAllocator>& OutBuildCandidates,
			TArray<FSlotRef, SceneRenderingAllocator>& OutUnbuiltSlots);

		/**
		 * Once the plan's storage buffer is committed: creates the geometries of unbuilt slots without one, and of all unbuilt slots
		 * when the buffer was replaced, then publishes their primitives' views. Refits of the next render point at the replaced buffer.
		 * Returns whether every geometry was created; a slot whose creation failed has none until a later plan creates it.
		 */
		bool CreateGeometries(FRHICommandListBase& RHICmdList, TConstArrayView<FSlotRef> UnbuiltSlots, const FLODs& LODs, FRHIBuffer* StorageBuffer, bool bIsStorageReplaced);

		void SelectInitialBuilds(TArrayView<Budget::FRayTracingBuildCandidate> BuildCandidates, bool bCompactsStorage);

		/** Bytes of all geometries, including released ones not yet reclaimed. */
		uint64 GetNumBLASBytes() const
		{
			return NumBLASBytes;
		}

		// IRayTracingExternalGeometryUpdater (each render that ray traces)

		virtual void SetGatheredPrimitives(TConstArrayView<SceneData::FPrimitiveId> GatheredPrimitives) override;
		virtual void GetRequests(TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits) override;
		virtual void AddDispatchPasses(
			FRDGBuilder& GraphBuilder,
			ERDGPassFlags ComputePassFlags,
			const TRDGUniformBufferRef<FSceneUniformParameters>& SceneUniformBuffer,
			TConstArrayView<FRayTracingExternalUpdateRequest> Builds,
			TConstArrayView<FRayTracingExternalUpdateRequest> GrantedRefits,
			TArray<FRDGBufferRef, SceneRenderingAllocator>& OutBuildInputs) override;

	private:
		void ReleaseSlot(FRayTracingSlot& Slot);

		TSharedRef<FStorage> Storage;
		TArray<TUniquePtr<FSkinnedRayTracingGeometry>> ReleasedGeometries;
		/** Selected by the plan; requested by the next render that ray traces. */
		TArray<FSlotRef> InitialBuilds;
		/** Requested by every render while built and marked for update. */
		TArray<FSlotRef> RefitSlots;
		/** By scene primitive index. */
		TBitArray<> GatheredPrimitives;
		uint64 NumBLASBytes = 0;
		/** Built geometries read a replaced storage buffer until their next refit, which the next render requests regardless of the budget. */
		bool bHasReplacedStorageBuffer = false;
	};

	// Per primitive (no queued work)

	void SetupLODs(const FPrimitive& Primitive, FPrimitiveLODs PrimitiveLODs, const FLODSources& LODSources, int32 MinResidentLOD);

	void GroupSlotInstances(FPrimitive& Primitive, TConstArrayView<uint32> InstanceSkinningData, int32 NumInstances);

	void UpdateRelevance(FPrimitive& Primitive, bool bIsNearRayTracedView);

	void AdmitSlots(
		FPrimitives& Primitives,
		FLODs& LODs,
		TConstArrayView<FLODRange> SelectableLODs,
		FQueryActiveSlots QueryActiveSlots,
		FPlanDemand& Demand,
		FRayTracingStats& Stats);

	void RequestEntries(const FPrimitive& Primitive, FLODs& LODs, FPlanDemand& Demand);

	/** Returns whether the primitive has a view: its instances are grouped by slot. */
	bool PublishView(FPrimitive& Primitive, const FLODs& LODs);

#if !UE_BUILD_SHIPPING
	void AuditPrimitive(const FPrimitive& Primitive, const FLODs& LODs, TArray<FString>& OutErrors);
#endif
}
#endif
