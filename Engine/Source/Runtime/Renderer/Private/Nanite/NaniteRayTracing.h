// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NaniteShared.h"
#include "NaniteRayTracingASCache.h"

#include "CoreMinimal.h"
#include "SpanAllocator.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "Nanite/NaniteQualityScaling.h"
#include "Rendering/NaniteResources.h"

#include "MeshPassProcessor.h"
#include "RayTracingInstanceBufferUtil.h"
#include "InstanceCulling/InstanceCullingLoadBalancer.h"

#include "Experimental/Containers/SherwoodHashTable.h"

#if RHI_RAYTRACING

class FScene;
class FGPUScene;
class FRayTracingScene;
struct FRayTracingInstanceStreamBuildParams;
struct FRayTracingInstanceStreamData;

namespace Nanite
{
	using FRayTracingLoadBalancer = TInstanceCullingLoadBalancer<SceneRenderingAllocator>;

	class FRayTracingManager : public FRenderResource
	{
	public:
		FRayTracingManager();
		~FRayTracingManager();

		void Initialize();
		void Shutdown();

		virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
		virtual void ReleaseRHI() override;

		void Add(FPrimitiveSceneInfo* SceneInfo);
		void Remove(FPrimitiveSceneInfo* SceneInfo);
		
		void AddVisiblePrimitives(const FViewInfo& View, TConstArrayView<const FPrimitiveSceneInfo*> SceneInfos);

		void PostSceneUpdate(FRDGBuilder& GraphBuilder);
		void PostStreamingUpdate(FRDGBuilder& GraphBuilder);

		void PreRender(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniformBuffer, const FGPUScene& GPUScene, FIntPoint RasterTextureSize);
		void PostRender(FRDGBuilder& GraphBuilder);

		void RenderDebugInfo(FRDGBuilder& GraphBuilder);

		void EndFrame();

		void AddInstancesToScene(FRDGBuilder& GraphBuilder, const FRayTracingInstanceStreamData& StreamData, const FRayTracingInstanceStreamBuildParams& Params, FSceneUniformBuffer& SceneUniformBuffer);

		uint32 GetNumAppendInstances() const;

		bool ProcessBuildRequests(FRDGBuilder& GraphBuilder);

		FRDGBufferSRV* GetAuxiliaryDataSRV(FRDGBuilder& GraphBuilder) const
		{
			return GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(AuxiliaryDataBuffer));
		}

		// Returns acceleration structure buffers that the TLAS build implicitly reads via GPU virtual addresses.
		// These must be declared as dependencies in the TLAS build pass to ensure proper BVHWrite->BVHRead barriers.
		void GetTLASBuildDependencies(FRDGBuilder& GraphBuilder, FRDGBufferAccessArray& OutBufferAccesses) const;

		FRHIRayTracingGeometry* GetRayTracingGeometry(const FPrimitiveSceneInfo* SceneInfo) const;
		uint32 GetRayTracingGeometrySegmentCount(const FPrimitiveSceneInfo* SceneInfo) const;

		bool CheckModeChanged();

		/** Ray tracing mode for the current frame, latched by CheckModeChanged() in RayTracing::OnRenderBegin. */
		ERayTracingMode GetCurrentMode() const
		{
			return bCurrentMode;
		}

		void OnModeChanged();

		// Fills the scene independent part of the uniform parameters.
		void SetUniformParameters(FRDGBuilder& GraphBuilder, bool bShouldRenderNanite, FNaniteRayTracingUniformParameters& OutParameters) const;

		UE_DEPRECATED(6.0, "Only kept for the deprecated GetPublicGlobalRayTracingUniformBuffer().")
		void SetLastUniformBuffer(TRDGUniformBufferRef<FNaniteRayTracingUniformParameters> InUniformBuffer) { LastUniformBuffer = InUniformBuffer; }
		UE_DEPRECATED(6.0, "Only kept for the deprecated GetPublicGlobalRayTracingUniformBuffer().")
		TRDGUniformBufferRef<FNaniteRayTracingUniformParameters> GetLastUniformBuffer() const { return LastUniformBuffer; }

