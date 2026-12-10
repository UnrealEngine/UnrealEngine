// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCacheRayTracing.h"

#if RHI_RAYTRACING

#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCachePlanDemand.h"
#include "Skinning/SkinningCacheVertexStreams.h"

#include "Algo/Compare.h"
#include "LogRenderer.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RayTracingGeometry.h"
#include "RenderGraphBuilder.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderUtils.h"
#include "SkeletalRenderPublic.h"
#include "SkinningCacheDefinitions.h"

DECLARE_DWORD_COUNTER_STAT(TEXT("Ray Tracing: Initial Build Triangles"), STAT_SkinningCacheRayTracing_InitialBuildTriangles, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Ray Tracing: Refit Candidates"), STAT_SkinningCacheRayTracing_RefitCandidates, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Ray Tracing: Refits Granted"), STAT_SkinningCacheRayTracing_RefitsGranted, STATGROUP_SkinningCache);

static int32 GSkinningCacheRayTracingBudgetMB = 256;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingBudgetMB(
	TEXT("r.Skinning.Cache.RayTracing.BudgetMB"),
	GSkinningCacheRayTracingBudgetMB,
	TEXT("Ray tracing skinning cache memory (BLASes, plus the entries only ray tracing uses) stays within this many MB.\n")
	TEXT("Slots are admitted closest first; slots that do not fit trace static geometry. 0: unlimited."),
	ECVF_RenderThreadSafe);

static float GSkinningCacheRayTracingAdmissionHysteresis = 0.5f;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingAdmissionHysteresis(
	TEXT("r.Skinning.Cache.RayTracing.AdmissionHysteresis"),
	GSkinningCacheRayTracingAdmissionHysteresis,
	TEXT("Over the ray tracing budget, slots that already have a BLAS rank with their priority (screen radius squared) raised by this fraction,\n")
	TEXT("so slots with nearly equal priorities do not swap, and rebuild, every frame. 0: strictly closest first."),
	ECVF_RenderThreadSafe);

static int32 GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame = 0;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame(
	TEXT("r.Skinning.Cache.RayTracing.MaxInitialBuildTrianglesPerFrame"),
	GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame,
	TEXT("Maximum number of triangles of newly active instanced skinned mesh ray tracing cache slots built per frame, so mass\n")
	TEXT("activations spread over frames (slots waiting for their first build use static ray tracing geometry). Highest ray tracing priority first;\n")
	TEXT("at least one slot is built per frame while any is waiting. Refits share the dynamic geometry budget instead. 0 = unlimited."),
	ECVF_RenderThreadSafe);

#if !UE_BUILD_SHIPPING
static bool GSkinningCacheRayTracingDebugForceOverBudget = false;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingDebugForceOverBudget(
	TEXT("r.Skinning.Cache.RayTracing.Debug.ForceOverBudget"),
	GSkinningCacheRayTracingDebugForceOverBudget,
	TEXT("Admits no ray tracing slot, so every ray traced instance traces the reference pose."),
	ECVF_RenderThreadSafe);
#endif

namespace UE::SkinningCache
{
	void FSkinnedRayTracingGeometry::InitResource(FRHICommandListBase& RHICmdList)
	{
		FRenderResource::InitResource(RHICmdList);
	}

	void FSkinnedRayTracingGeometry::InitRHI(FRHICommandListBase& RHICmdList)
	{
		CreateRayTracingGeometry(RHICmdList, ERTAccelerationStructureBuildPriority::Skip);
	}

	FSkinnedRayTracingGeometry::~FSkinnedRayTracingGeometry()
	{
		ReleaseResource();
	}

	TUniquePtr<FSkinnedRayTracingGeometry> CreateSkinnedRayTracingGeometry(
		FRHICommandListBase& RHICmdList,
		const FRayTracingGeometryInitializer& Template,
		FRHIBuffer* VertexBuffer,
		uint32 VertexBufferOffset,
		uint32 VertexBufferStride,
		uint32 MaxVertices,
		FName DebugName,
		int32 LODIndex,
		uint32 Slot)
	{
		FRayTracingGeometryInitializer Initializer = Template;
		for (FRayTracingGeometrySegment& Segment : Initializer.Segments)
		{
			Segment.VertexBuffer = VertexBuffer;
			Segment.VertexBufferOffset = VertexBufferOffset;
			Segment.VertexBufferStride = VertexBufferStride;
			Segment.MaxVertices = MaxVertices;
		}

		Initializer.DebugName = FDebugName(DebugName, int32(Slot));

		TUniquePtr<FSkinnedRayTracingGeometry> Geometry = MakeUnique<FSkinnedRayTracingGeometry>();
		Geometry->LODIndex = int8(LODIndex);
		Geometry->SetInitializer(MoveTemp(Initializer));
		Geometry->InitResource(RHICmdList);

		if (!Geometry->GetRHI())
		{
			return nullptr;
		}

		return Geometry;
	}

	static uint64 GetNumEvaluatedVertexBufferBytes(uint32 NumVertices)
	{
		return uint64(NumVertices) * sizeof(FVector3f);
	}

	uint64 GetNumGeometryBytesPerSlot(const FLODRayTracingSetup& Setup, bool bHasWPO)
	{
		const uint64 NumBufferBytes = bHasWPO ? GetNumEvaluatedVertexBufferBytes(Setup.NumVertices) : 0;
		return Setup.NumBLASBytesPerSlot + NumBufferBytes;
	}
}

namespace UE::SkinningCache::RayTracing
{
	/** A primitive stays relevant to ray tracing for this many plans after it was last near a ray traced view. */
	constexpr uint32 NumRelevancePlans = 60;

	/** A reference-pose BLAS is kept this many plans after its last static pose instance, so slots at the budget edge don't rebuild it. */
	constexpr uint32 NumReferencePoseReleasePlans = 60;

	/**
	 * Whether the primitive's static pose instances trace a reference-pose BLAS: they need the reference-pose vertex factory of its coarsest LOD.
	 * Instances of slots whose BLAS is pending don't count: their geometry is created after the plan and traced the same frame.
	 */
	static bool NeedsReferencePose(const FPrimitive& Primitive)
	{
		const FRayTracingState& RayTracing = Primitive.RayTracing;

		if (!IsRelevant(Primitive) || !Primitive.IsSkinnedForRayTracing() || Primitive.MeshKind != EMeshKind::Single || RayTracing.StaticPoseInstanceIndices.IsEmpty())
		{
			return false;
		}

		bool bHasLastingStaticPoseInstances = false;
		const uint32 OutOfRangeSlotGroup = FRayTracingState::GetOutOfRangeSlotGroup(Primitive.NumSlots);
		for (uint32 Group = 0; Group <= OutOfRangeSlotGroup; ++Group)
		{
			if (RayTracing.GetGroupInstances(Group).IsEmpty())
			{
				continue;
			}

			if (Group != OutOfRangeSlotGroup)
			{
				const FRayTracingSlot& Slot = RayTracing.Slots[Group];
				const bool bIsTracedBySlot = Slot.IsRayTraceable() || (Slot.State == EBLASState::Pending);
				if (bIsTracedBySlot)
				{
					continue;
				}
			}

			bHasLastingStaticPoseInstances = true;
			break;
		}

		return bHasLastingStaticPoseInstances && Primitive.MeshObject->GetReferencePoseVertexFactory(Primitive.MaxLOD) != nullptr;
	}

	static int32 GetRayTracingSkeletalMeshLODBias()
	{
		static const TConsoleVariableData<int32>* CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.RayTracing.Geometry.SkeletalMeshes.LODBias"));
		return CVar ? CVar->GetValueOnAnyThread() : 0;
	}

