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
DECLARE_DWORD_COUNTER_STAT(TEXT("Ray Tracing: Refits Skipped"), STAT_SkinningCacheRayTracing_RefitsSkipped, STATGROUP_SkinningCache);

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

namespace UE::SkinningCache::RayTracing
{
	/** A primitive stays relevant to ray tracing for this many plans after it was last near a ray traced view. */
	constexpr uint32 NumRelevancePlans = 60;

	static int32 GetRayTracingSkeletalMeshLODBias()
	{
		static const TConsoleVariableData<int32>* CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.RayTracing.Geometry.SkeletalMeshes.LODBias"));
		return CVar ? CVar->GetValueOnAnyThread() : 0;
	}

	static ERayTracingSetup SetupRayTracing(FPrimitiveLOD& LOD, const FSkeletalMeshObject& MeshObject, bool bHasHighPrecisionTangents)
	{
		const int32 LODIndex = LOD.LODIndex;
		const FSkeletalMeshRenderData& RenderData = MeshObject.GetSkeletalMeshRenderData();
		const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
		const FVertexFactory* VertexFactory = MeshObject.GetStaticSkinVertexFactory(LODIndex, 0, ESkinVertexFactoryMode::RayTracing);
		const FRawStaticIndexBuffer16or32Interface* IndexBuffer = LODData.MultiSizeIndexContainer.GetIndexBuffer();

		if (!VertexFactory || VertexFactory->GetType() != &FLocalVertexFactory::StaticType || !IndexBuffer)
		{
			return ERayTracingSetup::Unsupported;
		}

		const FLocalVertexFactory& LocalVertexFactory = *static_cast<const FLocalVertexFactory*>(VertexFactory);
		if (!LocalVertexFactory.IsInitialized() || !IndexBuffer->IndexBufferRHI)
		{
			return ERayTracingSetup::Pending;
		}

		FRayTracingGeometryInitializer& Initializer = LOD.RayTracingGeometryTemplate;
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
			return ERayTracingSetup::Unsupported;
		}

		LOD.NumTrianglesPerSlot = Initializer.TotalPrimitiveCount;

		// The size query needs vertex buffers; the source positions have the same count and format as the skinned ones.
		FRayTracingGeometryInitializer SizeInitializer = Initializer;
		for (FRayTracingGeometrySegment& Segment : SizeInitializer.Segments)
		{
			Segment.VertexBuffer = LODData.StaticVertexBuffers.PositionVertexBuffer.VertexBufferRHI;
			Segment.VertexBufferStride = sizeof(FVector3f);
			Segment.MaxVertices = LODData.GetNumVertices();
		}

		LOD.NumBLASBytesPerSlot = RHICalcRayTracingGeometrySize(SizeInitializer).ResultSize;

		FLocalVertexFactoryUniformShaderParameters UniformParameters;
		GetLocalVFUniformShaderParameters(UniformParameters, &LocalVertexFactory, 0, nullptr, 0, 0);
		UniformParameters.Flags |= UE::HLSL::PackSkinningCacheVertexFactoryFlags(LOD.NumPoseBytes, bHasHighPrecisionTangents);

		LOD.RayTracingUniformBuffer = TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters>::CreateUniformBufferImmediate(UniformParameters, UniformBuffer_MultiFrame);

