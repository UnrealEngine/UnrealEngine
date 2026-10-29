// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RenderGraphDefinitions.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RHIDefinitions.h"
#include "SceneRenderingAllocator.h"
#include "SkeletalRenderPublic.h"
#include "Skinning/SkinningCacheAlgorithms.h"
#include "Skinning/SkinningCacheInstances.h"
#include "Skinning/SkinningCacheRecomputeTangents.h"
#include "Skinning/SkinningCacheSkinPass.h"
#include "Skinning/SkinningCacheStorage.h"
#include "Skinning/SkinningCacheTypes.h"
#include "Skinning/SkinningCacheValidation.h"
#include "Skinning/SkinningCacheVertexStreams.h"
#include "Skinning/SkinningDynamicMeshBounds.h"
#include "Skinning/SkinningTransformProvider.h"
#include "SkinningCacheDefinitions.h"
#include "SkinningSceneExtensionInterface.h"
#include "Stats/Stats.h"
#include "Tasks/Task.h"

#if RHI_RAYTRACING
#include "LocalVertexFactory.h"
#include "RayTracingDynamicGeometryUpdateManager.h"
#include "Skinning/SkinningCacheRayTracingGeometry.h"
#endif

DECLARE_STATS_GROUP(TEXT("SkinningCache"), STATGROUP_SkinningCache, STATCAT_Advanced);
CSV_DECLARE_CATEGORY_EXTERN(SkinningRasterCache);
CSV_DECLARE_CATEGORY_EXTERN(SkinningCache);

class FInstanceSceneDataBuffers;
class FSkinningDeformationInputs;
class FRDGBuilder;
class FScene;
class FSceneUniformParameters;
class FViewInfo;
class FSkinningCache;

namespace UE::SkinningCache
{
	namespace RecomputeTangents
	{
		class FAdjacencyRegistry;
	}

	struct FLODSourceKey
	{
		const FSkeletalMeshLODRenderData* LODRenderData = nullptr;
		const FRHIBuffer* SkinWeights = nullptr;

		bool operator==(const FLODSourceKey& Other) const = default;
	};

	inline uint32 GetTypeHash(const FLODSourceKey& Key)
	{
		return HashCombineFast(PointerHash(Key.LODRenderData), PointerHash(Key.SkinWeights));
	}

	FLODSourceKey MakeLODSourceKey(const FSkeletalMeshLODRenderData& LODData, const FSkinWeightVertexBufferInfo& SkinWeights);

	class FLODSources
	{
	public:
		int32 AddReference(const FLODSourceKey& Key);

		int32 Add(const FLODSourceKey& Key, FLODSource&& Source, FBoneLayout&& BoneLayout, RecomputeTangents::FSource&& RecomputeTangents);

		void Release(int32 Handle);

		const FLODSource& operator[](int32 Handle) const
		{
			return Entries[Handle].Source;
		}

		const FLODSourceKey& GetKey(int32 Handle) const
		{
			return Entries[Handle].Key;
		}

		const FBoneLayout& GetBoneLayout(int32 Handle) const
		{
			return Entries[Handle].BoneLayout;
		}

		const RecomputeTangents::FSource& GetRecomputeTangents(int32 Handle) const
		{
			return Entries[Handle].RecomputeTangents;
		}

		int32 Num() const
		{
			return Entries.Num();
		}

		int32 GetMaxIndex() const
		{
			return Entries.GetMaxIndex();
		}

	private:
		struct FEntry
		{
			FLODSource Source;
			FBoneLayout BoneLayout;
			RecomputeTangents::FSource RecomputeTangents;
			FLODSourceKey Key;
			uint32 NumReferences = 0;
		};

		TSparseArray<FEntry> Entries;
		TMap<FLODSourceKey, int32> Handles;
	};

	enum class EVisualizeMode : uint8
	{
		EntryState = 1,
		LOD = 2,
		RayTracingUse = 3,
	};