	FRayTracingGeometryInitializer MakeReferencePoseInitializer(
		const FSkeletalMeshRenderData& RenderData,
		const FSkeletalMeshLODRenderData& LODData,
		const FRawStaticIndexBuffer16or32Interface& IndexBuffer,
		TFunctionRef<bool(int32 SectionIndex)> IsSectionRayTraced)
	{
		FRayTracingGeometryInitializer Initializer;
		Initializer.IndexBuffer = IndexBuffer.IndexBufferRHI;
		Initializer.IndexBufferStride = LODData.MultiSizeIndexContainer.GetDataTypeSize();
		Initializer.GeometryType = RTGT_Triangles;
		Initializer.OwnerName = RenderData.OwnerName;

		for (int32 SectionIndex = 0; SectionIndex < LODData.RenderSections.Num(); ++SectionIndex)
		{
			const FSkelMeshRenderSection& Section = LODData.RenderSections[SectionIndex];
			FRayTracingGeometrySegment& Segment = Initializer.Segments.AddDefaulted_GetRef();
			Segment.VertexBuffer = LODData.StaticVertexBuffers.PositionVertexBuffer.VertexBufferRHI;
			Segment.VertexBufferElementType = VET_Float3;
			Segment.VertexBufferStride = sizeof(FVector3f);
			Segment.MaxVertices = LODData.GetNumVertices();
			Segment.FirstPrimitive = Section.BaseIndex / 3;
			Segment.NumPrimitives = Section.NumTriangles;
			Segment.bEnabled = IsSectionRayTraced(SectionIndex);

			Initializer.TotalPrimitiveCount += Section.NumTriangles;
		}

		return Initializer;
	}

	/** A built-once BLAS of the LOD's reference pose; null when the LOD has no triangles or creation fails. */
	static TUniquePtr<FSkinnedRayTracingGeometry> CreateReferencePoseGeometry(
		FRHICommandListBase& RHICmdList,
		const FSkeletalMeshRenderData& RenderData,
		int32 LODIndex,
		const FRawStaticIndexBuffer16or32Interface& IndexBuffer)
	{
		const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
		const auto IsSectionRayTraced = [&LODData](int32 SectionIndex)
		{
			const FSkelMeshRenderSection& Section = LODData.RenderSections[SectionIndex];
			return !Section.bDisabled && Section.bVisibleInRayTracing;
		};

		FRayTracingGeometryInitializer Initializer = MakeReferencePoseInitializer(RenderData, LODData, IndexBuffer, IsSectionRayTraced);
		if (Initializer.TotalPrimitiveCount == 0)
		{
			return nullptr;
		}

		Initializer.bFastBuild = false;
		Initializer.bAllowUpdate = false;
		Initializer.bAllowCompaction = false;

		static const FName DebugName(TEXT("SkinningCacheReferencePose"));
		Initializer.DebugName = FDebugName(DebugName, LODIndex);

		TUniquePtr<FSkinnedRayTracingGeometry> Geometry = MakeUnique<FSkinnedRayTracingGeometry>();
		Geometry->LODIndex = int8(LODIndex);
		Geometry->SetInitializer(MoveTemp(Initializer));
		Geometry->InitResource(RHICmdList);

		if (!Geometry->GetRHI())
		{
			return nullptr;
		}

		return Geometry;
	}

	/**
	 * The reference pose geometry is resident and traces the LOD's current index and position buffers: render data re-initialized
	 * in place has new ones, and residency evicts geometries that went untraced for a frame.
	 */
	static bool IsReferencePoseCurrent(const FRayTracingGeometry& Geometry, const FSkeletalMeshLODRenderData& LODData)
	{
		const FRawStaticIndexBuffer16or32Interface* IndexBuffer = LODData.MultiSizeIndexContainer.GetIndexBuffer();
		const FRayTracingGeometryInitializer& Initializer = Geometry.GetInitializer();
		return !Geometry.IsEvicted()
			&& IndexBuffer
			&& Initializer.IndexBuffer == IndexBuffer->IndexBufferRHI
			&& Initializer.Segments[0].VertexBuffer == LODData.StaticVertexBuffers.PositionVertexBuffer.VertexBufferRHI;
	}

	/**
	 * A geometry the cache built was re-created outside the cache without a build (a residency restore re-initializes it with
	 * build priority Skip). Only builds clear GetRequiresBuild, so Built with a required build means it has no built BLAS.
	 */
	static bool IsRestoredWithoutBuild(const FRayTracingGeometry& Geometry, EBLASState State)
	{
		return (State == EBLASState::Built) && Geometry.GetRequiresBuild();
	}

	static bool HaveSameEnabledSegments(const FRayTracingGeometryInitializer& A, const FRayTracingGeometryInitializer& B)
	{
		return Algo::Compare(A.Segments, B.Segments, [](const FRayTracingGeometrySegment& SegmentA, const FRayTracingGeometrySegment& SegmentB)
		{
			return SegmentA.bEnabled == SegmentB.bEnabled;
		});
	}

	static void SetupRayTracing(FPrimitiveLOD& LOD, const FSkeletalMeshObject& MeshObject, bool bHasHighPrecisionTangents)
	{
		const int32 LODIndex = LOD.LODIndex;
		const FSkeletalMeshRenderData& RenderData = MeshObject.GetSkeletalMeshRenderData();
		const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
		const FVertexFactory* VertexFactory = MeshObject.GetStaticSkinVertexFactory(LODIndex, 0, ESkinVertexFactoryMode::RayTracing);
		const FRawStaticIndexBuffer16or32Interface* IndexBuffer = LODData.MultiSizeIndexContainer.GetIndexBuffer();

		if (!VertexFactory || VertexFactory->GetType() != &FLocalVertexFactory::StaticType || !IndexBuffer)
		{
			LOD.bIsRayTracingSetupPending = false;
			return;
		}

		const FLocalVertexFactory& LocalVertexFactory = *static_cast<const FLocalVertexFactory*>(VertexFactory);
		if (!LocalVertexFactory.IsInitialized() || !IndexBuffer->IndexBufferRHI)
		{
			return;
		}

		LOD.bIsRayTracingSetupPending = false;

		TUniquePtr<FLODRayTracingSetup> Setup = MakeUnique<FLODRayTracingSetup>();

		FRayTracingGeometryInitializer& Initializer = Setup->GeometryTemplate;
		const auto IsSectionRayTraced = [&MeshObject, &LODData, LODIndex](int32 SectionIndex)
		{
			return MeshObject.IsSectionVisibleInRayTracing(LODIndex, SectionIndex, LODData.RenderSections[SectionIndex]);
		};

		Initializer = MakeReferencePoseInitializer(RenderData, LODData, *IndexBuffer, IsSectionRayTraced);
		Initializer.bFastBuild = true;
		Initializer.bAllowUpdate = true;
		Initializer.bAllowCompaction = false;

		if (Initializer.TotalPrimitiveCount == 0)
		{
			return;
		}

		Setup->NumTrianglesPerSlot = Initializer.TotalPrimitiveCount;
		Setup->NumVertices = LODData.GetNumVertices();

		// The size query needs vertex buffers; the reference pose has the same vertex count and position format as the skinned poses.
		Setup->NumBLASBytesPerSlot = RHICalcRayTracingGeometrySize(Initializer).ResultSize;

		for (FRayTracingGeometrySegment& Segment : Initializer.Segments)
		{
			Segment.VertexBuffer = nullptr;
		}

		FLocalVertexFactoryUniformShaderParameters UniformParameters;
		GetLocalVFUniformShaderParameters(UniformParameters, &LocalVertexFactory, 0, nullptr, 0, 0);
		UniformParameters.Flags |= UE::HLSL::PackSkinningCacheVertexFactoryFlags(LOD.NumPoseBytes, bHasHighPrecisionTangents);

		Setup->UniformBuffer = TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters>::CreateUniformBufferImmediate(UniformParameters, UniformBuffer_MultiFrame);

		if (LOD.RayTracing)
		{
			const bool bHasNewSegments = !HaveSameEnabledSegments(LOD.RayTracing->GeometryTemplate, Setup->GeometryTemplate);
			Setup->SegmentsGeneration = LOD.RayTracing->SegmentsGeneration + (bHasNewSegments ? 1 : 0);
		}

		LOD.RayTracing = MoveTemp(Setup);
	}

	static FRayTracingSlot* FindSlot(const FSlotRef& Ref)
	{
		TArray<FRayTracingSlot>& Slots = Ref.Primitive->RayTracing.Slots;
		return Slots.IsValidIndex(int32(Ref.Slot)) ? &Slots[Ref.Slot] : nullptr;
	}

