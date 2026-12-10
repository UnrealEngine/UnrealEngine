// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "Skinning/SkinningCacheRayTracing.h"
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

DECLARE_STATS_GROUP(TEXT("SkinningCache"), STATGROUP_SkinningCache, STATCAT_Advanced);
CSV_DECLARE_CATEGORY_EXTERN(SkinningRasterCache);
CSV_DECLARE_CATEGORY_EXTERN(SkinningCache);

class FColorVertexBuffer;
class FInstanceSceneDataBuffers;
class FSkinningDeformationInputs;
class FRDGBuilder;
class FScene;
class FSceneUniformParameters;
class FSceneViewFamily;
class FViewInfo;
class FSkinningCache;

namespace UE::DeformationInputs
{
	enum class EVertexDeformation : uint8;
}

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
		const FRHIBuffer* Colors = nullptr;

		bool operator==(const FLODSourceKey& Other) const = default;
	};

	inline uint32 GetTypeHash(const FLODSourceKey& Key)
	{
		return HashCombineFast(HashCombineFast(PointerHash(Key.LODRenderData), PointerHash(Key.SkinWeights)), PointerHash(Key.Colors));
	}

	FLODSourceKey MakeLODSourceKey(const FSkeletalMeshLODRenderData& LODData, const FSkinWeightVertexBufferInfo& SkinWeights, const FColorVertexBuffer& Colors);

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
		None = 0,
		EntryState = 1,
		LOD = 2,
		RayTracingUse = 3,
		Memory = 4,
	};

	struct FVisualizationDraw
	{
		const FSkeletalMeshLODRenderData* LODData = nullptr;
		int32 LODIndex = 0;
		uint32 FirstInstance = 0;
		uint32 NumInstances = 0;
		RecomputeTangents::EMode RecomputeMode = RecomputeTangents::EMode::Off;
		TArray<UE::HLSL::FClothSectionHeader, SceneRenderingAllocator> ClothSections;
		bool bTestsSceneDepth = true;
	};

	struct FPlanCapacities
	{
		FSkinningCacheInstances::FStateCapacities States;
		TOptional<FStorage::FRequiredSize> RequiredStorageSize;
	};

	struct FUpdatePacket
	{
		~FUpdatePacket()
		{
			checkf(StorageMoves.IsEmpty(), TEXT("Skinning cache: %d storage moves were never copied."), StorageMoves.Num());
		}

		UE::Tasks::FTask SelectTask;
		UE::Tasks::FTask PlanTask;
		UE::Tasks::FTaskEvent RasterModeTask{ UE_SOURCE_LOCATION };

		const FSkinningDeformationInputs* DeformationInputs = nullptr;
		const RecomputeTangents::FAdjacencyRegistry* Adjacencies = nullptr;
		FPlanCapacities Capacities;
		FBufferRHIRef StorageBuffer;

		TArray<UE::SkinningCache::EPoseUpdate, SceneRenderingAllocator> PoseUpdates;
		TArray<FLODRange, SceneRenderingAllocator> SelectableLODs;

		TArray<uint32, SceneRenderingAllocator> SlotWrites;
		TArray<FSlotWriteDispatch, SceneRenderingAllocator> SlotWriteDispatches;
		TArray<FSkinSpan, SceneRenderingAllocator> SkinSpans;
		TArray<UE::HLSL::FClothSectionHeader, SceneRenderingAllocator> ClothSections;
		TArray<FCompressedBoneTransform, SceneRenderingAllocator> BoneTransforms;

		TArray<RecomputeTangents::FGatherDispatch, SceneRenderingAllocator> TangentGatherDispatches;

		TArray<FVertexStreamUpdate, SceneRenderingAllocator> VertexStreamUpdates;
		TArray<int32> VertexStreamRemovedLODs;
		TArray<FBlockMove, SceneRenderingAllocator> StorageMoves;
		FReleaseList RelocatedBlocks;
		TArray<FSlotRef, SceneRenderingAllocator> UnbuiltRayTracingSlots;

		uint32 FrameNumber = 0;
		bool bIsCommitted = false;
		bool bIsSkinPassAdded = false;
	};

	/** r.Skinning.Cache.Visualize, or the GPU skin cache view mode of the family. */
	bool IsVisualizationEnabled(const FSceneViewFamily& ViewFamily);

	/**
	 * Draws the instances drawing from the cache from their entries, over the view in Output and hidden by scene geometry,
	 * or replacing the view with r.Skinning.Cache.Visualize.Overlay 0.
	 * Colors by entry state (mode 1; morphed and cloth vertices get their own colors), by drawn LOD (mode 2),
	 * by ray tracing use (mode 3, which also shows the instances ray traced from the cache) or by entry memory (mode 4), with a legend.
	 * Without r.Skinning.Cache.Visualize, the family's GPU skin cache view mode picks the mode, always over the view.
	 */
	void AddVisualizationPass(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		FRDGTextureRef Output,
		const FSkinningCache& Cache,
		const FSkinningDeformationInputs* DeformationInputs,
		const FScene& Scene);

	void AddCacheOnScreenMessage();
	void RemoveCacheOnScreenMessage();

	class FPlanDemand;

	struct FPrimitiveLOD
	{
		explicit FPrimitiveLOD(uint32 InNumPoseBytes)
			: Entries(InNumPoseBytes)
			, NumPoseBytes(InNumPoseBytes)
		{
		}

		FSlotEntries Entries;
		int32 SourceHandle = INDEX_NONE;
		int32 Handle = INDEX_NONE;
		int32 PrimitiveHandle = INDEX_NONE;
		int32 LODIndex = INDEX_NONE;
		uint32 NumPoseBytes = 0;
		RecomputeTangents::EMode RecomputeMode = RecomputeTangents::EMode::Off;
		UE::DeformationInputs::EVertexDeformation VertexDeformations{};
		bool bIsPoseReplaced = false;
#if RHI_RAYTRACING
		TUniquePtr<FLODRayTracingSetup> RayTracing;
		bool bIsRayTracingSetupPending = false;
#endif

		bool HasEntries() const
		{
			return Entries.GetNumAllocated() != 0;
		}
	};

	struct FRasterState
	{
		bool IsRasterCacheLOD(int32 LODIndex) const
		{
			// Shifting by the mask width or more is undefined; LODs past the mask are never raster cache LODs.
			return uint32(LODIndex) < sizeof(LODMask) * 8 && (LODMask & (1u << LODIndex)) != 0;
		}

		uint16 LODMask = MAX_uint16;
		ERasterMode PendingMode = ERasterMode::Inline;
		ERasterMode CurrentMode = ERasterMode::Inline;
	};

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

		bool IsRasterFromCache() const
		{
			return IsSkinnedForRaster() && (Raster.CurrentMode == ERasterMode::Cache || Raster.PendingMode == ERasterMode::Cache);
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
				,  .bIsRequired = bIsRequired
				,  .bHasActiveSlotProvider = bHasActiveSlotProvider
				,  .bHasWPO = bHasWPO
			};
		}

		const FSkeletalMeshObject* MeshObject = nullptr;
		const FSkeletalMeshRenderData* RenderData = nullptr;

		TArray<int32, TInlineAllocator<8>> LODHandles;
		FInstanceRange Instances;