		return ERayTracingSetup::Ready;
	}

	void FGeometryUpdates::ReleaseGeometry(FLODRayTracingState& RayTracing, uint32 Slot)
	{
		FRayTracingSlotGeometry& SlotGeometry = RayTracing.Slots[Slot];

		if (SlotGeometry.GeometryHandle != INDEX_NONE)
		{
			DeferredGeometryReleases.Add({ &RayTracing.Geometries, SlotGeometry.GeometryHandle });
		}

		SlotGeometry = FRayTracingSlotGeometry();
	}

	static FRayTracingSlotGeometry* FindSlotGeometry(FLODs& LODs, const FSlotRef& Ref)
	{
		FLODRayTracingState* RayTracing = LODs.IsValidIndex(Ref.LODHandle) ? LODs[Ref.LODHandle]->RayTracing.Get() : nullptr;
		if (!RayTracing || !RayTracing->Slots.IsValidIndex(int32(Ref.Slot)))
		{
			return nullptr;
		}

		return &RayTracing->Slots[Ref.Slot];
	}

	void SetActiveSlots(FPrimitive& Primitive, const TBitArray<SceneRenderingBitArrayAllocator>& Requested)
	{
		TBitArray<>& ActiveSlots = Primitive.RayTracing.ActiveSlots;
		const int32 NumCopiedSlots = FMath::Min(Requested.Num(), ActiveSlots.Num());

		const bool bIsActive = false;
		ActiveSlots.SetRange(0, ActiveSlots.Num(), bIsActive);
		ActiveSlots.SetRangeFromRange(0, NumCopiedSlots, Requested.GetData());
	}

	void ResizePrimitive(FPrimitive& Primitive, uint32 NumSlots)
	{
		// Primitives that do not report active slots ray trace every slot.
		Primitive.RayTracing.ActiveSlots.SetNum(int32(NumSlots), !Primitive.bHasActiveSlotProvider);
		Primitive.RayTracing.RayTracedSlots.SetNum(NumSlots);

		TArray<int8>& AdmittedLODs = Primitive.RayTracing.AdmittedLODs;
		const int32 NumKeptSlots = FMath::Min(AdmittedLODs.Num(), int32(NumSlots));
		AdmittedLODs.SetNumUninitialized(int32(NumSlots));

		for (int8& AdmittedLOD : MakeArrayView(AdmittedLODs).RightChop(NumKeptSlots))
		{
			AdmittedLOD = INDEX_NONE;
		}
	}

	void FGeometryUpdates::ResizeLOD(FPrimitiveLOD& LOD, uint32 NumSlots)
	{
		FLODRayTracingState* RayTracing = LOD.RayTracing.Get();
		if (!RayTracing)
		{
			return;
		}

		for (uint32 Slot = NumSlots; Slot < uint32(RayTracing->Slots.Num()); ++Slot)
		{
			ReleaseGeometry(*RayTracing, Slot);
		}

		RayTracing->Slots.SetNum(NumSlots);
	}

	void FGeometryUpdates::ReleaseGeometries(FLODRayTracingState& RayTracing)
	{
		for (uint32 Slot = 0; Slot < uint32(RayTracing.Slots.Num()); ++Slot)
		{
			ReleaseGeometry(RayTracing, Slot);
		}
	}

	void FGeometryUpdates::CancelInitialBuilds(FLODs& LODs)
	{
		for (const FSlotRef& Ref : InitialBuilds)
		{
			FRayTracingSlotGeometry* SlotGeometry = FindSlotGeometry(LODs, Ref);
			if (SlotGeometry && SlotGeometry->State == EBLASState::Pending)
			{
				SlotGeometry->State = EBLASState::Unbuilt;
			}
		}

		InitialBuilds.Reset();
	}

	void FGeometryUpdates::Reclaim(FLODs& LODs)
	{
		// Return freed ray tracing geometries.
		for (const TPair<FRayTracingGeometryPool*, int32>& Released : DeferredGeometryReleases)
		{
			Released.Key->Release(Released.Value);
		}

		DeferredGeometryReleases.Reset();

		// Initial builds scheduled by the last render have run: their BLASes are built.
		for (const FSlotRef& Ref : ScheduledBuilds)
		{
			FRayTracingSlotGeometry* SlotGeometry = FindSlotGeometry(LODs, Ref);
			if (!SlotGeometry || SlotGeometry->State != EBLASState::Pending)
			{
				continue;
			}

			SlotGeometry->State = EBLASState::Built;
		}

		ScheduledBuilds.Reset();
		RefitSlots.Reset();

		CancelInitialBuilds(LODs);
	}

	void SetupLODs(const FPrimitive& Primitive, FPrimitiveLODs PrimitiveLODs, const FLODSources& LODSources, int32 MinResidentLOD)
	{
		for (FPrimitiveLOD& LOD : PrimitiveLODs)
		{
			if (LOD.RayTracingSetup == ERayTracingSetup::Pending && LOD.LODIndex >= MinResidentLOD)
			{
				LOD.RayTracingSetup = SetupRayTracing(LOD, *Primitive.MeshObject, LODSources[LOD.SourceHandle].bHasHighPrecisionTangents);
			}

			if (LOD.RayTracingSetup != ERayTracingSetup::Ready || LOD.RayTracing)
			{
				continue;
			}

			LOD.RayTracing = MakeUnique<FLODRayTracingState>();
			LOD.RayTracing->Slots.SetNum(Primitive.NumSlots);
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

	void AdmitSlots(FPrimitives& Primitives, FLODs& LODs, TConstArrayView<FLODRange> SelectableLODs, FPlanDemand& Demand, FRayTracingStats& Stats)
	{
		// Each slot's cost per LOD is its BLAS plus a current-pose entry unless the slot's raster entry at that LOD serves it.
		const uint64 RayTracingBudgetBytes = Budget::GetBudgetBytes(GSkinningCacheRayTracingBudgetMB);
		const int32 RayTracingLODBias = GetRayTracingSkeletalMeshLODBias();

		TArray<Budget::FRayTracingSlotCandidate, SceneRenderingAllocator> Candidates;
		TArray<uint32, SceneRenderingAllocator> CandidateSlotIndices;
		Candidates.Reserve(Demand.GetNumRayTracingSlots());
		CandidateSlotIndices.Reserve(Demand.GetNumRayTracingSlots());

		// Reserved for every slot: candidates keep views into it.
		TArray<uint64, SceneRenderingAllocator> CandidateCosts;
		CandidateCosts.Reserve(Demand.GetMaxRayTracingCosts());

		for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			FPrimitive& Primitive = *PrimitivePtr;

			if (!Primitive.IsSkinnedForRayTracing() || Primitive.RayTracing.NumPlansSinceRelevant > NumRelevancePlans)
			{
				continue;
			}

			const FRayTracingSlotDemand RayTracingSlotDemand = Demand.GetRayTracingSlots(Primitive);
			const uint32 FirstRayTracingSlot = Demand.GetPrimitive(Primitive.Handle).FirstRayTracingSlot;
			const int32 NumLODs = Primitive.MaxLOD + 1;
			const FLODRange PrimitiveSelectableLODs = SelectableLODs[Primitive.Handle];

			for (const uint32 Slot : EnumerateSetBits(Primitive.RayTracing.ActiveSlots))
			{
				const int32 FirstCost = CandidateCosts.Num();
				check(FirstCost + NumLODs <= CandidateCosts.Max());
				CandidateCosts.AddZeroed(NumLODs);
				const TArrayView<uint64> CostByLOD = MakeArrayView(CandidateCosts).Slice(FirstCost, NumLODs);

				for (FPrimitiveLOD& LOD : FPrimitiveLODs(Primitive.LODHandles, LODs))
				{
					if (!LOD.RayTracing)
					{
						continue;
					}

					const FLODDemand* LODDemand = Demand.FindLOD(LOD.Handle);
					const bool bIsRasterSlot = LODDemand && LODDemand->RasterSlots[Slot];
					const uint32 NumEntryBytes = bIsRasterSlot ? 0 : Layout::GetNumEntryBytes(LOD.NumPoseBytes, Layout::NumRayTracingPoseHalves);

					CostByLOD[LOD.LODIndex] = LOD.NumBLASBytesPerSlot + NumEntryBytes;
				}

				const int32 RasterLOD = PrimitiveSelectableLODs.Clamp(RayTracingSlotDemand.FinestRasterLODs[Slot]);

				const int32 DesiredLOD = LODSelection::SelectRayTracingLOD(
					RasterLOD,
					RayTracingLODBias,
					Primitive.MeshObject->RayTracingMinLOD,
					PrimitiveSelectableLODs.Min,
					NumLODs);

				Candidates.Add(
				{
					  .CostByLOD = CostByLOD
					, .Priority = RayTracingSlotDemand.Priorities[Slot]
					, .DesiredLOD = DesiredLOD
					, .MaxLOD = Primitive.MaxLOD
					, .CurrentLOD = Primitive.RayTracing.AdmittedLODs[Slot]
				});

				CandidateSlotIndices.Add(FirstRayTracingSlot + Slot);
			}
		}

		TArray<int32, SceneRenderingAllocator> AdmittedLODs;
		AdmittedLODs.SetNumUninitialized(Candidates.Num());

		const float CurrentPriorityScale = 1.0f + FMath::Max(GSkinningCacheRayTracingAdmissionHysteresis, 0.0f);
		Stats.AdmittedBytes = Budget::AdmitRayTracingSlots(Candidates, RayTracingBudgetBytes, CurrentPriorityScale, AdmittedLODs);
		Stats.BudgetBytes = RayTracingBudgetBytes;

#if !UE_BUILD_SHIPPING
		if (GSkinningCacheRayTracingDebugForceOverBudget)
		{
			for (int32& AdmittedLOD : AdmittedLODs)
			{
				AdmittedLOD = INDEX_NONE;
			}

			Stats.AdmittedBytes = 0;
		}
#endif

		const TArrayView<int8> SlotAdmittedLODs = Demand.GetRayTracingSlotAdmittedLODs();
		for (int32 CandidateIndex = 0; CandidateIndex < CandidateSlotIndices.Num(); ++CandidateIndex)
		{
			const int32 AdmittedLOD = AdmittedLODs[CandidateIndex];

			SlotAdmittedLODs[CandidateSlotIndices[CandidateIndex]] = int8(AdmittedLOD);
			Stats.AdmittedSlots += (AdmittedLOD != INDEX_NONE) ? 1 : 0;
		}

		Stats.OverBudgetSlots = Candidates.Num() - Stats.AdmittedSlots;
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

	bool FGeometryUpdates::UpdateBLASes(
		FRHICommandListBase& RHICmdList,
		FPrimitiveLOD& LOD,
		const TBitArray<SceneRenderingBitArrayAllocator>& RayTraceSlots,
		FRHIBuffer* StorageBuffer,
		FRayTracingStats& Stats)
	{
		FLODRayTracingState* RayTracing = LOD.RayTracing.Get();
		if (!RayTracing)
		{
			return false;
		}

		const uint32 NumPoseBytes = LOD.NumPoseBytes;
		bool bAnyMissing = false;

		for (uint32 Slot = 0; Slot < uint32(RayTracing->Slots.Num()); ++Slot)
		{
			FRayTracingSlotGeometry& SlotGeometry = RayTracing->Slots[Slot];
			const FSlotEntries::FEntry& Entry = LOD.Entries[Slot];
			const EBLASAction Action = SelectBLASAction(SlotGeometry, Entry, RayTraceSlots[Slot]);

			if (Action == EBLASAction::Keep)
			{
				continue;
			}

			if (Action == EBLASAction::Release)
			{
				ReleaseGeometry(*RayTracing, Slot);
				continue;
			}

			if (Action == EBLASAction::Rebuild)
			{
				SlotGeometry.EntryOffset = Entry.Block.Offset;
				SlotGeometry.VertexOffset = Layout::GetCurrentPoseOffset(Entry, NumPoseBytes);
				SlotGeometry.State = EBLASState::Unbuilt;
				++Stats.RebuiltMovedSlots;
				continue;
			}

			SlotGeometry.EntryOffset = Entry.Block.Offset;
			SlotGeometry.VertexOffset = Layout::GetCurrentPoseOffset(Entry, NumPoseBytes);
			SlotGeometry.GeometryHandle = RayTracing->Geometries.Create(
				RHICmdList,
				LOD.RayTracingGeometryTemplate,
				StorageBuffer,
				SlotGeometry.VertexOffset,
				LOD.LODIndex,
				Slot);

			const bool bCreated = (SlotGeometry.GeometryHandle != INDEX_NONE);
			SlotGeometry.State = bCreated ? EBLASState::Unbuilt : EBLASState::None;
			bAnyMissing |= !bCreated;
		}

		return bAnyMissing;
	}

	void FGeometryUpdates::AddRefits(
		FPrimitiveLOD& LOD,
		bool bStartsDeformationInputs,
		TConstArrayView<float> SlotPriorities,
		TArray<Budget::FRayTracingBuildCandidate, SceneRenderingAllocator>& OutBuildCandidates,
		FRayTracingStats& Stats)
	{
		FLODRayTracingState* RayTracing = LOD.RayTracing.Get();

		const uint32 NumPoseBytes = LOD.NumPoseBytes;

		for (int32 Slot = 0; Slot < RayTracing->Slots.Num(); ++Slot)
		{
			FRayTracingSlotGeometry& SlotGeometry = RayTracing->Slots[Slot];
			const bool bHasGeometry = (SlotGeometry.GeometryHandle != INDEX_NONE);

			if (bHasGeometry)
			{
				FRayTracingGeometry& Geometry = RayTracing->Geometries.Get(SlotGeometry.GeometryHandle);

				SlotGeometry.VertexOffset = Layout::GetCurrentPoseOffset(LOD.Entries[Slot], NumPoseBytes);

				if (SlotGeometry.State == EBLASState::Built && bStartsDeformationInputs)
				{
					SlotGeometry.State = EBLASState::Unbuilt;
				}

				if (SlotGeometry.State == EBLASState::Built)
				{
					const bool bRequiresUpdate = true;
					Geometry.SetRequiresUpdate(bRequiresUpdate);
					RefitSlots.Add({ .LODHandle = LOD.Handle, .Slot = uint32(Slot) });
				}
			}

			if (SlotGeometry.State == EBLASState::Unbuilt)
			{
				OutBuildCandidates.Add(
				{
					  .Ref = { .LODHandle = LOD.Handle, .Slot = uint32(Slot) }
					, .Priority = SlotPriorities.IsValidIndex(Slot) ? SlotPriorities[Slot] : 0.0f
					, .NumTriangles = LOD.NumTrianglesPerSlot
				});
			}

			Stats.SlotsWithBLAS += bHasGeometry ? 1 : 0;
			Stats.BuiltSlots += (SlotGeometry.State == EBLASState::Built) ? 1 : 0;
		}

		const uint32 NumCurrentPoseEntries = LOD.Entries.GetNumAllocated() - LOD.Entries.GetNumAllocatedWithPreviousPose();
		Stats.EntryBytes += uint64(NumCurrentPoseEntries) * Layout::GetNumEntryBytes(NumPoseBytes, Layout::NumRayTracingPoseHalves);
		Stats.BLASBytes += RayTracing->Geometries.GetBytes();
	}

	bool FGeometryUpdates::SelectInitialBuilds(FLODs& LODs, TArrayView<Budget::FRayTracingBuildCandidate> BuildCandidates, bool bCompactsStorage)
	{
		const uint64 MaxInitialBuildTriangles = bCompactsStorage ? 0 : uint64(FMath::Max(GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame, 0));
		Budget::SelectRayTracingInitialBuilds(BuildCandidates, MaxInitialBuildTriangles, InitialBuilds);

		for (const FSlotRef& Ref : InitialBuilds)
		{
			LODs[Ref.LODHandle]->RayTracing->Slots[Ref.Slot].State = EBLASState::Pending;
		}

		return InitialBuilds.Num() < BuildCandidates.Num();
	}

	EBLASState GetBLASState(const FPrimitive& Primitive, const FLODs& LODs, int32 LODIndex, uint32 Slot)
	{
		const FPrimitiveLOD* LOD = FindLOD(Primitive, LODs, LODIndex);
		if (!LOD || !LOD->RayTracing || !LOD->RayTracing->Slots.IsValidIndex(int32(Slot)))
		{
			return EBLASState::None;
		}

		return LOD->RayTracing->Slots[Slot].State;
	}

	void PublishView(FPrimitive& Primitive, const FLODs& LODs, TConstArrayView<int8> AdmittedLODs, bool bHasUnselectedBuilds, FRayTracingStats& Stats)
	{
		int32 NumUnbuiltAdmittedSlots = 0;

		for (uint32 Slot = 0; Slot < Primitive.NumSlots; ++Slot)
		{
			const int32 AdmittedLOD = AdmittedLODs[Slot];
			Primitive.RayTracing.AdmittedLODs[Slot] = int8(AdmittedLOD);

			const EBLASState AdmittedState = GetBLASState(Primitive, LODs, AdmittedLOD, Slot);
			NumUnbuiltAdmittedSlots += (AdmittedState == EBLASState::Unbuilt) ? 1 : 0;

			FSkinningRayTracingSlot& RayTracedSlot = Primitive.RayTracing.RayTracedSlots[Slot];
			RayTracedSlot = FSkinningRayTracingSlot();

			const FPrimitiveLOD* RayTraced = IsRayTraceable(AdmittedState) ? FindLOD(Primitive, LODs, AdmittedLOD) : nullptr;
			if (!RayTraced)
			{
				continue;
			}

			RayTracedSlot.Geometry = &RayTraced->RayTracing->Geometries.Get(RayTraced->RayTracing->Slots[Slot].GeometryHandle);
			RayTracedSlot.VertexFactoryUniformBuffer = RayTraced->RayTracingUniformBuffer.GetReference();
			RayTracedSlot.LODIndex = AdmittedLOD;
		}

		Stats.UnbuiltWithinBudget += bHasUnselectedBuilds ? 0 : NumUnbuiltAdmittedSlots;

		Primitive.RayTracing.StaticPoseInstanceIndices.Reset();

		const bool bHasView = Primitive.RayTracing.HasSlotGroups(Primitive.NumSlots);
		Stats.MissingViews += bHasView ? 0 : 1;

		if (!bHasView)
		{
			return;
		}

		const uint32 OutOfRangeSlotGroup = FRayTracingState::GetOutOfRangeSlotGroup(Primitive.NumSlots);
		for (uint32 Group = 0; Group <= OutOfRangeSlotGroup; ++Group)
		{
			const TConstArrayView<uint32> GroupInstances = Primitive.RayTracing.GetGroupInstances(Group);
			const bool bRayTracesStaticPose = (Group == OutOfRangeSlotGroup) || !Primitive.RayTracing.RayTracedSlots[Group].Geometry;

			if (!GroupInstances.IsEmpty() && bRayTracesStaticPose)
			{
				Primitive.RayTracing.StaticPoseInstanceIndices.Append(GroupInstances);
			}
		}

		Stats.StaticPoseInstances += Primitive.RayTracing.StaticPoseInstanceIndices.Num();
	}

#if !UE_BUILD_SHIPPING
	void AuditLOD(const FPrimitiveLOD& LOD, TArray<FString>& OutErrors)
	{
		const FLODRayTracingState* RayTracing = LOD.RayTracing.Get();
		if (!RayTracing)
		{
			return;
		}

		const uint32 NumPoseBytes = LOD.NumPoseBytes;

		for (int32 Slot = 0; Slot < RayTracing->Slots.Num(); ++Slot)
		{
			const FRayTracingSlotGeometry& SlotGeometry = RayTracing->Slots[Slot];
			const FSlotEntries::FEntry& Entry = LOD.Entries[Slot];
			const bool bHasGeometry = (SlotGeometry.GeometryHandle != INDEX_NONE);
			const bool bIsOverEntry = Entry.IsAllocated()
				&& SlotGeometry.EntryOffset == Entry.Block.Offset
				&& SlotGeometry.VertexOffset == Layout::GetCurrentPoseOffset(Entry, NumPoseBytes);

			if (bHasGeometry && !bIsOverEntry)
			{
				const TCHAR* EntryState = Entry.IsAllocated() ? TEXT("allocated") : TEXT("not allocated");
				OutErrors.Add(FString::Printf(TEXT("LOD handle %d slot %d: BLAS over entry %u (pose %u), entry %s at %u"), LOD.Handle, Slot, SlotGeometry.EntryOffset, SlotGeometry.VertexOffset, EntryState, Entry.Block.Offset));
			}

			const bool bIsBuiltInsideEntry = SlotGeometry.LastBuildVertexOffset >= Entry.Block.Offset
				&& SlotGeometry.LastBuildVertexOffset < Entry.Block.Offset + Entry.Block.Size;

			if (SlotGeometry.State == EBLASState::Built && !bIsBuiltInsideEntry)
			{
				OutErrors.Add(FString::Printf(TEXT("LOD handle %d slot %d: BLAS built over %u, outside entry %u (%u bytes)"), LOD.Handle, Slot, SlotGeometry.LastBuildVertexOffset, Entry.Block.Offset, Entry.Block.Size));
			}

			if (bHasGeometry == (SlotGeometry.State == EBLASState::None))
			{
				OutErrors.Add(FString::Printf(TEXT("LOD handle %d slot %d: BLAS state %d with geometry %d"), LOD.Handle, Slot, int32(SlotGeometry.State), SlotGeometry.GeometryHandle));
			}
		}
	}
#endif

	void FGeometryUpdates::SetGatheredPrimitives(TConstArrayView<int32> PrimitiveHandles, int32 MaxPrimitiveHandle, TConstArrayView<SceneData::FPrimitiveId> ScenePrimitiveIds)
	{
		const bool bIsGathered = false;
		GatheredPrimitives.Init(bIsGathered, MaxPrimitiveHandle);

		for (SceneData::FPrimitiveId ScenePrimitiveId : ScenePrimitiveIds)
		{
			const int32 Handle = PrimitiveHandles.IsValidIndex(ScenePrimitiveId.Index) ? PrimitiveHandles[ScenePrimitiveId.Index] : INDEX_NONE;
			if (Handle != INDEX_NONE)
			{
				GatheredPrimitives[Handle] = true;
			}
		}
	}

	void FGeometryUpdates::GetRequests(FLODs& LODs, TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits)
	{
		const auto AddRequest = [&LODs](const FSlotRef& Ref, TArray<FRayTracingExternalUpdateRequest>& OutRequests)
		{
			check(LODs.IsValidIndex(Ref.LODHandle));
			FLODRayTracingState& RayTracing = *LODs[Ref.LODHandle]->RayTracing;

			// A slot shared across the scene has no view distance.
			const FRayTracingSlotGeometry& SlotGeometry = RayTracing.Slots[Ref.Slot];
			FRayTracingExternalUpdateRequest& Request = OutRequests.AddDefaulted_GetRef();
			Request.Geometry = &RayTracing.Geometries.Get(SlotGeometry.GeometryHandle);
			Request.VertexBufferOffset = SlotGeometry.VertexOffset;
			Request.Priority = 0.5f;
			Request.UserData = Layout::PackSlotRef(Ref);
		};

		OutBuilds.Reserve(OutBuilds.Num() + InitialBuilds.Num());
		OutRefits.Reserve(OutRefits.Num() + RefitSlots.Num());

		// The frame's initial builds go to the first render that ray traces (AddDispatchPasses hands them over).
		for (const FSlotRef& Ref : InitialBuilds)
		{
			AddRequest(Ref, OutBuilds);
		}

		// Refits: the plan's marked slots of gathered primitives, while still built and marked (an update clears the mark, so later renders
		// of the frame skip them; a scene update can remove LODs, and a reused LOD handle has no built slots before the next plan).
		NumRefitRequests = 0;

		for (const FSlotRef& Ref : RefitSlots)
		{
			if (!LODs.IsValidIndex(Ref.LODHandle))
			{
				continue;
			}

			const FPrimitiveLOD& LOD = *LODs[Ref.LODHandle];
			const FLODRayTracingState* RayTracing = LOD.RayTracing.Get();
			const int32 PrimitiveHandle = LOD.PrimitiveHandle;
			const bool bIsGathered = GatheredPrimitives.IsValidIndex(PrimitiveHandle) && GatheredPrimitives[PrimitiveHandle];

			if (!RayTracing || !bIsGathered || !RayTracing->Slots.IsValidIndex(int32(Ref.Slot)))
			{
				continue;
			}

			const FRayTracingSlotGeometry& SlotGeometry = RayTracing->Slots[Ref.Slot];
			if (SlotGeometry.State != EBLASState::Built || !RayTracing->Geometries.Get(SlotGeometry.GeometryHandle).GetRequiresUpdate())
			{
				continue;
			}

			AddRequest(Ref, OutRefits);
			++NumRefitRequests;
		}

		INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_RefitCandidates, NumRefitRequests);
		CSV_CUSTOM_STAT(SkinningCache, RefitCandidates, int32(NumRefitRequests), ECsvCustomStatOp::Accumulate);
	}

	void FGeometryUpdates::AddDispatchPasses(
		FRDGBuilder& GraphBuilder,
		FStorage& Storage,
		FLODs& LODs,
		TConstArrayView<FRayTracingExternalUpdateRequest> BuildRequests,
		TConstArrayView<FRayTracingExternalUpdateRequest> GrantedRefitRequests,
		TArray<FRDGBufferRef, SceneRenderingAllocator>& OutBuildInputs)
	{
		checkf(BuildRequests.Num() == InitialBuilds.Num(), TEXT("The dynamic geometry manager builds every requested initial build."));

		// The frame's skin pass wrote the entries (the first scene update's graph); the builds read the storage.
		if (!BuildRequests.IsEmpty() || !GrantedRefitRequests.IsEmpty())
		{
			OutBuildInputs.Add(Storage.Register(GraphBuilder));
		}

		for (const FRayTracingExternalUpdateRequest& Request : GrantedRefitRequests)
		{
			const bool bRequiresUpdate = false;
			Request.Geometry->SetRequiresUpdate(bRequiresUpdate);

			FRayTracingSlotGeometry* SlotGeometry = FindSlotGeometry(LODs, Layout::UnpackSlotRef(Request.UserData));
			if (SlotGeometry)
			{
				SlotGeometry->LastBuildVertexOffset = Request.VertexBufferOffset.GetValue();
			}
		}

		// Built from this frame; the next plan marks them built.
		uint64 NumInitialBuildTriangles = 0;
		for (const FSlotRef& Ref : InitialBuilds)
		{
			check(LODs.IsValidIndex(Ref.LODHandle));
			NumInitialBuildTriangles += LODs[Ref.LODHandle]->NumTrianglesPerSlot;

			FRayTracingSlotGeometry& SlotGeometry = *FindSlotGeometry(LODs, Ref);
			SlotGeometry.LastBuildVertexOffset = SlotGeometry.VertexOffset;
		}

		ScheduledBuilds.Append(InitialBuilds);
		InitialBuilds.Reset();

		const int32 NumSkippedRefits = int32(NumRefitRequests) - GrantedRefitRequests.Num();

		INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_InitialBuildTriangles, NumInitialBuildTriangles);
		INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_RefitsGranted, GrantedRefitRequests.Num());
		INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_RefitsSkipped, NumSkippedRefits);
		CSV_CUSTOM_STAT(SkinningCache, InitialBuildTriangles, int32(NumInitialBuildTriangles), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(SkinningCache, RefitsGranted, GrantedRefitRequests.Num(), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(SkinningCache, RefitsSkipped, NumSkippedRefits, ECsvCustomStatOp::Accumulate);
	}
}

#endif // RHI_RAYTRACING