	void FGeometryUpdates::ReleaseSlot(FRayTracingSlot& Slot)
	{
		if (Slot.Geometry)
		{
			ReleasedGeometries.Add(MoveTemp(Slot.Geometry));
		}

		if (Slot.EvaluatedVertexBuffer)
		{
			ReleasedEvaluatedVertexBuffers.Add(MoveTemp(Slot.EvaluatedVertexBuffer));
		}

		Slot = FRayTracingSlot();
	}

	bool FGeometryUpdates::CreateGeometries(FRHICommandListBase& RHICmdList, TConstArrayView<FSlotRef> UnbuiltSlots, const FLODs& LODs, FRHIBuffer* StorageBuffer, bool bIsStorageReplaced)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::CreateGeometries);

		// A replacement stays recorded until a render's requests rebind the built geometries: slots made unbuilt before then recreate too.
		bHasReplacedStorageBuffer |= bIsStorageReplaced;

		// A geometry keeps its buffer alive until it is built. A primitive's slots are contiguous.
		TArray<FPrimitive*, SceneRenderingAllocator> ChangedPrimitives;
		bool bCreatedAll = true;

		for (const FSlotRef& Ref : UnbuiltSlots)
		{
			FRayTracingSlot& Slot = *FindSlot(Ref);
			const bool bHasWPO = Ref.Primitive->bHasWPO;
			const bool bReadsReplacedStorage = bHasReplacedStorageBuffer && !bHasWPO;
			if (Slot.Geometry && !bReadsReplacedStorage)
			{
				continue;
			}

			if (Slot.Geometry)
			{
				ReleasedGeometries.Add(MoveTemp(Slot.Geometry));
			}

			if (ChangedPrimitives.IsEmpty() || ChangedPrimitives.Last() != Ref.Primitive)
			{
				ChangedPrimitives.Add(Ref.Primitive);
			}

			const FPrimitiveLOD& LOD = *FindLOD(*Ref.Primitive, LODs, Slot.LODIndex);
			const FLODRayTracingSetup& Setup = *LOD.RayTracing;

			if (bHasWPO)
			{
				static const FName EvaluatedDebugName(TEXT("SkinningCacheEvaluated"));
				const uint32 VertexBufferOffset = 0;
				const uint32 VertexBufferStride = sizeof(FVector3f);
				TUniquePtr<FRWBuffer> VertexBuffer = MakeUnique<FRWBuffer>();
				VertexBuffer->Initialize(RHICmdList, TEXT("SkinningCache.EvaluatedVertices"), sizeof(float), Setup.NumVertices * 3, PF_R32_FLOAT, BUF_UnorderedAccess | BUF_ShaderResource);
				Slot.Geometry = CreateSkinnedRayTracingGeometry(RHICmdList, Setup.GeometryTemplate, VertexBuffer->Buffer, VertexBufferOffset, VertexBufferStride, Setup.NumVertices, EvaluatedDebugName, Slot.LODIndex, Ref.Slot);

				if (!Slot.Geometry)
				{
					bCreatedAll = false;
					continue;
				}

				Slot.EvaluatedVertexBuffer = MoveTemp(VertexBuffer);
				Slot.State = EBLASState::Built;
				Slot.bIsBuildRequired = false;
				NumGeometryBytes += Slot.Geometry->GetSizeInfo().ResultSize + GetNumEvaluatedVertexBufferBytes(Setup.NumVertices);
				continue;
			}

			static const FName SkinnedDebugName(TEXT("SkinningCache"));
			const uint32 NumPoseViewVertices = Layout::GetNumPoseViewVertices(LOD.NumPoseBytes);
			Slot.Geometry = CreateSkinnedRayTracingGeometry(RHICmdList, Setup.GeometryTemplate, StorageBuffer, Slot.VertexOffset, SKINNING_CACHE_NUM_POSITION_BYTES, NumPoseViewVertices, SkinnedDebugName, Slot.LODIndex, Ref.Slot);

			if (!Slot.Geometry)
			{
				bCreatedAll = false;
				continue;
			}

			NumGeometryBytes += Slot.Geometry->GetSizeInfo().ResultSize;
		}

		// The plan published the views before the geometries existed. A slot that failed creation falls back to the static pose.
		for (FPrimitive* Primitive : ChangedPrimitives)
		{
			PublishView(*Primitive, LODs);
		}

		return bCreatedAll;
	}

	void FGeometryUpdates::ResizePrimitive(FPrimitive& Primitive, uint32 NumSlots)
	{
		TArray<FRayTracingSlot>& Slots = Primitive.RayTracing.Slots;

		for (FRayTracingSlot& Slot : MakeArrayView(Slots).RightChop(int32(NumSlots)))
		{
			ReleaseSlot(Slot);
		}

		Slots.SetNum(int32(NumSlots));
		Primitive.RayTracing.RayTracedSlots.SetNum(int32(NumSlots));
	}

	void FGeometryUpdates::ReleaseGeometries(FPrimitive& Primitive)
	{
		for (FRayTracingSlot& Slot : Primitive.RayTracing.Slots)
		{
			ReleaseSlot(Slot);
		}

		ReleaseReferencePose(Primitive);
	}

	void FGeometryUpdates::CancelRequests()
	{
		for (const FSlotRef& Ref : InitialBuilds)
		{
			FRayTracingSlot* Slot = FindSlot(Ref);
			if (Slot && Slot->State == EBLASState::Pending)
			{
				Slot->State = EBLASState::Unbuilt;
			}
		}

		InitialBuilds.Reset();
		RefitSlots.Reset();
		HeldSlots.Reset();

		for (const int32 Handle : ReferencePoseBuilds)
		{
			ReferencePoses[Handle].State = EBLASState::Unbuilt;
		}

		ReferencePoseBuilds.Reset();
	}

	void FGeometryUpdates::Reclaim()
	{
		// Renders no longer read the released geometries.
		for (const TUniquePtr<FSkinnedRayTracingGeometry>& Geometry : ReleasedGeometries)
		{
			NumGeometryBytes -= Geometry->GetSizeInfo().ResultSize;
		}

		for (const TUniquePtr<FRWBuffer>& VertexBuffer : ReleasedEvaluatedVertexBuffers)
		{
			NumGeometryBytes -= VertexBuffer->NumBytes;
		}

		ReleasedGeometries.Reset();
		ReleasedEvaluatedVertexBuffers.Reset();

		CancelRequests();

		// A reference pose that lost its build is not published; holders that still need it queue its rebuild or re-creation.
		for (FReferencePose& ReferencePose : ReferencePoses)
		{
			const bool bHasLostBuild = ReferencePose.Geometry->IsEvicted() || IsRestoredWithoutBuild(*ReferencePose.Geometry, ReferencePose.State);
			if (bHasLostBuild)
			{
				ReferencePose.State = EBLASState::Unbuilt;
			}
		}
	}

	void SetupLODs(const FPrimitive& Primitive, FPrimitiveLODs PrimitiveLODs, const FLODSources& LODSources, int32 MinResidentLOD)
	{
		for (FPrimitiveLOD& LOD : PrimitiveLODs)
		{
			if (LOD.bIsRayTracingSetupPending && LOD.LODIndex >= MinResidentLOD)
			{
				SetupRayTracing(LOD, *Primitive.MeshObject, LODSources[LOD.SourceHandle].bHasHighPrecisionTangents);
			}
		}
	}

	void GroupSlotInstances(FPrimitive& Primitive, TConstArrayView<uint32> InstanceSkinningData, int32 NumInstances)
	{
		const uint32 NumSlots = Primitive.NumSlots;

		const uint32 OutOfRangeSlotGroup = FRayTracingState::GetOutOfRangeSlotGroup(NumSlots);
		const auto GetGroup = [&InstanceSkinningData, OutOfRangeSlotGroup](int32 InstanceIndex)
		{
			const uint32 Slot = InstanceSkinningData.IsValidIndex(InstanceIndex) ? (InstanceSkinningData[InstanceIndex] >> 1) : 0u;
			return FMath::Min(Slot, OutOfRangeSlotGroup);
		};

		// Count each group's instances (offsets shifted by one), then turn the counts into first indices.
		TArray<uint32>& SlotGroupOffsets = Primitive.RayTracing.SlotGroupOffsets;
		SlotGroupOffsets.Reset();
		SlotGroupOffsets.SetNumZeroed(FRayTracingState::GetNumSlotGroupOffsets(NumSlots));

		for (int32 InstanceIndex = 0; InstanceIndex < NumInstances; ++InstanceIndex)
		{
			++SlotGroupOffsets[GetGroup(InstanceIndex) + 1];
		}

		for (int32 GroupIndex = 1; GroupIndex < SlotGroupOffsets.Num(); ++GroupIndex)
		{
			SlotGroupOffsets[GroupIndex] += SlotGroupOffsets[GroupIndex - 1];
		}

		// Scatter the instances into their groups.
		TArray<uint32>& SlotGroupInstances = Primitive.RayTracing.SlotGroupInstances;
		SlotGroupInstances.SetNumUninitialized(NumInstances, EAllowShrinking::No);

		TArray<uint32, TInlineAllocator<64>> NextInGroup(SlotGroupOffsets);
		for (int32 InstanceIndex = 0; InstanceIndex < NumInstances; ++InstanceIndex)
		{
			const uint32 Group = GetGroup(InstanceIndex);
			SlotGroupInstances[NextInGroup[Group]++] = uint32(InstanceIndex);
		}
	}

	void UpdateRelevance(FPrimitive& Primitive, bool bIsNearRayTracedView)
	{
		uint32& NumPlansSinceRelevant = Primitive.RayTracing.NumPlansSinceRelevant;
		NumPlansSinceRelevant = bIsNearRayTracedView ? 0 : FMath::Min(NumPlansSinceRelevant + 1, NumRelevancePlans + 1);
	}

	bool IsRelevant(const FPrimitive& Primitive)
	{
		return Primitive.RayTracing.NumPlansSinceRelevant <= NumRelevancePlans;
	}

	uint64 GetMaxRequiredEntryBytes()
	{
		const uint64 BudgetBytes = Budget::GetBudgetBytes(GSkinningCacheRayTracingBudgetMB);
		return (BudgetBytes > 0) ? BudgetBytes : MAX_uint64;
	}

	bool IsCandidateSlot(const FPrimitive& Primitive, int32 FinestLOD)
	{
		const bool bHasInstances = (FinestLOD != MAX_int8);
		return bHasInstances || !Primitive.bHasActiveSlotProvider;
	}

	void AddToRequiredStorage(FStorage::FRequiredSize& EntriesSize, const FPrimitive& Primitive, const FLODs& LODs, TConstArrayView<int8> FinestLODs, FLODRange SelectableLODs)
	{
		if (!IsRelevant(Primitive))
		{
			return;
		}

		const int32 RayTracingLODBias = GetRayTracingSkeletalMeshLODBias();
		const int32 NumLODs = Primitive.MaxLOD + 1;

		for (uint32 Slot = 0; Slot < Primitive.NumSlots; ++Slot)
		{
			const int32 FinestLOD = FinestLODs[Slot];
			if (!IsCandidateSlot(Primitive, FinestLOD))
			{
				continue;
			}

			const int32 RasterLOD = SelectableLODs.Clamp(FinestLOD);
			const int32 DesiredLOD = LODSelection::SelectRayTracingLOD(RasterLOD, RayTracingLODBias, Primitive.MeshObject->RayTracingMinLOD, SelectableLODs.Min, NumLODs);

			const uint32 NumPoseBytes = GetNumPoseBytes(Primitive, LODs, DesiredLOD);
			const uint32 NumEntryBytes = Layout::GetNumEntryBytes(NumPoseBytes, Layout::NumRayTracingPoseHalves);

			// An allocated entry serves the slot: a resize that fails keeps it.
			const FPrimitiveLOD* LOD = FindLOD(Primitive, LODs, DesiredLOD);
			const bool bHasEntry = LOD && LOD->Entries[Slot].IsAllocated();

			// A required primitive's new raster entries are always admitted, and its finest instance's entry serves the slot.
			const bool bHasNewRasterEntry = Primitive.bIsRequired && Primitive.IsSkinnedForRaster() && Primitive.Raster.IsRasterCacheLOD(DesiredLOD) && (DesiredLOD == FinestLOD);

			if (bHasEntry || bHasNewRasterEntry)
			{
				continue;
			}

			EntriesSize.AddBlocks(1, NumEntryBytes);
		}
	}

	void AdmitSlots(
		FPrimitives& Primitives,
		FLODs& LODs,
		TConstArrayView<FLODRange> SelectableLODs,
		FQueryActiveSlots QueryActiveSlots,
		FPlanDemand& Demand,
		FRayTracingStats& Stats)
	{
		struct FLODCost
		{
			const TBitArray<SceneRenderingBitArrayAllocator>* RasterSlots = nullptr;
			uint64 NumGeometryBytes = 0;
			uint32 NumEntryBytes = 0;
			int32 LODIndex = 0;
		};

		const uint64 RayTracingBudgetBytes = Budget::GetBudgetBytes(GSkinningCacheRayTracingBudgetMB);
		const int32 RayTracingLODBias = GetRayTracingSkeletalMeshLODBias();

		TArray<Budget::FRayTracingSlotCandidate, SceneRenderingAllocator> Candidates;
		TArray<uint32, SceneRenderingAllocator> CandidateSlotIndices;
		Candidates.Reserve(Demand.GetNumRayTracingSlots());
		CandidateSlotIndices.Reserve(Demand.GetNumRayTracingSlots());

		// Reserved for every slot: candidates keep views into it.
		TArray<uint64, SceneRenderingAllocator> CandidateCosts;
		CandidateCosts.Reserve(Demand.GetMaxRayTracingCosts());

		TBitArray<SceneRenderingBitArrayAllocator> ActiveSlots;
		TArray<FLODCost, TInlineAllocator<8>> LODCosts;

		for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			FPrimitive& Primitive = *PrimitivePtr;

			if (!Primitive.IsSkinnedForRayTracing() || !IsRelevant(Primitive))
			{
				continue;
			}

			// Primitives without an active slot provider ray trace every slot.
			const bool bAreSlotsActive = !Primitive.bHasActiveSlotProvider;
			ActiveSlots.Init(bAreSlotsActive, int32(Primitive.NumSlots));

			if (Primitive.bHasActiveSlotProvider)
			{
				const bool bHasActiveSlots = QueryActiveSlots(Primitive.PrimitiveIndex, ActiveSlots);
				if (!bHasActiveSlots)
				{
					continue;
				}

				const bool bIsPaddedSlotActive = false;
				ActiveSlots.SetNum(int32(Primitive.NumSlots), bIsPaddedSlotActive);
			}

			LODCosts.Reset();

			for (FPrimitiveLOD& LOD : FPrimitiveLODs(Primitive.LODHandles, LODs))
			{
				if (!LOD.RayTracing)
				{
					continue;
				}

				const FLODDemand* LODDemand = Demand.FindLOD(LOD.Handle);

				LODCosts.Add(
				{
					  .RasterSlots = LODDemand ? &LODDemand->RasterSlots : nullptr
					, .NumGeometryBytes = GetNumGeometryBytesPerSlot(*LOD.RayTracing, Primitive.bHasWPO)
					, .NumEntryBytes = Layout::GetNumEntryBytes(LOD.NumPoseBytes, Layout::NumRayTracingPoseHalves)
					, .LODIndex = LOD.LODIndex
				});
			}

			const FRayTracingSlotDemand SlotDemand = Demand.GetRayTracingSlots(Primitive);
			const uint32 FirstRayTracingSlot = Demand.GetPrimitive(Primitive.Handle).FirstRayTracingSlot;
			const int32 NumLODs = Primitive.MaxLOD + 1;
			const FLODRange PrimitiveSelectableLODs = SelectableLODs[Primitive.Handle];

			for (const uint32 Slot : EnumerateSetBits(ActiveSlots))
			{
				if (!IsCandidateSlot(Primitive, SlotDemand.FinestRasterLODs[Slot]))
				{
					continue;
				}

				const int32 FirstCost = CandidateCosts.Num();
				check(FirstCost + NumLODs <= CandidateCosts.Max());
				CandidateCosts.AddZeroed(NumLODs);
				const TArrayView<uint64> CostByLOD = MakeArrayView(CandidateCosts).Slice(FirstCost, NumLODs);

				for (const FLODCost& LODCost : LODCosts)
				{
					const bool bIsRasterSlot = LODCost.RasterSlots && (*LODCost.RasterSlots)[Slot];
					CostByLOD[LODCost.LODIndex] = LODCost.NumGeometryBytes + (bIsRasterSlot ? 0 : LODCost.NumEntryBytes);
				}

				const int32 RasterLOD = PrimitiveSelectableLODs.Clamp(SlotDemand.FinestRasterLODs[Slot]);

				const int32 DesiredLOD = LODSelection::SelectRayTracingLOD(
					RasterLOD,
					RayTracingLODBias,
					Primitive.MeshObject->RayTracingMinLOD,
					PrimitiveSelectableLODs.Min,
					NumLODs);

				Candidates.Add(
				{
					  .CostByLOD = CostByLOD
					, .Priority = SlotDemand.Priorities[Slot]
					, .DesiredLOD = DesiredLOD
					, .MaxLOD = Primitive.MaxLOD
					, .CurrentLOD = Primitive.RayTracing.Slots[Slot].LODIndex
				});

				CandidateSlotIndices.Add(FirstRayTracingSlot + Slot);
			}
		}

		TArray<int32, SceneRenderingAllocator> AdmittedLODs;
		AdmittedLODs.SetNumUninitialized(Candidates.Num());

		const float CurrentPriorityScale = 1.0f + FMath::Max(GSkinningCacheRayTracingAdmissionHysteresis, 0.0f);
		uint64 AdmittedBytes = Budget::AdmitRayTracingSlots(Candidates, RayTracingBudgetBytes, CurrentPriorityScale, AdmittedLODs);

