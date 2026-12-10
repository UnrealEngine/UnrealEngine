// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

class FRawStaticIndexBuffer16or32Interface;
class FSkeletalMeshLODRenderData;
class FSkeletalMeshRenderData;

namespace UE::SkinningCache
{
	class FLODSources;
	class FVertexStreamBinder;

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
		int64 MissingEntries = 0;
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

	/**
	 * A geometry from the LOD's template reading MaxVertices positions of VertexBufferStride bytes
	 * at VertexBufferOffset of VertexBuffer. Null when creation fails.
	 */
	TUniquePtr<FSkinnedRayTracingGeometry> CreateSkinnedRayTracingGeometry(
		FRHICommandListBase& RHICmdList,
		const FRayTracingGeometryInitializer& Template,
		FRHIBuffer* VertexBuffer,
		uint32 VertexBufferOffset,
		uint32 VertexBufferStride,
		uint32 MaxVertices,
		FName DebugName,
		int32 LODIndex,
		uint32 Slot);

	/** What every slot's BLAS at a LOD shares. */
	struct FLODRayTracingSetup
	{
		FRayTracingGeometryInitializer GeometryTemplate;
		TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> UniformBuffer;
		uint64 NumBLASBytesPerSlot = 0;
		uint32 NumTrianglesPerSlot = 0;
		uint32 NumVertices = 0;

		/** Advances when a replacing setup enables other segments. */
		uint32 SegmentsGeneration = 0;
	};

	/** Bytes of a slot's geometry at the LOD: its BLAS, plus its evaluated vertex buffer with bHasWPO. */
	uint64 GetNumGeometryBytesPerSlot(const FLODRayTracingSetup& Setup, bool bHasWPO);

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

		/** The shared reference-pose BLAS the static pose instances trace; INDEX_NONE when the primitive holds none. */
		int32 ReferencePoseHandle = INDEX_NONE;
		uint32 NumPlansSinceReferencePoseUsed = 0;

		/**
		 * Set when creating the BLAS failed: the LOD has no triangles or ray tracing geometry can't be created.
		 * The primitive retries only after a hand-off to a new mesh object; until then its static pose instances
		 * trace the render data's static geometry when that is valid.
		 */
		bool bHasReferencePoseFailure = false;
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

	/** The LOD's reference pose as a BLAS initializer: one segment per section, enabled where IsSectionRayTraced. */
	FRayTracingGeometryInitializer MakeReferencePoseInitializer(
		const FSkeletalMeshRenderData& RenderData,
		const FSkeletalMeshLODRenderData& LODData,
		const FRawStaticIndexBuffer16or32Interface& IndexBuffer,
		TFunctionRef<bool(int32 SectionIndex)> IsSectionRayTraced);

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
		 * Slots of primitives with world position offsets (bHasWPO) never refit or become build candidates.
		 */
		void UpdateSlots(
			FPrimitive& Primitive,
			const FLODs& LODs,
			FPlanDemand& Demand,
			TArray<Budget::FRayTracingBuildCandidate, SceneRenderingAllocator>& OutBuildCandidates,
			TArray<FSlotRef, SceneRenderingAllocator>& OutUnbuiltSlots);

		/**
		 * Once the plan's storage buffer is committed: creates the geometries of unbuilt slots without one, and of all unbuilt slots
		 * that read the buffer when it was replaced, then publishes their primitives' views. Refits of the next render point at the replaced buffer.
		 * Returns whether every geometry was created; a slot whose creation failed has none until a later plan creates it.
		 */
		bool CreateGeometries(FRHICommandListBase& RHICmdList, TConstArrayView<FSlotRef> UnbuiltSlots, const FLODs& LODs, FRHIBuffer* StorageBuffer, bool bIsStorageReplaced);

		void SelectInitialBuilds(TArrayView<Budget::FRayTracingBuildCandidate> BuildCandidates, bool bCompactsStorage);

		/**
		 * While a single mesh primitive has static pose instances, holds a reference-pose BLAS of its coarsest LOD (shared per mesh)
		 * and queues its build for this frame. Releases it once it has been unused for a while.
		 */
		void UpdateReferencePose(FRHICommandListBase& RHICmdList, FPrimitive& Primitive);