#if RHI_RAYTRACING
		FRayTracingState RayTracing;
#endif

		int32 PrimitiveIndex = INDEX_NONE;
		int32 Handle = INDEX_NONE;
		uint32 NumSlots = 0;
		int32 MaxLOD = 0;
		TOptional<uint32> LastPoseRevision;
		int32 PoseLODIndex = INDEX_NONE;

		FRasterState Raster;
		EUse Use = EUse::None;
		EMeshKind MeshKind = EMeshKind::Instanced;

		bool bIsRequired = false;
		bool bHasActiveSlotProvider = false;
		bool bHasWPO = false;
		bool bAreInstancesDirty = true;
	};

	/** A primitive's existing LODs, most detailed first: for (FPrimitiveLOD& LOD : FPrimitiveLODs(Primitive.LODHandles, LODs)). */
	class FPrimitiveLODs
	{
	public:
		class FIterator
		{
		public:
			FIterator(const FPrimitiveLODs& InRange, int32 InLODIndex)
				: Range(InRange)
				, LODIndex(InLODIndex)
			{
				SkipMissing();
			}

			FPrimitiveLOD& operator*() const
			{
				return *Range.LODs[Range.LODHandles[LODIndex]];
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
				while (LODIndex < Range.LODHandles.Num() && Range.LODHandles[LODIndex] == INDEX_NONE)
				{
					++LODIndex;
				}
			}

			const FPrimitiveLODs& Range;
			int32 LODIndex;
		};

		FPrimitiveLODs(TConstArrayView<int32> InLODHandles, TSparseArray<TUniquePtr<FPrimitiveLOD>>& InLODs)
			: LODHandles(InLODHandles)
			, LODs(InLODs)
		{
		}

		FIterator begin() const
		{
			return FIterator(*this, 0);
		}

		FIterator end() const
		{
			return FIterator(*this, LODHandles.Num());
		}

	private:
		TConstArrayView<int32> LODHandles;
		TSparseArray<TUniquePtr<FPrimitiveLOD>>& LODs;
	};

	const FPrimitiveLOD* FindLOD(const FPrimitive& Primitive, const TSparseArray<TUniquePtr<FPrimitiveLOD>>& LODs, int32 LODIndex);

	uint32 GetNumPoseBytes(const FPrimitive& Primitive, const TSparseArray<TUniquePtr<FPrimitiveLOD>>& LODs, int32 LODIndex);

	struct FRasterStats
	{
		uint64 BudgetBytes = 0;
		uint64 EntryBytes = 0;
		uint64 AdjacencyBytes = 0;
		int64 CachedPrimitives = 0;
		int64 OverBudgetPrimitives = 0;
		int64 RejectedPrimitives = 0;
		int64 IneligiblePrimitives = 0;
		int64 CachedInstances = 0;
		int64 Entries = 0;
		int64 SkinnedEntries = 0;
		int64 HeldEntries = 0;
		int64 RestartedEntries = 0;
		int64 MissingAdjacencies = 0;
		int64 RepeatedSkins = 0;
	};
}