#if !UE_BUILD_SHIPPING
		if (GSkinningCacheRayTracingDebugForceOverBudget)
		{
			for (int32& AdmittedLOD : AdmittedLODs)
			{
				AdmittedLOD = INDEX_NONE;
			}

			AdmittedBytes = 0;
		}
#endif

		const TArrayView<int8> SlotAdmittedLODs = Demand.GetRayTracingSlotAdmittedLODs();
		int64 NumAdmittedSlots = 0;

		for (int32 CandidateIndex = 0; CandidateIndex < CandidateSlotIndices.Num(); ++CandidateIndex)
		{
			const int32 AdmittedLOD = AdmittedLODs[CandidateIndex];

			SlotAdmittedLODs[CandidateSlotIndices[CandidateIndex]] = int8(AdmittedLOD);
			NumAdmittedSlots += (AdmittedLOD != INDEX_NONE) ? 1 : 0;
		}

		Stats.BudgetBytes = RayTracingBudgetBytes;
		Stats.AdmittedBytes = AdmittedBytes;
		Stats.AdmittedSlots = NumAdmittedSlots;
		Stats.OverBudgetSlots = Candidates.Num() - NumAdmittedSlots;
	}

	void RequestEntries(const FPrimitive& Primitive, FLODs& LODs, FPlanDemand& Demand)
	{
		const TConstArrayView<int8> AdmittedLODs = Demand.GetRayTracingSlots(Primitive).AdmittedLODs;
		for (uint32 Slot = 0; Slot < Primitive.NumSlots; ++Slot)
		{
			const FPrimitiveLOD* LOD = FindLOD(Primitive, LODs, AdmittedLODs[Slot]);
			if (LOD && LOD->RayTracing)
			{
				Demand.FindOrAddLOD(*LOD).RayTraceSlots[Slot] = true;
			}
		}
	}

	void FGeometryUpdates::UpdateSlots(
		FPrimitive& Primitive,
		const FLODs& LODs,
		FPlanDemand& Demand,
		TArray<Budget::FRayTracingBuildCandidate, SceneRenderingAllocator>& OutBuildCandidates,
		TArray<FSlotRef, SceneRenderingAllocator>& OutUnbuiltSlots)
	{
		const FRayTracingSlotDemand SlotDemand = Demand.GetRayTracingSlots(Primitive);

		for (uint32 SlotIndex = 0; SlotIndex < Primitive.NumSlots; ++SlotIndex)
		{
			FRayTracingSlot& Slot = Primitive.RayTracing.Slots[SlotIndex];
			const int32 AdmittedLOD = SlotDemand.AdmittedLODs[SlotIndex];
			const FPrimitiveLOD* LOD = FindLOD(Primitive, LODs, AdmittedLOD);
			const FLODRayTracingSetup* Setup = LOD ? LOD->RayTracing.Get() : nullptr;
			const FSlotEntries::FEntry* Entry = Setup ? &LOD->Entries[SlotIndex] : nullptr;
			const FBLASActionInputs ActionInputs =
			{
				  .RayTracedLOD = AdmittedLOD
				, .SegmentsGeneration = Setup ? Setup->SegmentsGeneration : 0
				, .bHasLostBuild = Slot.Geometry && (Slot.Geometry->IsEvicted() || IsRestoredWithoutBuild(*Slot.Geometry, Slot.State))
				, .bHasWPO = Primitive.bHasWPO
			};
			const EBLASAction Action = SelectBLASAction(Slot, Entry, ActionInputs);
			const bool bRecreates = (Action == EBLASAction::Recreate || Action == EBLASAction::RecreateRequired);

			if (Action == EBLASAction::Release || bRecreates)
			{
				ReleaseSlot(Slot);
			}

			if (Action == EBLASAction::RecreateRequired)
			{
				Slot.bIsBuildRequired = true;
			}

			// Slots without an allocated entry aren't ray traced from the cache.
			if (!Entry || !Entry->IsAllocated())
			{
				continue;
			}

			// Geometries are created over the storage buffer once the plan commits it.
			if (Action == EBLASAction::Create || bRecreates)
			{
				Slot.LODIndex = int8(AdmittedLOD);
				Slot.SegmentsGeneration = Setup->SegmentsGeneration;
			}

			if (Action == EBLASAction::Create || bRecreates || Action == EBLASAction::Rebuild)
			{
				Slot.EntryOffset = Entry->Block.Offset;
				Slot.State = EBLASState::Unbuilt;
			}

			// Built BLASes refit at the entry's new pose, unless a topology/deformation change requires a rebuild.
			Slot.VertexOffset = Layout::GetCurrentPoseOffset(*Entry, LOD->NumPoseBytes);

			const FLODDemand* LODDemand = Demand.FindLOD(LOD->Handle);

			if (Primitive.bHasWPO)
			{
				Slot.EntryOffset = Entry->Block.Offset;

				if (!Slot.Geometry)
				{
					OutUnbuiltSlots.Add({ .Primitive = &Primitive, .Slot = SlotIndex });
				}
				else if (LODDemand && LODDemand->bRequiresBLASRebuild)
				{
					const bool bRequiresBuild = true;
					Slot.Geometry->SetRequiresBuild(bRequiresBuild);
				}

				continue;
			}

			if (Slot.State == EBLASState::Built && LODDemand && LODDemand->bRequiresBLASRebuild)
			{
				Slot.State = EBLASState::Unbuilt;
			}

			if (Slot.State == EBLASState::Built)
			{
				if (Entry->bWasSkinnedLastPlan)
				{
					const bool bRequiresUpdate = true;
					Slot.Geometry->SetRequiresUpdate(bRequiresUpdate);
				}

				const FSlotRef BuiltRef = { .Primitive = &Primitive, .Slot = SlotIndex };

				if (Slot.Geometry->GetRequiresUpdate())
				{
					RefitSlots.Add({ .Ref = BuiltRef, .PrimitiveIndex = Primitive.PrimitiveIndex });
				}
				else
				{
					HeldSlots.Add(BuiltRef);
				}

				continue;
			}

			const FSlotRef Ref = { .Primitive = &Primitive, .Slot = SlotIndex };

			OutBuildCandidates.Add(
			{
				  .Ref = Ref
				, .Priority = SlotDemand.Priorities[SlotIndex]
				, .NumTriangles = Setup->NumTrianglesPerSlot
				, .bIsRequired = IsInitialBuildRequired(Action, Slot)
			});

			OutUnbuiltSlots.Add(Ref);
		}
	}

	void FGeometryUpdates::SelectInitialBuilds(TArrayView<Budget::FRayTracingBuildCandidate> BuildCandidates, bool bCompactsStorage)
	{
		const uint64 MaxInitialBuildTriangles = bCompactsStorage ? 0 : uint64(FMath::Max(GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame, 0));
		const uint64 NumInitialBuildTriangles = Budget::SelectRayTracingInitialBuilds(BuildCandidates, MaxInitialBuildTriangles, InitialBuilds);

		for (const FSlotRef& Ref : InitialBuilds)
		{
			Ref.Primitive->RayTracing.Slots[Ref.Slot].State = EBLASState::Pending;
		}

		INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_InitialBuildTriangles, NumInitialBuildTriangles);
		CSV_CUSTOM_STAT(SkinningCache, InitialBuildTriangles, int32(NumInitialBuildTriangles), ECsvCustomStatOp::Accumulate);
	}

	bool PublishView(FPrimitive& Primitive, const FLODs& LODs)
	{
		FRayTracingState& RayTracing = Primitive.RayTracing;

		for (uint32 SlotIndex = 0; SlotIndex < Primitive.NumSlots; ++SlotIndex)
		{
			const FRayTracingSlot& Slot = RayTracing.Slots[SlotIndex];
			FSkinningRayTracingSlot& RayTracedSlot = RayTracing.RayTracedSlots[SlotIndex];
			RayTracedSlot = FSkinningRayTracingSlot();

			if (!Slot.IsRayTraceable())
			{
				continue;
			}

			RayTracedSlot.Geometry = Slot.Geometry.Get();
			RayTracedSlot.LODIndex = Slot.LODIndex;

			if (Primitive.bHasWPO)
			{
				check(Slot.EvaluatedVertexBuffer);
				RayTracedSlot.EvaluatedVertexBuffer = Slot.EvaluatedVertexBuffer.Get();
				continue;
			}

			RayTracedSlot.VertexFactoryUniformBuffer = FindLOD(Primitive, LODs, Slot.LODIndex)->RayTracing->UniformBuffer.GetReference();
		}

		RayTracing.StaticPoseInstanceIndices.Reset();

		if (!RayTracing.HasSlotGroups(Primitive.NumSlots))
		{
			return false;
		}

		const uint32 OutOfRangeSlotGroup = FRayTracingState::GetOutOfRangeSlotGroup(Primitive.NumSlots);
		for (uint32 Group = 0; Group <= OutOfRangeSlotGroup; ++Group)
		{
			const TConstArrayView<uint32> GroupInstances = RayTracing.GetGroupInstances(Group);
			const bool bRayTracesStaticPose = (Group == OutOfRangeSlotGroup) || !RayTracing.RayTracedSlots[Group].Geometry;

			if (!GroupInstances.IsEmpty() && bRayTracesStaticPose)
			{
				RayTracing.StaticPoseInstanceIndices.Append(GroupInstances);
			}
		}

		return true;
	}