	struct FVisualizationDraw
	{
		const FSkeletalMeshLODRenderData* LODData = nullptr;
		int32 LODIndex = 0;
		uint32 FirstInstance = 0;
		uint32 NumInstances = 0;
		RecomputeTangents::EMode RecomputeMode = RecomputeTangents::EMode::Off;
		TArray<UE::HLSL::FClothSectionHeader> ClothSections;
	};

	struct FPlanCapacities
	{
		FSkinningCacheInstances::FStateCapacities States;
		TOptional<FStorage::FRequiredSize> RequiredStorageSize;
		uint32 NumDynamicMeshBoundsSlots = 0;
	};

	struct FUpdatePacket
	{
		explicit FUpdatePacket(FSkinningDynamicMeshBounds& DynamicMeshBounds)
			: DynamicMeshBoundsAllocator(DynamicMeshBounds)
		{
		}

		UE::Tasks::FTask SelectTask;
		UE::Tasks::FTask PlanTask;
		UE::Tasks::FTask StateUploadTask;
		FPlanCapacities Capacities;

		TArray<TPair<int32, TBitArray<SceneRenderingBitArrayAllocator>*>, SceneRenderingAllocator> ActiveSlots;
		TArray<UE::SkinningCache::EPoseUpdate, SceneRenderingAllocator> PoseUpdates;
		TArray<FSlotWriteDispatch> SlotWriteDispatches;
		TArray<FSkinSpan> SkinSpans;
		TArray<uint32> SlotWrites;
		TArray<UE::HLSL::FClothSectionHeader> ClothSections;
		TArray<FCompressedBoneTransform> BoneTransforms;
		FSkinningDynamicMeshBounds::FAllocator DynamicMeshBoundsAllocator;
		TArray<RecomputeTangents::FGatherDispatch> GatherDispatches;
		TArray<FRDGBufferRef, SceneRenderingAllocator> BuiltAdjacencies;
		TArray<FStreamSlotUpdate, SceneRenderingAllocator> StreamSlotUpdates;
		TArray<int32> RemovedMeshViewTables;
		const FSkinningDeformationInputs* DeformationInputs = nullptr;
		const RecomputeTangents::FAdjacencyRegistry* Adjacencies = nullptr;

		bool bIsFirstPlanOfFrame = false;
		bool bIsPlanned = false;
		bool bIsCommitted = false;
		bool bIsSkinPassAdded = false;
	};

	/** r.Skinning.Cache.Visualize. */
	bool IsVisualizationEnabled();

	/**
	 * Replaces the view in Output with the instances drawing from the cache, drawn from their entries: colored by entry state (mode 1) or by
	 * the LOD they draw (mode 2), with a legend of the colors. In mode 1, morphed and cloth vertices of skinned entries get their own colors.
	 */
	void AddVisualizationPass(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		FRDGTextureRef Output,
		const FSkinningCache& Cache,
		const FSkinningDeformationInputs* DeformationInputs,
		const FScene& Scene);
}

/** The cache's registry records (persistent across frames). */
namespace UE::SkinningCache::Private
{
	void AddCacheOnScreenMessage();
	void RemoveCacheOnScreenMessage();

#if RHI_RAYTRACING
	struct FRayTracingSlotGeometry
	{
		int32 Geometry = INDEX_NONE;
		uint32 VertexOffset = 0;
		EBLASState State = EBLASState::None;
	};

	struct FRayTracingEntries
	{
		explicit FRayTracingEntries(uint32 NumPoseBytes)
			: Entries(NumPoseBytes)
		{
		}

		FSlotTable Entries;
		FRayTracingGeometryPool Geometries;
		TArray<FRayTracingSlotGeometry> Slots;
	};

#endif

	struct FLODTable
	{
		explicit FLODTable(uint32 InNumPoseBytes)
			: RasterEntries(Layout::GetNumRasterEntryBytes(InNumPoseBytes))
			, NumPoseBytes(InNumPoseBytes)
		{
		}