/**
 * Skinned vertices of skinned meshes (single and unbatched instanced) per (animation slot, LOD), for raster draws and ray tracing, in one storage
 * buffer with a raster budget and a ray tracing budget.
 *
 * FSkinningCacheScheduler runs it in the frame: for each render with views it registers invalidated primitives, selects instance LODs and plans
 * (Plan): Reclaim, Gather (residency, requests), Admit (raster budget, then ray tracing budget), Apply (entries, BLASes, skin work,
 * raster mode, instance state words) and Finish (initial builds, ray tracing views, dispatches, stats).
 * A plan's data lives in its update packet; the cache keeps what persists (primitives, LODs, allocations, BLASes).
 *
 * Each (LOD, slot) has at most one entry. Entries of raster slots hold the current pose and the previous one; entries only ray traced
 * hold the current pose. Each ray traced slot uses the entry at its admitted LOD (its finest instance LOD plus the ray tracing LOD bias,
 * within budget) and has one BLAS per LOD, rebuilt when its entry moves; the slot traces its admitted LOD once that BLAS is pending or
 * built, otherwise the reference pose.
 *
 * Invariants:
 * - An entry skips skinning (held) only when no view has seen its instances for the tracker's visibility hold; an entry not skinned by the
 *   previous plan restarts without motion (no previous bone transforms are read).
 * - Required primitives have no inline vertex factory. When the cache cannot serve them they draw the reference pose.
 * - Stats: memory stats (including the budgets) total all scenes; CSV values are those of the last scene updated.
 */