#if !UE_BUILD_SHIPPING
	void AuditPrimitive(const FPrimitive& Primitive, const FLODs& LODs, TArray<FString>& OutErrors)
	{
		const TArray<FRayTracingSlot>& Slots = Primitive.RayTracing.Slots;

		for (int32 SlotIndex = 0; SlotIndex < Slots.Num(); ++SlotIndex)
		{
			const FRayTracingSlot& Slot = Slots[SlotIndex];
			if (!Slot.Geometry)
			{
				continue;
			}

			const FPrimitiveLOD* LOD = FindLOD(Primitive, LODs, Slot.LODIndex);
			if (!LOD || !LOD->RayTracing || uint32(SlotIndex) >= LOD->Entries.GetNumSlots())
			{
				OutErrors.Add(FString::Printf(TEXT("Primitive %d slot %d: BLAS at LOD %d without ray tracing setup"), Primitive.PrimitiveIndex, SlotIndex, int32(Slot.LODIndex)));
				continue;
			}

			const FSlotEntries::FEntry& Entry = LOD->Entries[SlotIndex];
			const bool bIsOverEntry = Entry.IsAllocated()
				&& Slot.EntryOffset == Entry.Block.Offset
				&& Slot.VertexOffset == Layout::GetCurrentPoseOffset(Entry, LOD->NumPoseBytes);

			if (!bIsOverEntry)
			{
				const TCHAR* EntryState = Entry.IsAllocated() ? TEXT("allocated") : TEXT("not allocated");
				OutErrors.Add(FString::Printf(TEXT("Primitive %d slot %d: BLAS over entry %u (pose %u), entry %s at %u"), Primitive.PrimitiveIndex, SlotIndex, Slot.EntryOffset, Slot.VertexOffset, EntryState, Entry.Block.Offset));
			}

			const bool bIsBuiltInsideEntry = Slot.LastBuildVertexOffset >= Entry.Block.Offset
				&& Slot.LastBuildVertexOffset < Entry.Block.Offset + Entry.Block.Size;

			const bool bIsBuiltByCache = !Primitive.bHasWPO;
			if (bIsBuiltByCache && Slot.State == EBLASState::Built && !bIsBuiltInsideEntry)
			{
				OutErrors.Add(FString::Printf(TEXT("Primitive %d slot %d: BLAS built over %u, outside entry %u (%u bytes)"), Primitive.PrimitiveIndex, SlotIndex, Slot.LastBuildVertexOffset, Entry.Block.Offset, Entry.Block.Size));
			}
		}
	}
