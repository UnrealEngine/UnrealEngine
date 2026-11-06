// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCacheRayTracing.h"

#if RHI_RAYTRACING

#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCachePlanDemand.h"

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

static int32 GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame = 250000;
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
		int32 LODIndex,
		uint32 Slot)
	{
		FRayTracingGeometryInitializer Initializer = Template;
		for (FRayTracingGeometrySegment& Segment : Initializer.Segments)
		{
			Segment.VertexBuffer = VertexBuffer;
			Segment.VertexBufferOffset = VertexBufferOffset;
		}

		static const FName DebugName(TEXT("SkinningCache"));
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
}

namespace UE::SkinningCache::RayTracing
{
	/** A primitive stays relevant to ray tracing for this many plans after it was last near a ray traced view. */
	constexpr uint32 NumRelevancePlans = 60;

	static int32 GetRayTracingSkeletalMeshLODBias()
	{
		static const TConsoleVariableData<int32>* CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.RayTracing.Geometry.SkeletalMeshes.LODBias"));
		return CVar ? CVar->GetValueOnAnyThread() : 0;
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
		Initializer.IndexBuffer = IndexBuffer->IndexBufferRHI;
		Initializer.IndexBufferStride = LODData.MultiSizeIndexContainer.GetDataTypeSize();
		Initializer.GeometryType = RTGT_Triangles;
		Initializer.bFastBuild = true;
		Initializer.bAllowUpdate = true;
		Initializer.bAllowCompaction = false;
		Initializer.OwnerName = RenderData.OwnerName;

		// Hit shaders read the pose's tangents after its positions through the segment's vertex buffer view, which spans MaxVertices vertices:
		// the view covers the whole pose, and the vertices past the mesh's (tangent bytes) are never indexed.
		const uint32 NumPoseViewVertices = Layout::GetNumPoseViewVertices(LOD.NumPoseBytes);

		for (const FSkelMeshRenderSection& Section : LODData.RenderSections)
		{
			FRayTracingGeometrySegment& Segment = Initializer.Segments.AddDefaulted_GetRef();
			Segment.VertexBufferElementType = VET_Float3;
			Segment.VertexBufferStride = SKINNING_CACHE_NUM_POSITION_BYTES;
			Segment.MaxVertices = NumPoseViewVertices;
			Segment.FirstPrimitive = Section.BaseIndex / 3;
			Segment.NumPrimitives = Section.NumTriangles;
			Segment.bEnabled = !Section.bDisabled && Section.bVisibleInRayTracing;

			Initializer.TotalPrimitiveCount += Section.NumTriangles;
		}

		if (Initializer.TotalPrimitiveCount == 0)
		{
			return;
		}

		Setup->NumTrianglesPerSlot = Initializer.TotalPrimitiveCount;

		// The size query needs vertex buffers; the source positions have the same count and format as the skinned ones.
		FRayTracingGeometryInitializer SizeInitializer = Initializer;
		for (FRayTracingGeometrySegment& Segment : SizeInitializer.Segments)
		{
			Segment.VertexBuffer = LODData.StaticVertexBuffers.PositionVertexBuffer.VertexBufferRHI;
			Segment.VertexBufferStride = sizeof(FVector3f);
			Segment.MaxVertices = LODData.GetNumVertices();
		}

		Setup->NumBLASBytesPerSlot = RHICalcRayTracingGeometrySize(SizeInitializer).ResultSize;

		FLocalVertexFactoryUniformShaderParameters UniformParameters;
		GetLocalVFUniformShaderParameters(UniformParameters, &LocalVertexFactory, 0, nullptr, 0, 0);
		UniformParameters.Flags |= UE::HLSL::PackSkinningCacheVertexFactoryFlags(LOD.NumPoseBytes, bHasHighPrecisionTangents);

		Setup->UniformBuffer = TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters>::CreateUniformBufferImmediate(UniformParameters, UniformBuffer_MultiFrame);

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
			if (Slot.Geometry && !bHasReplacedStorageBuffer)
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

			const FPrimitiveLOD* LOD = FindLOD(*Ref.Primitive, LODs, Slot.LODIndex);
			Slot.Geometry = CreateSkinnedRayTracingGeometry(RHICmdList, LOD->RayTracing->GeometryTemplate, StorageBuffer, Slot.VertexOffset, Slot.LODIndex, Ref.Slot);

			if (!Slot.Geometry)
			{
				bCreatedAll = false;
				continue;
			}

			NumBLASBytes += Slot.Geometry->GetSizeInfo().ResultSize;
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
	}