class FSkinningCache final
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
	RENDERER_API FSkinningCache(TSharedRef<FStorage> InStorage, TSharedRef<FSkinningDynamicMeshBounds> InDynamicMeshBounds, bool bUsesVertexStreams, bool bInIsRecomputeTangentsAvailable);
	RENDERER_API ~FSkinningCache();

	// Registration (any scene update, render thread)

	/**
	 * [Scene update, before mesh batches are built] The primitive entered the scene. Returns the dynamic mesh bounds index of its LOD 0
	 * (one slot per LOD, cleared by the next plan), kept until RemovePrimitive, or INDEX_NONE when it has no bounds.
	 * bStartsDemotable: the primitive draws from the cache without requiring it, so its first plan can switch it to inline skinning.
	 */
	RENDERER_API int32 AddPrimitive(int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject, UE::SkinningCache::EMeshKind MeshKind, bool bStartsDemotable);

	RENDERER_API void UpdatePrimitive(int32 PrimitiveIndex, const FPrimitiveDesc& Desc);

	RENDERER_API void RemovePrimitive(int32 PrimitiveIndex);

	void ReleaseHandOffPrimitives();

	/** The primitive's instances changed (count or slots). */
	void MarkInstancesDirty(int32 PrimitiveIndex);

	// Per frame (the render update)

	/** [Render thread, before the selection task] Applies the visibility readbacks that are ready. */
	void ApplyVisibilityFeedback();

	/**
	 * [Task, after registration] Sizes and groups the instances of primitives marked dirty, bounds each primitive's instance LODs by streaming,
	 * selects every instance's LOD and visibility for Views (kept when empty) and passes the LOD ranges relevance reads to SetUsedLODs.
	 * Single meshes that IsCulledForRayTracing culls are not ray traced.
	 * Writes the packet's pose updates, selectable LODs, and capacities: the bounds of the instance state layout
	 * (the plan only frees states) and of the storage the plan allocates.
	 */
	RENDERER_API void SelectInstanceLODs(
		TConstArrayView<UE::SkinningCache::Views::FViewSnapshot> Views,
		int32 LODBias,
		TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData,
		TFunctionRef<UE::SkinningCache::FSingleMeshPose(int32 PrimitiveIndex)> GetSingleMeshPose,
		TFunctionRef<bool(int32 PrimitiveIndex)> IsCulledForRayTracing,
		TFunctionRef<void(int32 PrimitiveIndex, UE::SkinningCache::FLODRange UsedLODs)> SetUsedLODs,
		FUpdatePacket& Packet);

	/**
	 * Plans the frame: Reclaim, Gather (the entries each slot requests), Admit (raster budget, then ray tracing budget), Apply (entries
	 * match the admission, skin work in Packet, BLAS updates, each primitive's raster mode and instance state words) and Finish
	 * (initial builds, ray tracing views, dispatches, stats).
	 */
	RENDERER_API void Plan(
		FRHICommandList& RHICmdList,
		FUpdatePacket& Packet,
		FSkinningCacheInstances::FGetSceneInstances GetSceneInstances,
		UE::SkinningCache::FQueryActiveSlots QueryActiveSlots);

	/** Before the plan: the packet holds the storage buffer the plan runs over. */
	void PrepareStorage(FRDGBuilder& GraphBuilder, FUpdatePacket& Packet);

	/** The frame's first scene update commits the plan: the instance state upload takes the plan's results when the graph compiles. */
	void CommitPlan(FRDGBuilder& GraphBuilder, FUpdatePacket& Packet);

	/**
	 * After the committed plan's passes: binds the plan's vertex streams and creates its ray tracing geometries over the committed storage buffer.
	 * A reserved buffer is final when the plan launches, so the plan binds it and this does nothing.
	 */
	void BindStorage(FRDGBuilder& GraphBuilder, FUpdatePacket& Packet);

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
		UE::SkinningCache::ERasterMode RasterMode = UE::SkinningCache::ERasterMode::Inline;
	};

	/** The budget can move primitives to inline skinning: optional primitives drawing from the cache, as of the last plan or registered since. */
	bool CanDemoteRaster() const
	{
		return NumDemotablePrimitives > 0;
	}

	/** The switches decided since the last TakeVertexFactoryChanges, including the last plan's. */
	TConstArrayView<FVertexFactoryChange> GetVertexFactoryChanges() const
	{
		return VertexFactoryChanges;
	}

	/** The switches the last plan decided for primitives still registered with the same mesh object (start of the next render update). */
	RENDERER_API TArray<FVertexFactoryChange> TakeVertexFactoryChanges();

	// Consumption (render)

	/** The buffer holding every entry (Scene.Skinning.SkinningCacheVertexBuffer); null before the first plan. */
	FRDGBufferRef RegisterVertexBuffer(FRDGBuilder& GraphBuilder) const
	{
		return Storage->Register(GraphBuilder);
	}

	/** Makes the entries readable through vertex streams, which the graph doesn't track. Graphics waits here for the frame's skin pass. */
	void UseExternalAccessMode(FRDGBuilder& GraphBuilder) const;

	/** Skins the vertices of the entries the frame's plan scheduled: raster entries and ray tracing entries alike (the frame's first scene update). */
	void Dispatch(FRDGBuilder& GraphBuilder, const UE::SkinningCache::FSceneInputs& SceneInputs, TConstArrayView<FRDGBufferRef> BuiltAdjacencies, FUpdatePacket& Packet);

	/** Primitives are registered or waiting to hand off their resources. */
	bool HasPrimitives() const
	{
		return !Primitives.IsEmpty() || !HandOffPrimitives.IsEmpty();
	}

	/** The primitive's state words address entries: its draws read them this frame or the next (validation of draws). */
	bool IsRasterFromCache(int32 PrimitiveIndex) const;