#endif

	void FGeometryUpdates::UpdateReferencePose(FRHICommandListBase& RHICmdList, FPrimitive& Primitive)
	{
		FRayTracingState& RayTracing = Primitive.RayTracing;
		bool bHoldsReferencePose = RayTracing.ReferencePoseHandle != INDEX_NONE;

		if (!NeedsReferencePose(Primitive))
		{
			if (!bHoldsReferencePose)
			{
				return;
			}

			++RayTracing.NumPlansSinceReferencePoseUsed;
			if (RayTracing.NumPlansSinceReferencePoseUsed >= NumReferencePoseReleasePlans)
			{
				ReleaseReferencePose(Primitive);
			}

			return;
		}

		RayTracing.NumPlansSinceReferencePoseUsed = 0;

		// A held geometry can be evicted, or over old buffers after a hand-off across a render data re-initialization; reacquiring recreates it.
		if (bHoldsReferencePose)
		{
			const FReferencePose& HeldReferencePose = ReferencePoses[RayTracing.ReferencePoseHandle];
			const FSkeletalMeshLODRenderData& LODData = Primitive.RenderData->LODRenderData[Primitive.MaxLOD];
			if (!IsReferencePoseCurrent(*HeldReferencePose.Geometry, LODData))
			{
				ReleaseReferencePose(Primitive);
				bHoldsReferencePose = false;
			}
		}

		if (!bHoldsReferencePose)
		{
			const bool bAcquired = AcquireReferencePose(RHICmdList, Primitive);
			if (!bAcquired)
			{
				return;
			}
		}

		FReferencePose& ReferencePose = ReferencePoses[RayTracing.ReferencePoseHandle];
		if (ReferencePose.State == EBLASState::Unbuilt)
		{
			ReferencePose.State = EBLASState::Pending;
			ReferencePoseBuilds.Add(RayTracing.ReferencePoseHandle);
		}
	}

	bool FGeometryUpdates::AcquireReferencePose(FRHICommandListBase& RHICmdList, FPrimitive& Primitive)
	{
		if (Primitive.RayTracing.bHasReferencePoseFailure)
		{
			return false;
		}

		const int32 LODIndex = Primitive.MaxLOD;
		const FSkeletalMeshLODRenderData& LODData = Primitive.RenderData->LODRenderData[LODIndex];
		const FRawStaticIndexBuffer16or32Interface* IndexBuffer = LODData.MultiSizeIndexContainer.GetIndexBuffer();
		FRHIBuffer* PositionBuffer = LODData.StaticVertexBuffers.PositionVertexBuffer.VertexBufferRHI;

		if (!IndexBuffer || !IndexBuffer->IndexBufferRHI || !PositionBuffer)
		{
			return false;
		}

		const FReferencePoseKey Key(Primitive.RenderData, LODIndex);
		const int32* ExistingHandle = ReferencePoseHandles.Find(Key);

		const bool bIsExistingCurrent = ExistingHandle && IsReferencePoseCurrent(*ReferencePoses[*ExistingHandle].Geometry, LODData);

		TUniquePtr<FSkinnedRayTracingGeometry> NewGeometry;
		if (!bIsExistingCurrent)
		{
			NewGeometry = CreateReferencePoseGeometry(RHICmdList, *Primitive.RenderData, LODIndex, *IndexBuffer);
			if (!NewGeometry)
			{
				// Other holders keep tracing the previous geometry (its initializer keeps the old buffers alive).
				Primitive.RayTracing.bHasReferencePoseFailure = true;
				return false;
			}

			NumGeometryBytes += NewGeometry->GetSizeInfo().ResultSize;
		}

		const int32 Handle = ExistingHandle ? *ExistingHandle : ReferencePoses.Emplace(FReferencePose{ .Key = Key });
		FReferencePose& ReferencePose = ReferencePoses[Handle];
		if (NewGeometry)
		{
			if (ReferencePose.Geometry)
			{
				ReleasedGeometries.Add(MoveTemp(ReferencePose.Geometry));
			}

			ReferencePose.Geometry = MoveTemp(NewGeometry);

			if (ReferencePose.State == EBLASState::Built)
			{
				ReferencePose.State = EBLASState::Unbuilt;
			}
		}

		if (!ExistingHandle)
		{
			ReferencePoseHandles.Add(Key, Handle);
		}

		++ReferencePose.NumUsers;
		Primitive.RayTracing.ReferencePoseHandle = Handle;
		return true;
	}

	void FGeometryUpdates::ReleaseReferencePose(FPrimitive& Primitive)
	{
		FRayTracingState& RayTracing = Primitive.RayTracing;
		if (RayTracing.ReferencePoseHandle == INDEX_NONE)
		{
			return;
		}

		FReferencePose& ReferencePose = ReferencePoses[RayTracing.ReferencePoseHandle];
		--ReferencePose.NumUsers;

		if (ReferencePose.NumUsers == 0)
		{
			if (ReferencePose.State == EBLASState::Pending)
			{
				ReferencePoseBuilds.RemoveSingleSwap(RayTracing.ReferencePoseHandle);
			}

			ReleasedGeometries.Add(MoveTemp(ReferencePose.Geometry));
			ReferencePoseHandles.Remove(ReferencePose.Key);
			ReferencePoses.RemoveAt(RayTracing.ReferencePoseHandle);
		}

		RayTracing.ReferencePoseHandle = INDEX_NONE;
	}

	const FRayTracingGeometry* FGeometryUpdates::GetReferencePoseGeometry(const FPrimitive& Primitive) const
	{
		const int32 Handle = Primitive.RayTracing.ReferencePoseHandle;
		if (Handle == INDEX_NONE)
		{
			return nullptr;
		}

		const FReferencePose& ReferencePose = ReferencePoses[Handle];
		return (ReferencePose.State != EBLASState::Unbuilt) ? ReferencePose.Geometry.Get() : nullptr;
	}