	private:
		class FClusterStreamOutBuffers
		{
		public:
			FClusterStreamOutBuffers(uint32 MaxClusters);

			void Initialize(FRDGBuilder& GraphBuilder, uint32 InMaxGeometryIndex, uint32 InMaxUniqueGeometryCount);
			void RequestScratch(FRDGBuilder& GraphBuilder, uint32 Size);
			void RequestStaging(FRDGBuilder& GraphBuilder, uint32 Size);
			void Cleanup();

			const uint32 MaxClusters;
			const uint32 MaxNumVertices;
			const uint32 MaxNumIndices;
			const uint32 MaxNumTriangles;

			FRDGBufferRef ClusterVertexBuffer;
			FRDGBufferRef ClusterIndexBuffer;
			FRDGBufferRef ClusterGeometryIndexAndFlagsBuffer;
			FRDGBufferRef ClusterCountBuffer;
			FRDGBufferRef ClusterBuildDescBuffer;

			FRayTracingClusterOperationInitializer ClusterBuildOpInitializer = {};
			FRayTracingClusterOperationSize ClusterBuildOpSize = {};
			FRDGBufferRef ScratchBuffer;
			FRDGBufferRef StagingBuffer;

		private:

			uint32 MaxGeometryIndex = 0;
			uint32 MaxUniqueGeometryCount = 1;

			// Keep consistent sizes for these buffers frame to frame to avoid thrashing the buffer pool
			uint32 ScratchSize = 0;
			uint32 StagingSize = 0;

			bool bUpdateClusterBuildOpSize = true;
		};

		// Identifies which per-part capacity a readback entry belongs to.
		// The cut request layout is rebuilt every frame, so results are matched by geometry identity instead of request index.
		struct FBLASClusterCountRequestSnapshot
		{
			uint32 RuntimeResourceID = 0;
			uint32 GeometryGeneration = 0;
			uint32 CutRequestIndex = 0;	// Relative to the geometry (see FInternalData::GetNumCutRequests), which is also its BLASClusterCapacities index.
			uint32 MaxClusters = 0;
			uint32 CutClusterBound = 0;	// GetCutClusterBound when the request was issued, to detect a cut that exceeds its bound.
		};

		void RequestUpdates(const TMap<uint32, uint32>& InUpdateRequests, const TSet<FPageInfo>& InInstalledPages, const TSet<FPageInfo>& InUninstalledPages);
		FRDGBufferRef PreparePackedNaniteViewsBuffer(FRDGBuilder& GraphBuilder, FIntPoint RasterTextureSize);

		void ProcessPendingSegmentMappingUploads(FRDGBuilder& GraphBuilder);
		void ProcessPendingAssemblyPartDataUploads(FRDGBuilder& GraphBuilder);
		void ProcessUpdateRequestsModeStreamOut(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniformBuffer);
		void ProcessUpdateRequestsModeCLAS(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniformBuffer);
		void UpdateStreaming(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniformBuffer, const FGPUScene& GPUScene, FIntPoint RasterTextureSize);

		void ResizeCLASBufferIfNeeded(FRDGBuilder& GraphBuilder);
		void ResizeBLASCacheIfNeeded(FRDGBuilder& GraphBuilder);

		void UpdateCLASMaxSize();

		void StreamOutClusters(
			FRDGBuilder& GraphBuilder,
			FGlobalShaderMap* ShaderMap,
			uint32 NumRequests,
			FRDGBufferRef RequestBuffer,
			FRDGBufferRef ResourceAddressesBuffer,
			FRDGBufferRef SegmentMappingBuffer);

		// Resizes ReferenceErrorsBuffer to cover every root page and resets all entries to the clear value.
		FRDGBufferRef ResetReferenceErrors(FRDGBuilder& GraphBuilder);

		// Creates this frame's assembly collapse slot selection (InstanceCollapseBitsBufferRDG, CollapseRequestedBufferRDG), cleared to no selection.
		void CreateCollapseSelectionBuffers(FRDGBuilder& GraphBuilder, const FGPUScene& GPUScene);