		FSlotTable RasterEntries;
		int32 SourceHandle = INDEX_NONE;
		int32 Handle = INDEX_NONE;
		int32 PrimitiveHandle = INDEX_NONE;
		int32 LODIndex = INDEX_NONE;
		uint32 NumPoseBytes = 0;
		RecomputeTangents::EMode RecomputeMode = RecomputeTangents::EMode::Off;
		bool bHasDeformationInputs = false;
#if RHI_RAYTRACING
		TUniquePtr<FRayTracingEntries> RayTracing;
		FRayTracingGeometryInitializer RayTracingGeometryTemplate;
		TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> RayTracingUniformBuffer;
		uint64 RayTracingBLASBytesPerSlot = 0;
		uint32 RayTracingTrianglesPerSlot = 0;
		bool bRayTracingPending = false;

		bool SupportsRayTracing() const
		{
			return RayTracingTrianglesPerSlot > 0;
		}

		const FSlotTable& GetRayTracedEntries(bool bSharesRasterEntries) const
		{
			return bSharesRasterEntries ? RasterEntries : RayTracing->Entries;
		}
#endif

		bool HasEntries() const
		{
			bool bHasRayTracingEntries = false;
#if RHI_RAYTRACING
			bHasRayTracingEntries = RayTracing && (RayTracing->Entries.GetNumActive() != 0);
#endif
			return (RasterEntries.GetNumActive() != 0) || bHasRayTracingEntries;
		}
	};

	enum class EDrawMode : uint8
	{
		Inline,
		Cache,
	};

	struct FRasterState
	{
		bool IsCachedLOD(int32 LODIndex) const
		{
			return (LODMask & (1u << LODIndex)) != 0;
		}

		UE::SkinningDynamicMeshBounds::FRange DynamicMeshBounds;
		uint16 LODMask = MAX_uint16;
		EDrawMode DrawMode = EDrawMode::Inline;
		bool bDrawsReadEntries = false;
	};

#if RHI_RAYTRACING
	struct FRayTracingState
	{
		TBitArray<> ProviderActiveSlots;
		TArray<uint32> InstanceIndices;
		TArray<uint32> SlotOffsets;

		static uint32 GetInvalidSlotGroup(uint32 NumSlots)
		{
			return NumSlots;
		}

		static int32 GetNumSlotOffsets(uint32 NumSlots)
		{
			return int32(GetInvalidSlotGroup(NumSlots)) + 2;
		}

		bool HasSlotGroups(uint32 NumSlots) const
		{
			return SlotOffsets.Num() == GetNumSlotOffsets(NumSlots);
		}

		TConstArrayView<uint32> GetGroupInstances(uint32 Group) const
		{
			const uint32 FirstInstance = SlotOffsets[Group];
			return MakeArrayView(InstanceIndices).Slice(FirstInstance, SlotOffsets[Group + 1] - FirstInstance);
		}

		TArray<FSkinningRayTracingSlot> RayTracedSlots;
		TArray<uint32> StaticPoseInstanceIndices;
		uint32 NumPlansSinceRelevant = 0;
		bool bSharesRasterEntries = false;
	};
#endif

	struct FPrimitive
	{
		bool IsSkinnedForRaster() const
		{
			return EnumHasAnyFlags(Use, EUse::Raster);
		}

		bool IsSkinnedForRayTracing() const
		{
			return EnumHasAnyFlags(Use, EUse::RayTracing);
		}

		bool IsBoneMapGatherRequired(int32 LODIndex) const;

		FHandOffKey GetHandOffKey() const
		{
			return
			{
				   .MeshObject = MeshObject
				,  .RenderData = RenderData
				,  .NumSlots = NumSlots
				,  .Use = uint8(Use)
				,  .bRequired = bRequired
				,  .bReportsActiveSlots = bReportsActiveSlots
			};
		}

		const FSkeletalMeshObject* MeshObject = nullptr;
		const FSkeletalMeshRenderData* RenderData = nullptr;

		TArray<int32, TInlineAllocator<8>> LODTablesByLOD;
		FInstanceRange Instances;
#if RHI_RAYTRACING
		FRayTracingState RayTracing;
#endif

		int32 PrimitiveIndex = INDEX_NONE;
		int32 Handle = INDEX_NONE;
		uint32 NumSlots = 0;
		int32 MaxLOD = 0;
		FLODRange ResidentLODs;
		FLODRange SelectableLODs;
		TOptional<uint32> SelectedPoseRevision;
		int32 PoseLODIndex = INDEX_NONE;