#if !UE_BUILD_SHIPPING
	void FGeometryUpdates::AuditReferencePoses(const FPrimitives& Primitives, TArray<FString>& OutErrors) const
	{
		TArray<int32> NumHolders;
		NumHolders.SetNumZeroed(ReferencePoses.GetMaxIndex());

		for (const TUniquePtr<FPrimitive>& Primitive : Primitives)
		{
			const FRayTracingState& RayTracing = Primitive->RayTracing;
			if (RayTracing.ReferencePoseHandle == INDEX_NONE)
			{
				continue;
			}

			if (!ReferencePoses.IsValidIndex(RayTracing.ReferencePoseHandle))
			{
				OutErrors.Add(FString::Printf(TEXT("Primitive %d: reference pose %d released"), Primitive->PrimitiveIndex, RayTracing.ReferencePoseHandle));
				continue;
			}

			++NumHolders[RayTracing.ReferencePoseHandle];

			const FRayTracingGeometry* PublishedReferencePose = GetReferencePoseGeometry(*Primitive);
			if (NeedsReferencePose(*Primitive) && !PublishedReferencePose)
			{
				OutErrors.Add(FString::Printf(TEXT("Primitive %d: static pose instances without a built or pending reference pose"), Primitive->PrimitiveIndex));
			}

			const FReferencePose& ReferencePose = ReferencePoses[RayTracing.ReferencePoseHandle];
			const bool bHasLostBuild = PublishedReferencePose && (PublishedReferencePose->IsEvicted() || IsRestoredWithoutBuild(*PublishedReferencePose, ReferencePose.State));
			if (bHasLostBuild)
			{
				OutErrors.Add(FString::Printf(TEXT("Primitive %d: reference pose %d published without a built BLAS"), Primitive->PrimitiveIndex, RayTracing.ReferencePoseHandle));
			}
		}

		int32 NumPending = 0;
		for (TSparseArray<FReferencePose>::TConstIterator It(ReferencePoses); It; ++It)
		{
			if (It->NumUsers != NumHolders[It.GetIndex()])
			{
				OutErrors.Add(FString::Printf(TEXT("Reference pose %d: %d users, %d primitives hold it"), It.GetIndex(), It->NumUsers, NumHolders[It.GetIndex()]));
			}

			NumPending += (It->State == EBLASState::Pending) ? 1 : 0;
		}

		for (const int32 Handle : ReferencePoseBuilds)
		{
			if (!ReferencePoses.IsValidIndex(Handle) || ReferencePoses[Handle].State != EBLASState::Pending)
			{
				OutErrors.Add(FString::Printf(TEXT("Reference pose %d: queued for build but not pending"), Handle));
			}
		}

		if (NumPending != ReferencePoseBuilds.Num())
		{
			OutErrors.Add(FString::Printf(TEXT("Reference poses: %d pending, %d queued for build"), NumPending, ReferencePoseBuilds.Num()));
		}
	}