#if !UE_BUILD_SHIPPING
	struct FPoseReadbackSource
	{
		int32 PrimitiveIndex = INDEX_NONE;
		uint32 TransformBufferOffset = 0;
		uint32 MaxTransformCount = 0;
		uint32 CurrentTransformSlot = 0;
		bool bIsReferencePose = false;
	};

	void RequestPoseReadback(const FSkeletalMeshObject* MeshObject, uint32 InstanceIndex, UE::SkinningCache::EUse Use, TFunction<void(FPoseReadback&&)>&& OnReadback);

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
	RENDERER_API int32 GatherVisualization(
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

	IRayTracingExternalGeometryUpdater& GetRayTracingUpdater()
	{
		return RayTracingUpdates;
	}
#endif

private:
	using FPrimitiveLOD = UE::SkinningCache::FPrimitiveLOD;
	using FPrimitive = UE::SkinningCache::FPrimitive;
	using FSlotEntries = UE::SkinningCache::FSlotEntries;
	using FRasterStats = UE::SkinningCache::FRasterStats;

	struct FStats
	{
		FRasterStats Raster;
		UE::SkinningCache::FRayTracingStats RayTracing;
		uint64 StorageUsedBytes = 0;
		uint64 StorageCommittedBytes = 0;
	};

	FPrimitive* FindPrimitive(int32 PrimitiveIndex);
	const FPrimitive* FindPrimitive(int32 PrimitiveIndex) const;
	UE::SkinningDynamicMeshBounds::FRange GetDynamicMeshBounds(int32 PrimitiveIndex) const;
	int32 AttachPrimitive(int32 PrimitiveIndex, TUniquePtr<FPrimitive> NewPrimitive);
	void HandOffPrimitive(int32 PrimitiveIndex);
	void ResizePrimitive(FPrimitive& Primitive, uint32 NumSlots);
	void RemoveLOD(int32 LODHandle);
	int32 AddLOD(FRHICommandListBase& RHICmdList, const FPrimitive& Primitive, int32 LODIndex);
	bool HasVertexStreams(const FPrimitive& Primitive) const;
	UE::SkinningCache::RecomputeTangents::EMode GetRecomputeMode() const;
	void AddVertexStreams(int32 LODHandle, FSkinnedGeometryVertexFactory::FStreamSlots&& StreamSlots, const FSkeletalMeshLODRenderData& LODData);
	void UpdateStorageBindings(FRHICommandList& RHICmdList, FUpdatePacket& Packet, FRHIBuffer* StorageBuffer);

	UE::SkinningCache::FPrimitiveLODs EnumerateLODs(const FPrimitive& Primitive);
	void AddToRequiredStorage(TOptional<FStorage::FRequiredSize>& RequiredStorageSize, FStorage::FRequiredSize& OptionalEntriesSize, const FPrimitive& Primitive, const UE::SkinningCache::FLODRange& LODRange) const;
	void AdmitRasterPrimitives(TConstArrayView<FPrimitive*> BudgetOrder, UE::SkinningCache::FPlanDemand& Demand, FRasterStats& Stats);
	uint32 GatherLODBoneTransforms(FUpdatePacket& Packet, const FPrimitive& Primitive, const FPrimitiveLOD& LOD) const;
	void PublishInstanceStates(const FPrimitive& Primitive, FSkinningCacheInstances::FGetSceneInstances GetSceneInstances);
	void ReportFrameStats(const FStats& Stats);
	void ReportStats(const FStats& Stats);
	void ReportAllocationFailure();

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
		UE::SkinningCache::EUse Use = UE::SkinningCache::EUse::Raster;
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

		UE::SkinningCache::EUse Use = UE::SkinningCache::EUse::Raster;

		bool bHasPreviousPose = false;
		bool bHasHighPrecisionTangents = false;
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
#if !UE_BUILD_SHIPPING
	FSkinningCacheStateValidation StateValidation;
	FSkinningCacheHistoryValidation HistoryValidation;
	TArray<FPoseReadbackRequest> PoseReadbackRequests;
	TArray<FPendingPoseReadback> PendingPoseReadbacks;
	uint64 LastPoseReadbackFrame = 0;
	uint64 NumMissingAdjacencies = 0;
	uint64 NumMissingRayTracingViews = 0;
	uint64 NumRepeatedSkins = 0;
#endif

	TSparseArray<TUniquePtr<FPrimitive>> Primitives;
	TArray<int32> PrimitiveHandles;
	TBitArray<> RegisteredPrimitives;
	TArray<UE::SkinningDynamicMeshBounds::FRange> DynamicMeshBoundsRanges;
	TArray<TUniquePtr<FPrimitive>> HandOffPrimitives;
	TSparseArray<TUniquePtr<FPrimitiveLOD>> LODs;
	UE::SkinningCache::FLODSources LODSources;
	UE::SkinningCache::FReleaseList DeferredReleases;

	FStats ReportedStats;
	TArray<FVertexFactoryChange> VertexFactoryChanges;
	int32 NumDemotablePrimitives = 0;

#if RHI_RAYTRACING
	UE::SkinningCache::RayTracing::FGeometryUpdates RayTracingUpdates;
#endif

	int32 NumHandOffs = 0;
	const bool bIsRecomputeTangentsAvailable;
	bool bHasReportedAllocationFailure = false;
};