	void FGeometryUpdates::Reclaim()
	{
		// Renders no longer read the released geometries.
		for (const TUniquePtr<FSkinnedRayTracingGeometry>& Geometry : ReleasedGeometries)
		{
			NumBLASBytes -= Geometry->GetSizeInfo().ResultSize;
		}

		ReleasedGeometries.Reset();

		CancelRequests();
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

	void AdmitSlots(
		FPrimitives& Primitives,
		FLODs& LODs,
		TConstArrayView<FLODRange> SelectableLODs,
		FQueryActiveSlots QueryActiveSlots,
		FPlanDemand& Demand,
		FRayTracingStats& Stats)
	{
		// Each slot's cost per LOD is its BLAS plus a current-pose entry unless the slot's raster entry at that LOD serves it.
		struct FLODCost
		{
			const TBitArray<SceneRenderingBitArrayAllocator>* RasterSlots = nullptr;
			uint64 NumBLASBytes = 0;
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

			if (!Primitive.IsSkinnedForRayTracing() || Primitive.RayTracing.NumPlansSinceRelevant > NumRelevancePlans)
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
					, .NumBLASBytes = LOD.RayTracing->NumBLASBytesPerSlot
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
				const int32 FirstCost = CandidateCosts.Num();
				check(FirstCost + NumLODs <= CandidateCosts.Max());
				CandidateCosts.AddZeroed(NumLODs);
				const TArrayView<uint64> CostByLOD = MakeArrayView(CandidateCosts).Slice(FirstCost, NumLODs);

				for (const FLODCost& LODCost : LODCosts)
				{
					const bool bIsRasterSlot = LODCost.RasterSlots && (*LODCost.RasterSlots)[Slot];
					CostByLOD[LODCost.LODIndex] = LODCost.NumBLASBytes + (bIsRasterSlot ? 0 : LODCost.NumEntryBytes);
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
			const EBLASAction Action = SelectBLASAction(Slot, AdmittedLOD, Entry);

			if (Action == EBLASAction::Release || Action == EBLASAction::Recreate)
			{
				ReleaseSlot(Slot);
			}

			// Slots without an allocated entry aren't ray traced from the cache.
			if (!Entry || !Entry->IsAllocated())
			{
				continue;
			}

			// Geometries are created over the storage buffer once the plan commits it.
			if (Action == EBLASAction::Create || Action == EBLASAction::Recreate)
			{
				Slot.LODIndex = int8(AdmittedLOD);
			}

			if (Action == EBLASAction::Create || Action == EBLASAction::Recreate || Action == EBLASAction::Rebuild)
			{
				Slot.EntryOffset = Entry->Block.Offset;
				Slot.State = EBLASState::Unbuilt;
			}

			// Built BLASes refit at the entry's new pose, unless a topology/deformation change requires a rebuild.
			Slot.VertexOffset = Layout::GetCurrentPoseOffset(*Entry, LOD->NumPoseBytes);

			const FLODDemand* LODDemand = Demand.FindLOD(LOD->Handle);
			if (Slot.State == EBLASState::Built && LODDemand && LODDemand->bRequiresBLASRebuild)
			{
				Slot.State = EBLASState::Unbuilt;
			}

			if (Slot.State == EBLASState::Built)
			{
				const bool bRequiresUpdate = true;
				Slot.Geometry->SetRequiresUpdate(bRequiresUpdate);
				RefitSlots.Add({ .Primitive = &Primitive, .Slot = SlotIndex });
				continue;
			}

			const FSlotRef Ref = { .Primitive = &Primitive, .Slot = SlotIndex };

			OutBuildCandidates.Add(
			{
				  .Ref = Ref
				, .Priority = SlotDemand.Priorities[SlotIndex]
				, .NumTriangles = Setup->NumTrianglesPerSlot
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
			RayTracedSlot.VertexFactoryUniformBuffer = FindLOD(Primitive, LODs, Slot.LODIndex)->RayTracing->UniformBuffer.GetReference();
			RayTracedSlot.LODIndex = Slot.LODIndex;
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

			if (Slot.State == EBLASState::Built && !bIsBuiltInsideEntry)
			{
				OutErrors.Add(FString::Printf(TEXT("Primitive %d slot %d: BLAS built over %u, outside entry %u (%u bytes)"), Primitive.PrimitiveIndex, SlotIndex, Slot.LastBuildVertexOffset, Entry.Block.Offset, Entry.Block.Size));
			}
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

		OutBuilds.Reserve(OutBuilds.Num() + InitialBuilds.Num());
		OutRefits.Reserve(OutRefits.Num() + RefitSlots.Num());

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

		// Refits: the plan's marked slots of gathered primitives, or of all primitives over a replaced buffer, while still built and marked
		// (an update clears the mark, so later renders of the frame skip them). Primitives handed off since the plan have no handle.
		int32 NumRefitRequests = 0;

		for (const FSlotRef& Ref : RefitSlots)
		{
			const FPrimitive& Primitive = *Ref.Primitive;
			const FRayTracingSlot* Slot = (Primitive.Handle != INDEX_NONE) ? FindSlot(Ref) : nullptr;

			if (!Slot || !Slot->Geometry || Slot->State != EBLASState::Built || !Slot->Geometry->GetRequiresUpdate())
			{
				continue;
			}

			const bool bIsGathered = GatheredPrimitives.IsValidIndex(Primitive.PrimitiveIndex) && GatheredPrimitives[Primitive.PrimitiveIndex];
			if (!bIsGathered && !bIsStorageReplaced)
			{
				continue;
			}

			if (bIsStorageReplaced)
			{
				FRayTracingGeometryInitializer Initializer = Slot->Geometry->GetInitializer();

				for (FRayTracingGeometrySegment& Segment : Initializer.Segments)
				{
					Segment.VertexBuffer = StorageBuffer;
				}

				Slot->Geometry->SetInitializer(MoveTemp(Initializer));
			}

			AddRequest(*Slot, OutRefits).bIgnoresBudget = bIsStorageReplaced;
			++NumRefitRequests;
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
		if (!Builds.IsEmpty() || !GrantedRefits.IsEmpty())
		{
			OutBuildInputs.Add(Storage->Register(GraphBuilder));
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
		}

		InitialBuilds.Reset();

		INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_RefitsGranted, GrantedRefits.Num());
		CSV_CUSTOM_STAT(SkinningCache, RefitsGranted, GrantedRefits.Num(), ECsvCustomStatOp::Accumulate);
	}
}

#endif // RHI_RAYTRACING