#endif

	FGeometryUpdates::FGeometryUpdates(TSharedRef<FStorage> InStorage)
		: Storage(MoveTemp(InStorage))
	{
	}

	void FGeometryUpdates::SetGatheredPrimitives(TConstArrayView<SceneData::FPrimitiveId> ScenePrimitiveIds)
	{
		const bool bIsGathered = false;
		GatheredPrimitives.Reset();

		for (SceneData::FPrimitiveId ScenePrimitiveId : ScenePrimitiveIds)
		{
			GatheredPrimitives.PadToNum(ScenePrimitiveId.Index + 1, bIsGathered);
			GatheredPrimitives[ScenePrimitiveId.Index] = true;
		}
	}

	void FGeometryUpdates::GetRequests(TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::GetRequests);

		// A slot shared across the scene has no view distance. Builds and refits read the segments of the geometry's initializer.
		FRHIBuffer* StorageBuffer = Storage->GetBuffer();
		const bool bIsStorageReplaced = bHasReplacedStorageBuffer;
		bHasReplacedStorageBuffer = false;

		const auto AddRequest = [](const FRayTracingSlot& Slot, TArray<FRayTracingExternalUpdateRequest>& OutRequests) -> FRayTracingExternalUpdateRequest&
		{
			FRayTracingExternalUpdateRequest& Request = OutRequests.AddDefaulted_GetRef();
			Request.Geometry = Slot.Geometry.Get();
			Request.VertexBufferOffset = Slot.VertexOffset;
			Request.Priority = 0.5f;
			return Request;
		};

		OutBuilds.Reserve(OutBuilds.Num() + InitialBuilds.Num() + ReferencePoseBuilds.Num());
		OutRefits.Reserve(OutRefits.Num() + RefitSlots.Num() + (bIsStorageReplaced ? HeldSlots.Num() : 0));

		// The frame's initial builds go to the first render that ray traces (AddDispatchPasses hands them over). A scene update since the
		// plan can release their geometries.
		for (const FSlotRef& Ref : InitialBuilds)
		{
			const FRayTracingSlot* Slot = FindSlot(Ref);
			if (Slot && Slot->Geometry && Slot->State == EBLASState::Pending)
			{
				AddRequest(*Slot, OutBuilds);
			}
		}

		for (const int32 Handle : ReferencePoseBuilds)
		{
			FRayTracingExternalUpdateRequest& Request = OutBuilds.AddDefaulted_GetRef();
			Request.Geometry = ReferencePoses[Handle].Geometry.Get();
			Request.Priority = 0.5f;
		}

		const auto MoveToStorageBuffer = [StorageBuffer](const FRayTracingSlot& Slot)
		{
			FRayTracingGeometryInitializer Initializer = Slot.Geometry->GetInitializer();

			for (FRayTracingGeometrySegment& Segment : Initializer.Segments)
			{
				Segment.VertexBuffer = StorageBuffer;
			}

			Slot.Geometry->SetInitializer(MoveTemp(Initializer));
		};

		// Refits: the plan's marked slots of gathered primitives, or of all primitives over a replaced buffer, while still built and marked
		// (an update clears the mark, so later renders of the frame skip them). Primitives handed off since the plan have no handle.
		int32 NumRefitRequests = 0;

		for (const FRefitSlot& RefitSlot : RefitSlots)
		{
			const bool bIsGathered = GatheredPrimitives.IsValidIndex(RefitSlot.PrimitiveIndex) && GatheredPrimitives[RefitSlot.PrimitiveIndex];
			if (!bIsGathered && !bIsStorageReplaced)
			{
				continue;
			}

			const FSlotRef& Ref = RefitSlot.Ref;
			const FRayTracingSlot* Slot = (Ref.Primitive->Handle != INDEX_NONE) ? FindSlot(Ref) : nullptr;

			if (!Slot || !Slot->Geometry || Slot->State != EBLASState::Built || !Slot->Geometry->GetRequiresUpdate())
			{
				continue;
			}

			if (bIsStorageReplaced)
			{
				MoveToStorageBuffer(*Slot);
			}

			AddRequest(*Slot, OutRefits).bIgnoresBudget = bIsStorageReplaced;
			++NumRefitRequests;
		}

		// Held geometries keep reading the old buffer (hit shaders included) until a refit adopts the new one; the copy kept their poses.
		if (bIsStorageReplaced)
		{
			for (const FSlotRef& Ref : HeldSlots)
			{
				const FRayTracingSlot* Slot = (Ref.Primitive->Handle != INDEX_NONE) ? FindSlot(Ref) : nullptr;

				if (!Slot || !Slot->Geometry || Slot->State != EBLASState::Built)
				{
					continue;
				}

				const bool bRequiresUpdate = true;
				Slot->Geometry->SetRequiresUpdate(bRequiresUpdate);
				MoveToStorageBuffer(*Slot);

				AddRequest(*Slot, OutRefits).bIgnoresBudget = true;
				++NumRefitRequests;
			}
		}

		INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_RefitCandidates, NumRefitRequests);
		CSV_CUSTOM_STAT(SkinningCache, RefitCandidates, NumRefitRequests, ECsvCustomStatOp::Accumulate);
	}

	void FGeometryUpdates::AddDispatchPasses(
		FRDGBuilder& GraphBuilder,
		ERDGPassFlags ComputePassFlags,
		const TRDGUniformBufferRef<FSceneUniformParameters>& SceneUniformBuffer,
		TConstArrayView<FRayTracingExternalUpdateRequest> Builds,
		TConstArrayView<FRayTracingExternalUpdateRequest> GrantedRefits,
		TArray<FRDGBufferRef, SceneRenderingAllocator>& OutBuildInputs)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::AddDispatchPasses);

		// The frame's skin pass wrote the entries (the first scene update's graph); the builds read the storage.
		FRDGBufferRef StorageBuffer = (!Builds.IsEmpty() || !GrantedRefits.IsEmpty()) ? Storage->Register(GraphBuilder) : nullptr;
		if (StorageBuffer)
		{
			OutBuildInputs.Add(StorageBuffer);
		}

		for (const FRayTracingExternalUpdateRequest& Request : GrantedRefits)
		{
			const bool bRequiresUpdate = false;
			Request.Geometry->SetRequiresUpdate(bRequiresUpdate);
		}

		// Built from this frame (every requested initial build is built).
		for (const FSlotRef& Ref : InitialBuilds)
		{
			FRayTracingSlot* Slot = FindSlot(Ref);
			if (!Slot || !Slot->Geometry || Slot->State != EBLASState::Pending)
			{
				continue;
			}

			Slot->State = EBLASState::Built;
			Slot->LastBuildVertexOffset = Slot->VertexOffset;
			Slot->bIsBuildRequired = false;
		}

		InitialBuilds.Reset();

		for (const int32 Handle : ReferencePoseBuilds)
		{
			ReferencePoses[Handle].State = EBLASState::Built;
		}

		ReferencePoseBuilds.Reset();

		INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_RefitsGranted, GrantedRefits.Num());
		CSV_CUSTOM_STAT(SkinningCache, RefitsGranted, GrantedRefits.Num(), ECsvCustomStatOp::Accumulate);
	}

#if !UE_BUILD_SHIPPING
	void FGeometryUpdates::AuditWorldPositionOffsetSlots(const FPrimitives& Primitives, const FVertexStreamBinder* Binder, TArray<FString>& OutErrors) const
	{
		const auto AuditRef = [&OutErrors](const FSlotRef& Ref, const TCHAR* ListName)
		{
			if (Ref.Primitive->bHasWPO)
			{
				OutErrors.Add(FString::Printf(TEXT("Primitive %d slot %u: world position offset slot in %s"), Ref.Primitive->PrimitiveIndex, Ref.Slot, ListName));
			}
		};

		for (const FSlotRef& Ref : InitialBuilds)
		{
			AuditRef(Ref, TEXT("initial builds"));
		}

		for (const FRefitSlot& RefitSlot : RefitSlots)
		{
			AuditRef(RefitSlot.Ref, TEXT("refit slots"));
		}

		for (const FSlotRef& Ref : HeldSlots)
		{
			AuditRef(Ref, TEXT("held slots"));
		}

		for (const TUniquePtr<FPrimitive>& Primitive : Primitives)
		{
			if (!Primitive->bHasWPO)
			{
				continue;
			}

			const TArray<FRayTracingSlot>& Slots = Primitive->RayTracing.Slots;
			for (int32 SlotIndex = 0; SlotIndex < Slots.Num(); ++SlotIndex)
			{
				const FRayTracingSlot& Slot = Slots[SlotIndex];
				if (!Slot.Geometry)
				{
					continue;
				}

				const int32 LODHandle = Primitive->LODHandles.IsValidIndex(Slot.LODIndex) ? Primitive->LODHandles[Slot.LODIndex] : INDEX_NONE;
				const bool bHasVertexStreams = Binder && Binder->HasLOD(LODHandle);
				if (!bHasVertexStreams)
				{
					OutErrors.Add(FString::Printf(TEXT("Primitive %d slot %d: world position offset slot at LOD %d without vertex streams"), Primitive->PrimitiveIndex, SlotIndex, int32(Slot.LODIndex)));
				}

				if (!Slot.EvaluatedVertexBuffer)
				{
					OutErrors.Add(FString::Printf(TEXT("Primitive %d slot %d: world position offset slot without an evaluated vertex buffer"), Primitive->PrimitiveIndex, SlotIndex));
				}
			}
		}
	}
#endif
}

#endif // RHI_RAYTRACING