		// Computes the collapse error of the assemblies in PendingCollapseErrorScans into CollapseErrorsBuffer (CLAS mode only).
		// Must run before anything reads CollapseErrorsBuffer in the frame.
		void ScanPendingAssemblyCollapseErrors(FRDGBuilder& GraphBuilder);

		void CalculateReferenceErrors(
			FRDGBuilder& GraphBuilder,
			FSceneUniformBuffer& SceneUniformBuffer,
			FRDGBufferSRVRef PackedNaniteViews,
			const FRayTracingLoadBalancer::FGPUData& LoadBalancerGPUData);

		void BuildCLASForPages(
			FRDGBuilder& GraphBuilder,
			const TArray<FPageInfo>& Pages,
			FRDGBufferRef ResourceAddressesBufferRDG,
			FRDGBufferRef PageAllocationResultsBuffer,
			uint32 MaxPageAllocationResults,
			uint32 BaseResultIndex);

		void ProcessPagesPendingAdd(FRDGBuilder& GraphBuilder);
		void ProcessPagesPendingRemove(FRDGBuilder& GraphBuilder);
		void ProcessPagesPendingCLASBuild(FRDGBuilder& GraphBuilder);
		void ProcessReadbackResults(FRDGBuilder& GraphBuilder);
		void ProcessBLASClusterCountReadbacks();
		void EnqueueBLASClusterCountReadback(FRDGBuilder& GraphBuilder, FRDGBufferRef BLASClusterCountBuffer, TArray<FBLASClusterCountRequestSnapshot> Requests);
		void ProcessPendingPages(FRDGBuilder& GraphBuilder);
		void UpdateRayTracingQualityScale();
		void ReclaimCLASIfNeeded(FRDGBuilder& GraphBuilder);
		void EnqueueCLASAllocatorReadback(FRDGBuilder& GraphBuilder);
		void UpdateBLAS(FRDGBuilder& GraphBuilder);
		void DebugModeCLAS(FRDGBuilder& GraphBuilder);
		void ResetPageState(FRDGBuilder& GraphBuilder);
		void VerifyState();

		uint32 GetRequestedCLASBlockSize() const;
		uint32 GetMaxPageInstallBatchSize() const;

		uint32 GetEstimatedNumBlocksForClusters(uint32 NumClusters) const;
		uint32 GetAverageBlocksPerPage() const;

		enum class ECutRequestKind : uint8
		{
			Base,
			AssemblyPart,
			Collapse,
		};

		struct FInternalData
		{
			TSet<FPrimitiveSceneInfo*> Primitives;
			uint32 RuntimeResourceID;
			uint32 GeometryGeneration = 0;
			uint32 HierarchyOffset;
			uint32 AssemblyTransformOffset;
			uint32 NumClusters;
			uint32 NumNodes;
			uint32 NumVertices;
			uint32 NumTriangles;
			uint32 NumMaterials;
			uint32 NumSegments;
			uint32 NumAssemblyTransforms;
			uint32 NumAssemblyParts = 0;

			uint32 NumResidentClusters;
			uint32 NumResidentClustersUpdate;

			// Upper bound of the clusters the base mesh cut request (BLAS 0) can emit (see FResources::MaxRayTracingCutClusters).
			uint32 MaxCutClusters = 0;

			// Upper bound of the clusters the cut request of each assembly part can emit (see FResources::MaxRayTracingCutClustersPerAssemblyPart).
			// Both are empty for geometries that aren't assemblies.
			TArray<uint32> MaxCutClustersPerAssemblyPart;
			TArray<uint32> AssemblyTransformToAssemblyPart;

			bool IsAssembly() const
			{
				return NumAssemblyTransforms > 0u;
			}

			ECutRequestKind GetCutRequestKind(uint32 CutRequestIndex) const
			{
				// A geometry's cut requests are:
				// - base mesh (BLAS 0);
				// - one per assembly part when it shares assembly part BLAS, otherwise one per assembly transform;
				// - collapse slot;
				check(CutRequestIndex < GetNumCutRequests());
				return CutRequestIndex == 0u ? ECutRequestKind::Base
					: IsCollapseCutRequest(CutRequestIndex) ? ECutRequestKind::Collapse 
					: ECutRequestKind::AssemblyPart;
			}