		FRasterState Raster;
		EUse Use = EUse::None;
		EMeshKind MeshKind = EMeshKind::Instanced;

		bool bRequired = false;
		bool bReportsActiveSlots = false;
		bool bAreInstancesDirty = true;
	};

	/** A primitive's existing LOD tables, most detailed first: for (FLODTable& LODTable : FLODTableRange(Primitive.LODTablesByLOD, LODTables)). */
	class FLODTableRange
	{
	public:
		class FIterator
		{
		public:
			FIterator(const FLODTableRange& InRange, int32 InLODIndex)
				: Range(InRange)
				, LODIndex(InLODIndex)
			{
				SkipMissing();
			}

			FLODTable& operator*() const
			{
				return *Range.LODTables[Range.LODTablesByLOD[LODIndex]];
			}

			FIterator& operator++()
			{
				++LODIndex;
				SkipMissing();
				return *this;
			}

			bool operator!=(const FIterator& Other) const
			{
				return LODIndex != Other.LODIndex;
			}

		private:
			void SkipMissing()
			{
				while (LODIndex < Range.LODTablesByLOD.Num() && Range.LODTablesByLOD[LODIndex] == INDEX_NONE)
				{
					++LODIndex;
				}
			}

			const FLODTableRange& Range;
			int32 LODIndex;
		};

		FLODTableRange(TConstArrayView<int32> InLODTablesByLOD, TSparseArray<TUniquePtr<FLODTable>>& InLODTables)
			: LODTablesByLOD(InLODTablesByLOD)
			, LODTables(InLODTables)
		{
		}

		FIterator begin() const
		{
			return FIterator(*this, 0);
		}

		FIterator end() const
		{
			return FIterator(*this, LODTablesByLOD.Num());
		}

	private:
		TConstArrayView<int32> LODTablesByLOD;
		TSparseArray<TUniquePtr<FLODTable>>& LODTables;
	};
}

/**
 * Skinned vertices of skinned meshes (single and unbatched instanced) per (animation slot, LOD), for raster draws and ray tracing, in one storage
 * buffer with a raster budget and a ray tracing budget.
 *
 * FSkinningCacheScheduler runs it in the frame: for each render with views it registers invalidated primitives, selects instance LODs and plans
 * (Plan): reclaims what the previous plan freed, updates LOD residency, then requests, budgets, allocates and emits the frame's work.
 * A plan's data lives in its update packet; the cache keeps what persists (primitives, LOD tables, allocations, BLASes).
 *
 * Entries are keyed by (LOD table, slot, format). Raster entries (current pose and previous positions) serve the instances' LODs;
 * each ray traced slot uses one entry at the slot's finest instance LOD plus the ray tracing LOD bias: the raster entry without a bias (the
 * same key, so raster and ray tracing share it), its own entry (current pose only) with one. Each ray traced slot has one BLAS per LOD table;
 * the slot traces its admitted LOD once that BLAS is pending or built, otherwise the reference pose.
 *
 * Invariants:
 * - An entry skips skinning (held) only when no view has seen its instances for the tracker's visibility hold; an entry not skinned by the
 *   previous plan restarts without motion (no previous bone transforms are read).
 * - Required primitives have no inline vertex factory. When the cache cannot serve them they draw the reference pose.
 * - Stats: memory stats (including the budgets) total all scenes; CSV values are those of the last scene updated.
 */
class FSkinningCache final
#if RHI_RAYTRACING
	: public IRayTracingExternalGeometryUpdater