		/** The primitive's reference-pose BLAS, built before any render traces it; null when it holds none. */
		const FRayTracingGeometry* GetReferencePoseGeometry(const FPrimitive& Primitive) const;

#if !UE_BUILD_SHIPPING
		void AuditReferencePoses(const FPrimitives& Primitives, TArray<FString>& OutErrors) const;

		/** Reports world position offset slots that are initial builds, refits or held slots, or whose LODs have no vertex streams. */
		void AuditWorldPositionOffsetSlots(const FPrimitives& Primitives, const FVertexStreamBinder* Binder, TArray<FString>& OutErrors) const;
#endif

		/** Bytes of all geometries and their evaluated vertex buffers, including released ones not yet reclaimed. */
		uint64 GetNumGeometryBytes() const
		{
			return NumGeometryBytes;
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
		using FReferencePoseKey = TPair<const FSkeletalMeshRenderData*, int32>;

		struct FReferencePose
		{
			FReferencePoseKey Key;
			TUniquePtr<FSkinnedRayTracingGeometry> Geometry;
			int32 NumUsers = 0;
			EBLASState State = EBLASState::Unbuilt;
		};

		void ReleaseSlot(FRayTracingSlot& Slot);

		/**
		 * Returns whether the primitive holds one. Leaves it without one while the LOD's buffers are not ready, and after a failure
		 * to create the BLAS (which marks the failure).
		 */
		bool AcquireReferencePose(FRHICommandListBase& RHICmdList, FPrimitive& Primitive);
		void ReleaseReferencePose(FPrimitive& Primitive);

		TSharedRef<FStorage> Storage;
		TArray<TUniquePtr<FSkinnedRayTracingGeometry>> ReleasedGeometries;
		TArray<TUniquePtr<FRWBuffer>> ReleasedEvaluatedVertexBuffers;
		/** Selected by the plan; requested by the next render that ray traces. */
		TArray<FSlotRef> InitialBuilds;
		struct FRefitSlot
		{
			FSlotRef Ref;
			int32 PrimitiveIndex = INDEX_NONE;
		};

		/** Requested by every render while built and marked for update. Renders skip slots of primitives they didn't gather before reading them. */
		TArray<FRefitSlot> RefitSlots;
		/** Built and not marked for update: requested only by the render that moves geometries to a replaced storage buffer. */
		TArray<FSlotRef> HeldSlots;
		/** By scene primitive index. */
		TBitArray<> GatheredPrimitives;
		uint64 NumGeometryBytes = 0;
		/** Built geometries read a replaced storage buffer until their next refit, which the next render requests regardless of the budget. */
		bool bHasReplacedStorageBuffer = false;

		TSparseArray<FReferencePose> ReferencePoses;
		/** By render data and LOD; every pooled reference pose has a geometry. */
		TMap<FReferencePoseKey, int32> ReferencePoseHandles;
		/** The pending reference poses, queued by the plan; requested by the next render that ray traces. */
		TArray<int32> ReferencePoseBuilds;
	};

	// Per primitive (no queued work)

	void SetupLODs(const FPrimitive& Primitive, FPrimitiveLODs PrimitiveLODs, const FLODSources& LODSources, int32 MinResidentLOD);

	void GroupSlotInstances(FPrimitive& Primitive, TConstArrayView<uint32> InstanceSkinningData, int32 NumInstances);

	void UpdateRelevance(FPrimitive& Primitive, bool bIsNearRayTracedView);

	/** The primitive was near a ray traced view within the last plans. */
	bool IsRelevant(const FPrimitive& Primitive);

	/** The ray tracing budget, unlimited when it is 0. */
	uint64 GetMaxRequiredEntryBytes();

	/**
	 * Whether admission considers a slot whose instances' finest LOD is FinestLOD (MAX_int8 without instances): slots with
	 * instances, and every slot of a primitive without an active slot provider.
	 */
	bool IsCandidateSlot(const FPrimitive& Primitive, int32 FinestLOD);

	/**
	 * Adds the entries only ray traced that a relevant primitive's slots lack at the LODs admission selects from FinestLODs
	 * within the budget (by slot, the finest LOD of its instances; MAX_int8 without instances).
	 */
	void AddToRequiredStorage(FStorage::FRequiredSize& EntriesSize, const FPrimitive& Primitive, const FLODs& LODs, TConstArrayView<int8> FinestLODs, FLODRange SelectableLODs);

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