			// Assembly part index of an ECutRequestKind::AssemblyPart cut request.
			uint32 GetCutRequestAssemblyPartIndex(uint32 CutRequestIndex) const
			{
				check(GetCutRequestKind(CutRequestIndex) == ECutRequestKind::AssemblyPart);
				return SharesAssemblyPartBLAS() ? CutRequestIndex - 1u : AssemblyTransformToAssemblyPart[CutRequestIndex - 1u];
			}

			// Upper bound of the clusters a cut request can emit. At least 1, as requests must reserve at least one address
			// (the cut emits nothing until the root page is installed).
			uint32 GetCutClusterBound(uint32 CutRequestIndex) const
			{
				// Both base and collapse slot cut only contain base mesh clusters so use MaxCutClusters.
				const uint32 Bound = GetCutRequestKind(CutRequestIndex) == ECutRequestKind::AssemblyPart ? MaxCutClustersPerAssemblyPart[GetCutRequestAssemblyPartIndex(CutRequestIndex)] : MaxCutClusters;
				return FMath::Max(Bound, 1u);
			}

			TArray<uint32> BLASClusterCapacities; // Indexed by cut request.

			uint32 PrimitiveId;

			TArray<uint32> SegmentMapping;
			uint32 SegmentMappingOffset = INDEX_NONE;

			uint32 BLASDataOffset = INDEX_NONE;

			// Assembly part sharing: one BLAS per assembly part instead of one per assembly transform.
			// See FNaniteRayTracingAssemblyGeometry for the BLAS data and assembly part data layouts.
			uint32 AssemblyPartDataOffset = INDEX_NONE;

			bool SharesAssemblyPartBLAS() const
			{
				return AssemblyPartDataOffset != INDEX_NONE;
			}

			// Assemblies get a second reference slot: the base mesh cut at its collapse error (see ScanPendingAssemblyCollapseErrors), which has no assembly part instances,
			// so an instance using it is a single TLAS instance. Allocated for every assembly, whether or not its collapse error is valid.
			bool HasCollapseSlot() const
			{
				return IsAssembly();
			}

			// BLAS data entry of the collapse slot, relative to BLASDataOffset. It follows every other entry.
			uint32 GetCollapseBLASIndex() const
			{
				check(HasCollapseSlot());
				return 1u + NumAssemblyTransforms + (SharesAssemblyPartBLAS() ? NumAssemblyParts : 0u);
			}

			// The collapse slot is the last cut request.
			bool IsCollapseCutRequest(uint32 CutRequestIndex) const
			{
				return HasCollapseSlot() && CutRequestIndex == GetNumCutRequests() - 1u;
			}

			// Number of BLAS data entries this geometry needs.
			// - Entry 0 is the base geometry (clusters with no assembly transform);
			// - Entries 1..NumAssemblyTransforms are what the assembly transforms' instances read (when sharing, those are records pointing at the part builds that follow them); 
			// - Last entry is the collapse slot;
			uint32 GetNumBLASDataEntries() const
			{
				return 1u + NumAssemblyTransforms + (SharesAssemblyPartBLAS() ? NumAssemblyParts : 0u) + (HasCollapseSlot() ? 1u : 0u);
			}

			// Number of cut requests (and BLAS builds) per frame:
			// - base;
			// - one per assembly part when sharing, otherwise one per assembly transform;
			// - collapse slot;
			uint32 GetNumCutRequests() const
			{
				return 1u + (SharesAssemblyPartBLAS() ? NumAssemblyParts : NumAssemblyTransforms) + (HasCollapseSlot() ? 1u : 0u);
			}

			// BLAS data entry, relative to BLASDataOffset, built by a cut request.
			uint32 GetCutRequestBLASIndex(uint32 CutRequestIndex) const
			{
				const ECutRequestKind Kind = GetCutRequestKind(CutRequestIndex);
				if (Kind == ECutRequestKind::Collapse)
				{
					return GetCollapseBLASIndex();
				}

				if (SharesAssemblyPartBLAS() && Kind == ECutRequestKind::AssemblyPart)
				{
					return NumAssemblyTransforms + CutRequestIndex;
				}

				return CutRequestIndex;
			}