#endif
{
	using EUse = UE::SkinningCache::EUse;
	using FPrimitiveDesc = UE::SkinningCache::FPrimitiveDesc;
	using FVisualizationDraw = UE::SkinningCache::FVisualizationDraw;
	using FStorage = UE::SkinningCache::FStorage;
	using FUpdatePacket = UE::SkinningCache::FUpdatePacket;
#if !UE_BUILD_SHIPPING
	using FPoseReadback = UE::SkinningCache::FPoseReadback;
#endif

public:
	FSkinningCache(TSharedRef<FStorage> InStorage, TSharedRef<FSkinningDynamicMeshBounds> InDynamicMeshBounds, bool bUsesVertexStreams);
	~FSkinningCache();

	// Registration (any scene update, render thread)

	void UpdatePrimitive(int32 PrimitiveIndex, const FPrimitiveDesc& Desc, FSkinningDynamicMeshBounds::FAllocator& DynamicMeshBoundsAllocator);

	void RemovePrimitive(int32 PrimitiveIndex);

	void ReleaseHandOffPrimitives();

	/** The primitive's instances changed (count or slots). */
	void MarkInstancesDirty(int32 PrimitiveIndex);

	// Per frame (the render update)

	/** [Render thread, before the selection task] Applies the visibility readbacks that are ready. */
	void ApplyVisibilityFeedback();

	/**
	 * [Task, after registration] Sizes and groups the instances of primitives marked dirty, bounds each primitive's instance LODs by streaming,
	 * selects every instance's LOD and visibility for Views (kept when empty) and the LOD ranges relevance reads.
	 * Returns the bounds of the instance state layout (the plan only frees states) and of the storage the plan allocates.
	 */
	UE::SkinningCache::FPlanCapacities SelectInstanceLODs(
		TConstArrayView<UE::SkinningCache::Views::FViewSnapshot> Views,
		int32 LODBias,
		TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData,
		TFunctionRef<UE::SkinningCache::FSingleMeshPose(int32 PrimitiveIndex)> GetSingleMeshPose,
		TArray<UE::SkinningCache::EPoseUpdate, SceneRenderingAllocator>& OutPoseUpdates);

	struct FPrimitiveLODRange
	{
		int32 PrimitiveIndex = INDEX_NONE;
		UE::SkinningCache::FLODRange LODs;
	};

	/** The LODs each tracked primitive's instances use this frame (SelectInstanceLODs). */
	TConstArrayView<FPrimitiveLODRange> GetLODRanges() const
	{
		return LODRanges;
	}

	/**
	 * Plans the frame: reclaim, residency, then Request (the entries each slot needs), Budget (raster budget, then ray tracing budget, and
	 * each primitive's draw mode), Allocate (slot tables match the decision) and Emit (skin work in Packet, BLAS updates, entry tables for
	 * the instance tracker, draw mode switches, stats).
	 */
	void Plan(FRHICommandListBase& RHICmdList, FUpdatePacket& Packet, FSkinningCacheInstances::FGetSceneInstances GetSceneInstances);

	/** Before the plan: the storage buffer exists (ray tracing geometry points at it). */
	void PrepareStorage(FRDGBuilder& GraphBuilder);

	/** The frame's first scene update commits the plan: the instance state upload takes the plan's results when the graph compiles. */
	void CommitPlan(FRDGBuilder& GraphBuilder, FUpdatePacket& Packet);

	/** The plan can still run while CommitPlan and Dispatch add their passes: no validation of plan results. */
	bool IsAsyncPlanSupported() const;

	/** Instance state buffers (instance culling, cache vertex shaders) and the seen bits renders write. */
	FSkinningCacheInstances& GetInstances()
	{
		return Instances;
	}

	const FSkinningCacheInstances& GetInstances() const
	{
		return Instances;
	}

	/** A primitive's raster draws switch between the cached and the inline vertex factory; its static draws are rebuilt (not only re-cached). */
	struct FVertexFactoryChange
	{
		const FSkeletalMeshObject* MeshObject = nullptr;
		int32 PrimitiveIndex = INDEX_NONE;
		int32 DynamicMeshBoundsIndex = INDEX_NONE;
		bool bUseRasterSkinningCache = false;
	};

	/** The switches the last plan decided for primitives still registered with the same mesh object (start of the next render update). */
	TArray<FVertexFactoryChange> TakeVertexFactoryChanges();

	// Consumption (render)

	/** The buffer holding every entry (Scene.Skinning.SkinningCacheVertexBuffer); null before the first plan. */
	FRDGBufferRef RegisterVertexBuffer(FRDGBuilder& GraphBuilder) const
	{
		return Storage->Register(GraphBuilder);
	}

	/** Skins the vertices of the entries the frame's plan scheduled: raster entries and ray tracing entries alike (the frame's first scene update). */
	void Dispatch(FRDGBuilder& GraphBuilder, const UE::SkinningCache::FSceneInputs& SceneInputs, FUpdatePacket& Packet);

	/** Primitives are registered or waiting to hand off their resources. */
	bool HasPrimitives() const
	{
		return !Primitives.IsEmpty() || !HandOffPrimitives.IsEmpty();
	}

	/** The primitive's state words address entries: its draws read them this frame or the next (validation of draws). */
	bool HasRasterEntriesForDraws(int32 PrimitiveIndex) const;

#if !UE_BUILD_SHIPPING
	struct FPoseReadbackSource
	{
		int32 PrimitiveIndex = INDEX_NONE;
		uint32 TransformBufferOffset = 0;
		uint32 MaxTransformCount = 0;
		uint32 CurrentTransformSlot = 0;
		bool bIsReferencePose = false;
	};

	void RequestPoseReadback(const FSkeletalMeshObject* MeshObject, uint32 InstanceIndex, bool bRayTracing, TFunction<void(FPoseReadback&&)>&& OnReadback);

	void ReadBackPoses(
		FRDGBuilder& GraphBuilder,
		const TRefCountPtr<FRDGPooledBuffer>& TransformBuffer,
		TFunctionRef<FPoseReadbackSource(const FSkeletalMeshObject* MeshObject)> FindSource);
#endif

	/**
	 * Debug view (r.Skinning.Cache.Visualize): every instance of the primitives drawing from the cache, grouped by LOD, as (GPU scene instance,
	 * entry byte offset or ~0u for the reference pose, FColor of the Mode's category with SKINNING_CACHE_VISUALIZE_DEFORMATION when deformed
	 * vertices are tinted, morph delta offset or SKINNING_CACHE_NO_MORPH_DELTAS). Returns the number of entries the instances read.
	 */
	int32 GatherVisualization(
		TFunctionRef<int32(int32 PrimitiveIndex)> GetInstanceSceneDataOffset,
		const FSkinningDeformationInputs* DeformationInputs,
		UE::SkinningCache::EVisualizeMode Mode,
		TArray<FVisualizationDraw>& OutDraws,
		TArray<FUintVector4>& OutInstances) const;

	/** Ray tracing geometry points into the storage, which has to keep its buffer. */
	bool SupportsRayTracing() const;

#if RHI_RAYTRACING
	/** What views ray trace for the primitive: per-slot BLASes, the slot groups of its instances, and the instances ray tracing the static fallback. */
	FSkinningRayTracingView GetRayTracingView(int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject) const;

	// IRayTracingExternalGeometryUpdater (each render that ray traces)
	virtual void SetGatheredPrimitives(TConstArrayView<SceneData::FPrimitiveId> GatheredPrimitives) override;
	virtual void GetRequests(TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits) override;
	virtual void AddDispatchPasses(
		FRDGBuilder& GraphBuilder,
		ERDGPassFlags ComputePassFlags,
		const TRDGUniformBufferRef<FSceneUniformParameters>& SceneUniformBuffer,
		TConstArrayView<FRayTracingExternalUpdateRequest> BuildRequests,
		TConstArrayView<FRayTracingExternalUpdateRequest> GrantedRefitRequests,
		TArray<FRDGBufferRef, SceneRenderingAllocator>& OutBuildInputs) override;
#endif

private:
	using FLODTable = UE::SkinningCache::Private::FLODTable;
	using FPrimitive = UE::SkinningCache::Private::FPrimitive;
	using FSlotTable = UE::SkinningCache::FSlotTable;

	struct FRasterStats
	{
		uint64 BudgetBytes = 0;
		uint64 EntryBytes = 0;
		uint64 AdjacencyBytes = 0;
		int64 CandidatePrimitives = 0;
		int64 CachedPrimitives = 0;
		int64 CachedInstances = 0;
		int64 ReferencePoseEntries = 0;
		int64 Entries = 0;
		int64 SkinnedEntries = 0;
		int64 HeldEntries = 0;
		int64 RejectedPrimitives = 0;
		int64 MissingAdjacencies = 0;
		int64 RepeatedSkins = 0;
	};

	struct FRayTracingStats
	{
		uint64 VertexBytes = 0;
		uint64 BLASBytes = 0;
		uint64 AdmittedBytes = 0;
		uint64 BudgetBytes = 0;
		int64 AdmittedSlots = 0;
		int64 ActiveSlots = 0;
		int64 BuiltSlots = 0;
		int64 SharedSlots = 0;
		int64 OverBudgetSlots = 0;
		int64 FallbackInstances = 0;
		int64 MissingViews = 0;
		int64 UnbuiltWithinBudget = 0;
	};

	struct FStats
	{
		FRasterStats Raster;
		FRayTracingStats RayTracing;
		uint64 StorageUsedBytes = 0;
		uint64 StorageCommittedBytes = 0;
	};

	FPrimitive* FindPrimitive(int32 PrimitiveIndex);
	const FPrimitive* FindPrimitive(int32 PrimitiveIndex) const;
	int32 AddPrimitiveRecord(int32 PrimitiveIndex, TUniquePtr<FPrimitive> NewPrimitive);
	void RemovePrimitiveRecord(int32 PrimitiveIndex);
	void ResizePrimitive(FPrimitive& Primitive, uint32 NumSlots);
	void RemoveLODTable(int32 LODTableIndex);
	void SetRequestedActiveSlots(int32 PrimitiveIndex, const TBitArray<SceneRenderingBitArrayAllocator>& Requested);
	int32 AddLODTable(FRHICommandListBase& RHICmdList, const FPrimitive& Primitive, int32 LODIndex);
	bool HasVertexStreams(const FPrimitive& Primitive) const;
	void AddVertexStreams(int32 LODTableHandle, FSkinnedGeometryVertexFactory::FStreamSlots&& StreamSlots, const FSkeletalMeshLODRenderData& LODData);
#if RHI_RAYTRACING
	bool InitLODTableRayTracing(FLODTable& LODTable, const FSkeletalMeshObject& MeshObject) const;
#endif

	UE::SkinningCache::Private::FLODTableRange EnumerateLODTables(const FPrimitive& Primitive);
	const FLODTable* FindLODTable(const FPrimitive& Primitive, int32 LODIndex) const;
	void AddToRequiredStorage(TOptional<FStorage::FRequiredSize>& RequiredStorageSize, const FPrimitive& Primitive, const UE::SkinningCache::FLODRange& LODs) const;
#if RHI_RAYTRACING
	UE::SkinningCache::EBLASState GetBLASState(const FPrimitive& Primitive, int32 LODIndex, uint32 Slot) const;
	void CancelInitialBuilds();
	UE::SkinningCache::Private::FRayTracingSlotGeometry* FindSlotGeometry(const UE::SkinningCache::FSlotRef& Ref);
	/** Returns the number of admitted slots left without a ray traceable BLAS. */
	int32 PublishRayTracingView(FPrimitive& Primitive, TConstArrayView<int8> AdmittedLODs);
	void ReleaseGeometry(UE::SkinningCache::Private::FRayTracingEntries& RayTracing, uint32 Slot);
	void ReleaseRayTracingEntries(UE::SkinningCache::Private::FRayTracingEntries& RayTracing);
#endif

	void ReportFrameStats();
	void ReportStats(const FStats& Stats);

#if !UE_BUILD_SHIPPING
	struct FEntryLocation
	{
		uint32 CurrentPoseOffset = 0;
		uint32 PreviousPoseOffset = ~0u;
		uint32 NumPoseBytes = 0;
		uint32 NumVertices = 0;
		uint32 Slot = 0;
		int32 LODIndex = INDEX_NONE;
		TConstArrayView<FBoneIndexType> BoneMap;
		bool bHasHighPrecisionTangents = false;
	};

	struct FPoseReadbackRequest
	{
		TFunction<void(FPoseReadback&&)> OnReadback;
		const FSkeletalMeshObject* MeshObject = nullptr;
		uint32 InstanceIndex = 0;
		bool bRayTracing = false;
	};

	struct FPendingPoseReadback
	{
		TFunction<void(FPoseReadback&&)> OnReadback;
		TUniquePtr<FRHIGPUBufferReadback> PoseReadback;
		TUniquePtr<FRHIGPUBufferReadback> BoneReadback;
		TUniquePtr<FRHIGPUBufferReadback> StateReadback;
		TUniquePtr<FSkinningDynamicMeshBounds::FReadback> BoundsReadback;
		FPoseReadback Result;

		uint32 CurrentPoseOffset = 0;
		uint32 NumPoseBytes = 0;
		uint32 NumVertices = 0;

		uint32 NumBones = 0;
		uint32 CurrentTransformSlot = 0;

		uint32 InstanceId = 0;
		int32 PrimitiveIndex = INDEX_NONE;
		uint32 InstanceIndex = 0;

		bool bHasPreviousPose = false;
		bool bHasHighPrecisionTangents = false;
		bool bRayTracing = false;
	};

	void Audit() const;
	void ValidateHistory(FRDGBuilder& GraphBuilder, const FUpdatePacket& Packet, FRDGBufferRef StorageBuffer);
	bool FindEntry(int32 PrimitiveIndex, uint32 InstanceIndex, EUse Use, FEntryLocation& OutLocation) const;
	void CompletePoseReadbacks();
#endif

	TSharedRef<FStorage> Storage;
	TSharedRef<FSkinningDynamicMeshBounds> DynamicMeshBounds;
	TUniquePtr<UE::SkinningCache::FVertexStreamBinder> VertexStreams;
	FSkinningCacheInstances Instances;
	TArray<FPrimitiveLODRange> LODRanges;
#if !UE_BUILD_SHIPPING
	FSkinningCacheStateValidation StateValidation;
	FSkinningCacheHistoryValidation HistoryValidation;
	TArray<FPoseReadbackRequest> PoseReadbackRequests;
	TArray<FPendingPoseReadback> PendingPoseReadbacks;
	uint64 LastPoseReadbackFrame = 0;
	uint64 NumMissingAdjacencies = 0;
	uint64 NumMissingRayTracingViews = 0;
	uint64 NumUnbuiltRayTracingSlots = 0;
	uint64 NumRepeatedSkins = 0;
#endif

	TSparseArray<TUniquePtr<FPrimitive>> Primitives;
	TArray<int32> PrimitiveHandles;
	TBitArray<> RegisteredPrimitives;
	TArray<TUniquePtr<FPrimitive>> HandOffPrimitives;
	TSparseArray<TUniquePtr<FLODTable>> LODTables;
	UE::SkinningCache::FLODSources LODSources;
	UE::SkinningCache::FReleaseList Releases;
	TArray<TUniquePtr<FLODTable>> RemovedLODTables;
	TArray<int32> LODTablesWithEntries;

	FStats CurrentStats;
	FStats ReportedStats;
	TArray<FVertexFactoryChange> VertexFactoryChanges;

#if RHI_RAYTRACING
	TArray<TUniquePtr<UE::SkinningCache::Private::FRayTracingEntries>> RemovedRayTracingEntries;
	TArray<TPair<UE::SkinningCache::Private::FRayTracingGeometryPool*, int32>> ReleasedRayTracingGeometries;

	struct FRayTracingBuildRequests
	{
		TArray<UE::SkinningCache::FSlotRef> Initial;
		TArray<UE::SkinningCache::FSlotRef> Refits;
		TArray<UE::SkinningCache::FSlotRef> Scheduled;
		TBitArray<> GatheredPrimitives;
		uint32 NumRefitRequests = 0;
	};

	FRayTracingBuildRequests RayTracingBuilds;
#endif

	int32 NumHandOffs = 0;
	bool bReportedAllocationFailure = false;
};