			// Size in uints of the assembly part data (see FNaniteRayTracingAssemblyGeometry).
			uint32 GetAssemblyPartDataSize() const
			{
				return NumAssemblyTransforms + FMath::DivideAndRoundUp(NumAssemblyTransforms, 32u) + NumAssemblyParts + FMath::DivideAndRoundUp(NumAssemblyParts, 32u);
			}

			// Offset to store in the primitive shader data.
			uint32 GetPrimitiveShaderDataOffset() const
			{
				// The GPUScene field is shared between the mutually exclusive ray tracing modes:
				// - StreamOut: auxiliary (per-triangle) data offset;
				// - CLAS: BLAS data index;
				return GetRayTracingMode() == ERayTracingMode::CLAS ? BLASDataOffset : AuxiliaryDataOffset;
			}

			FDebugName DebugName;

			FRayTracingGeometryRHIRef RayTracingGeometryRHI;

			uint32 AuxiliaryDataOffset = INDEX_NONE;
			uint32 AuxiliaryDataSize = 0;

			uint32 StagingAuxiliaryDataOffset = INDEX_NONE;
			int32 BaseMeshDataOffset = -1;
			bool bUpdating = false;
		};

		struct FPendingBuild
		{
			FRayTracingGeometryRHIRef RayTracingGeometryRHI;
			uint32 GeometryId;
		};

		TMap<uint32, uint32> ResourceToRayTracingIdMap;
		TSparseArray<FInternalData*> Geometries;

		void InvalidateBLASCacheEntries(const FInternalData& Data);

		struct FVisiblePrimitive
		{
			const FPrimitiveSceneInfo* SceneInfo;
			uint32 ViewIndex;
		};

		TSet<uint32> VisibleGeometries;

		// Views with at least one visible primitive this frame, indexed by FVisiblePrimitive::ViewIndex.
		TArray<const FViewInfo*> VisibleViews;

		// One entry per (view, primitive) pair since each view's TLAS only contains its own instances.
		TArray<FVisiblePrimitive> VisiblePrimitives;

		TSet<uint32> GeometriesPendingUpdate;
		TSet<uint32> GeometriesPendingRemove;

		TSet<FPageInfo> PagesPendingAdd;
		TSet<FPageInfo> PagesPendingRemove;
		TSet<FPageInfo> PagesPendingCLASBuild;

		TRefCountPtr<FRDGPooledBuffer> AuxiliaryDataBuffer;
		FSpanAllocator AuxiliaryDataAllocator;

		TRefCountPtr<FRDGPooledBuffer> StagingAuxiliaryDataBuffer;

		TRefCountPtr<FRDGPooledBuffer> VertexBuffer;
		TRefCountPtr<FRDGPooledBuffer> IndexBuffer;

		TRefCountPtr<FRDGPooledBuffer> SegmentMappingBuffer;
		FSpanAllocator SegmentMappingAllocator;
		FRDGScatterUploadBuffer SegmentMappingUploadBuffer;
		TSet<uint32> PendingSegmentMappingUpload;
		uint32 PendingSegmentMappingUploadCount = 0;

		TRefCountPtr<FRDGPooledBuffer> AssemblyPartDataBuffer;
		FSpanAllocator AssemblyPartDataAllocator;
		FRDGScatterUploadBuffer AssemblyPartDataUploadBuffer;
		TSet<uint32> PendingAssemblyPartDataUpload;
		uint32 PendingAssemblyPartDataUploadCount = 0;

		uint32 MaxGeometryIndex = 0;
		uint32 MaxUniqueGeometryCount = 1;

		TRefCountPtr<FRDGPooledBuffer> ReferenceErrorsBuffer;

		// Per root page collapse error of assemblies, owner tagged (see NANITE_RAYTRACING_COLLAPSE_ERROR_ENTRY_SIZE).
		// Written once per geometry by ScanPendingAssemblyCollapseErrors and never released, so it doesn't need to be cleared when root pages are reused.
		TRefCountPtr<FRDGPooledBuffer> CollapseErrorsBuffer;
		uint32 NumCollapseErrorEntries = 0;
		TSet<uint32> PendingCollapseErrorScans;	// Geometry ids.

		// Assembly collapse slot selection, written by CalculateReferenceErrors (see NANITE_RAYTRACING_COLLAPSE_*).
		// Only valid from UpdateStreaming to PostRender of one scene render, consumers treat null as no selection.
		FRDGBufferRef CollapseRequestedBufferRDG = nullptr;		// Per root page, read by UpdateBLAS.
		FRDGBufferRef InstanceCollapseBitsBufferRDG = nullptr;	// Per GPUScene instance, read by AddInstancesToScene.
		uint32 NumInstanceCollapseWords = 0;

		TRefCountPtr<FRDGPooledBuffer> CLASResourceAddressesBuffer;
		TRefCountPtr<FRDGPooledBuffer> BLASResourceAddressesBuffer;

		TRefCountPtr<FRDGPooledBuffer> CLASBuffer;
		TRefCountPtr<FRDGPooledBuffer> CLASAllocatorBuffer;

		TRefCountPtr<FRDGPooledBuffer> PageDataBuffer;
		FRDGScatterUploadBuffer PageDataUploadBuffer;

		TRefCountPtr<FRDGPooledBuffer> CLASDataBuffer;
		FSpanAllocator CLASDataAllocator;
		FRDGScatterUploadBuffer CLASDataUploadBuffer;

		TSharedPtr<FClusterStreamOutBuffers> StreamOutBuffers;

		TSharedPtr<FNaniteRayTracingBLASCache> BLASCache;

		uint32 CLASMaxSize = 0; // Max driver-reported CLAS size
		uint32 CLASMaxSizeMaxGeometryIndex = 0;
		uint32 CLASMaxSizeMaxUniqueGeometryCount = 1;

		uint32 CLASPoolBlockSize = 0;
		uint32 CLASPoolNumBlocks = 0;
		uint32 CLASNumRequiredBlocks = 0;
		uint32 CLASNumBlocksAllocated = 0;
		uint32 CLASNumPagesAllocated = 0;
		uint32 CLASNumClustersInRequiredBlocks = 0;

		uint32 CLASNumRootClusters = 0;

		// Sum of blocks reserved by builds that have been dispatched but whose allocation result has not landed.
		uint32 CLASNumReservedBlocksInFlight = 0;

		// set of GPUPageIndices that failed allocation
		TSet<uint32> PagesFailedAllocation;

		uint32 NumPagesDeferredForCLASBudget = 0;
		uint32 MaxDeferredPageBlocks = 0;
		uint32 CLASNumDeferredClusters = 0;
		uint32 EstimatedPageBlocksHighWaterMark = 0;

		FQualityScalingManager QualityScalingManager;
		float QualityScaleFactor = 1.0f;

		TRefCountPtr<FRDGPooledBuffer> BLASStagingBuffer;

		TRefCountPtr<FRDGPooledBuffer> BLASDataBuffer;
		FSpanAllocator BLASDataAllocator;

		TRefCountPtr<FRDGPooledBuffer> ResourceDataBuffer;

		// True while at least one registered geometry has assembly transforms.
		bool bHasAssemblyGeometries = false;

		uint32 MaxGPUPageIndex = 0;
		uint32 MaxRootPageIndex = 0;

		struct FPageData
		{
			uint32 BaseCLASDataIndex = MAX_uint32;
			uint32 NumClusters = 0;
			uint32 RuntimeResourceID = MAX_uint32;

			uint32 NumAllocatedBlocks = 0;	// blocks currently held; 0 while the CLAS allocation has failed or not completed
			uint32 NumRequiredBlocks = 0;	// blocks the page needs; valid even when the allocation failed
			uint32 NumReservedBlocks = 0;	// blocks reserved at dispatch, released when the allocation result lands

			bool bIsRootPage = false;
		};

		TMap<uint32, FPageData> PageDataMap;

		// Version of each GPUPageIndex. Bumped on every install and uninstall. Used to skip stale readback data.
		TMap<uint32, uint32> GPUPageIndexToVersion;

		struct FCLASReadbackData
		{
			FRHIGPUBufferReadback* ReadbackBuffer = nullptr;
			uint32 BlockSize = 0;
			uint32 PoolNumBlocks = 0;
			uint32 NumBlocksAllocated = 0;
		};

		TArray<FCLASReadbackData> CLASReadbackDatas;
		uint32 CLASReadbackBuffersWriteIndex = 0;
		uint32 CLASReadbackBuffersNumPending = 0;
		bool bPendingCLASAllocatorReadback = false;

		struct FBLASClusterCountReadbackData
		{
			FRHIGPUBufferReadback* ReadbackBuffer = nullptr;
			TArray<FBLASClusterCountRequestSnapshot> Requests;
		};

		TArray<FBLASClusterCountReadbackData> BLASClusterCountReadbackDatas;
		uint32 BLASClusterCountReadbackBuffersWriteIndex = 0;
		uint32 BLASClusterCountReadbackBuffersNumPending = 0;

		struct FPageAllocationReadbackData
		{
			FRHIGPUBufferReadback* ReadbackBuffer = nullptr;
			uint32 NumDispatchedPages = 0;
		};

		TArray<FPageAllocationReadbackData> PageAllocationReadbackDatas;
		uint32 PageAllocationReadbackBuffersWriteIndex = 0;
		uint32 PageAllocationReadbackBuffersNumPending = 0;

		struct FStreamOutReadbackData
		{
			FRHIGPUBufferReadback* MeshDataReadbackBuffer = nullptr;
			uint32 NumMeshDataEntries = 0;

			TArray<uint32> RequestGeometryIds;
		};

		TArray<FStreamOutReadbackData> StreamOutReadbackBuffers;
		uint32 StreamOutReadbackBuffersWriteIndex = 0;
		uint32 StreamOutReadbackBuffersNumPending = 0;

		// Geometries to be built this frame
		TArray<uint32> ScheduledBuilds;
		int32 ScheduledBuildsNumPrimitives = 0;

		// Geometries pending BLAS build due to r.RayTracing.Nanite.MaxBlasBuildsPerFrame throttling
		TArray<FPendingBuild> PendingBuilds;

		uint32 MaxAppendInstances = 0;
		uint32 NextGeometryGeneration = 1;

		FRDGBufferRef StatsBufferRDG = nullptr;
		FRDGBufferUAVRef StatsBufferUAV = nullptr;

		// Instance buffer builds added this frame, which the overlay's assembly stats are summed over.
		uint32 NumInstanceBufferBuilds = 0;

		// Only kept for the deprecated GetPublicGlobalRayTracingUniformBuffer().
		TRDGUniformBufferRef<FNaniteRayTracingUniformParameters> LastUniformBuffer;

		const uint32 MaxReadbackBuffers = 4;

		ERayTracingMode bPrevMode = ERayTracingMode::Fallback;
		ERayTracingMode bCurrentMode = ERayTracingMode::Fallback;

		bool bUpdating = false;
		bool bInitialized = false;

#if !UE_BUILD_SHIPPING
		FDelegateHandle ScreenMessageDelegate;

		int32 NumVerticesHighWaterMark = 0;
		int32 NumIndicesHighWaterMark = 0;
		uint64 StagingBufferSizeHighWaterMark = 0;

		int32 NumVerticesHighWaterMarkPrev = 0;
		int32 NumIndicesHighWaterMarkPrev = 0;
		uint64 StagingBufferSizeHighWaterMarkPrev = 0;
#endif // UE_BUILD_SHIPPING
	};

	extern RENDERER_API TGlobalResource<FRayTracingManager> GRayTracingManager;

	// Uniform buffer of the scene renderer active in GraphBuilder. Returns a default one when no scene renderer with Nanite ray tracing state is active.
	TRDGUniformBufferRef<FNaniteRayTracingUniformParameters> GetRayTracingUniformBuffer(FRDGBuilder& GraphBuilder);
	FRHIUniformBuffer* GetRayTracingUniformBufferRHI(FRDGBuilder& GraphBuilder);

} // namespace Nanite

#endif // RHI_RAYTRACING
