// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheAdjacencyRegistry.h"
#include "Skinning/SkinningDeformationInputs.h"

#include "InstanceDataSceneProxy.h"
#include "LogRenderer.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderPublic.h"
#include "SkinningCacheDefinitions.h"

#if RHI_RAYTRACING
#include "LocalVertexFactory.h"
#include "RayTracingGeometry.h"
#include "RenderUtils.h"
#endif

static int32 GSkinningCacheRasterBudgetMB = 512;
static FAutoConsoleVariableRef CVarSkinningCacheRasterBudgetMB(
	TEXT("r.Skinning.Cache.Raster.BudgetMB"),
	GSkinningCacheRasterBudgetMB,
	TEXT("Raster skinning cache entries (including the entries ray tracing shares) stay within this many MB. Primitives whose entries do not\n")
	TEXT("fit draw inline, or in the reference pose without inline skinning shaders."),
	ECVF_RenderThreadSafe);

static int32 GSkinningCacheRayTracingBudgetMB = 256;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingBudgetMB(
	TEXT("r.Skinning.Cache.RayTracing.BudgetMB"),
	GSkinningCacheRayTracingBudgetMB,
	TEXT("Ray tracing skinning cache memory (BLASes, plus the entries only ray tracing uses) stays within this many MB.\n")
	TEXT("Slots are admitted closest first; slots that do not fit trace static geometry. 0: unlimited."),
	ECVF_RenderThreadSafe);

#if !UE_BUILD_SHIPPING
static int32 GSkinningCacheAudit = 0;
static FAutoConsoleVariableRef CVarSkinningCacheAudit(
	TEXT("r.Skinning.Cache.Audit"),
	GSkinningCacheAudit,
	TEXT("Validates the skinning cache's entry, block and BLAS bookkeeping after every plan and logs inconsistencies as errors."),
	ECVF_RenderThreadSafe);
#endif

#if RHI_RAYTRACING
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
#endif

namespace UE::SkinningCache::Private
{
	static uint64 GetBudgetBytes(int32 BudgetMB)
	{
		return uint64(FMath::Max(BudgetMB, 0)) << 20;
	}

#if RHI_RAYTRACING
	/** A primitive stays relevant to ray tracing for this many plans after it was last near a ray traced view. */
	constexpr uint32 RelevancePlans = 60;

	static int32 GetRayTracingSkeletalMeshLODBias()
	{
		static const TConsoleVariableData<int32>* CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.RayTracing.Geometry.SkeletalMeshes.LODBias"));
		return CVar ? CVar->GetValueOnAnyThread() : 0;
	}
#endif

	struct FTableDemand
	{
		int32 LODTableHandle = INDEX_NONE;
		/** An instance reads the slot's entry of this table (whatever the budget decides). */
		TBitArray<SceneRenderingBitArrayAllocator> Read;
		TBitArray<SceneRenderingBitArrayAllocator> Raster;
		/** Entries whose pose changed: a single mesh's bone update. Skinned in every plan. */
		TBitArray<SceneRenderingBitArrayAllocator> Skinned;
		/** Entries that animate without a pose update: visible instances and ray traced slots. Skinned once per frame. */
		TBitArray<SceneRenderingBitArrayAllocator> Animated;
		TBitArray<SceneRenderingBitArrayAllocator> RayTracing;
		TArray<float, SceneRenderingAllocator> Priorities;
	};

	struct FPrimitiveDemand
	{
		void SetDrawMode(const FPrimitive& Primitive, EDrawMode InDrawMode)
		{
			DrawMode = InDrawMode;
			bDrawsReadEntries = Primitive.IsSkinnedForRaster() && (Primitive.Raster.DrawMode == EDrawMode::Cache || InDrawMode == EDrawMode::Cache);
		}

		uint32 FirstRayTracingSlot = 0;
		/** Decided by Budget: the draw mode from the next scene update, and whether draws read entries this frame (the mode they use) or the next. */
		EDrawMode DrawMode = EDrawMode::Inline;
		bool bDrawsReadEntries = false;
		bool bHasInstances = false;
		bool bHasValidSlots = true;
		bool bHasAllTables = true;
		bool bHasBlockedEntries = false;
	};

#if RHI_RAYTRACING
	/** Per ray traced slot: its largest instance screen radius in a ray traced view, its instances' finest raster LOD, and the LOD the budget admits. */
	struct FRayTracingSlotDemand
	{
		TArrayView<float> Priorities;
		TArrayView<int8> RasterLODs;
		TArrayView<int8> AdmittedLODs;
	};
#endif

	/** A plan's demand, per primitive and per LOD table a phase wrote (in first-write order; tables no instance uses and holding no entries have none). */
	class FPlanDemand
	{
	public:
		FPlanDemand(int32 NumLODTables, int32 MaxLODTableHandle, int32 MaxPrimitiveHandle)
		{
			Tables.Reserve(NumLODTables);
			TableIndices.Init(INDEX_NONE, MaxLODTableHandle);
			Primitives.SetNum(MaxPrimitiveHandle);
		}

		FPrimitiveDemand& GetPrimitive(int32 PrimitiveHandle)
		{
			return Primitives[PrimitiveHandle];
		}

		TArrayView<FTableDemand> GetTables()
		{
			return Tables;
		}

		FTableDemand* FindTable(int32 LODTableHandle)
		{
			const int32 TableIndex = TableIndices[LODTableHandle];
			return (TableIndex != INDEX_NONE) ? &Tables[TableIndex] : nullptr;
		}

		/** References stay valid while other tables are added (reserved for every LOD table). */
		FTableDemand& FindOrAddTable(const FLODTable& LODTable)
		{
			int32& TableIndex = TableIndices[LODTable.Handle];
			if (TableIndex != INDEX_NONE)
			{
				return Tables[TableIndex];
			}

			check(Tables.Num() < Tables.Max());
			TableIndex = Tables.Num();

			FTableDemand& TableDemand = Tables.AddDefaulted_GetRef();
			TableDemand.LODTableHandle = LODTable.Handle;

			const int32 NumSlots = int32(LODTable.RasterEntries.GetNumSlots());
			const bool bDemanded = false;
			TableDemand.Read.Init(bDemanded, NumSlots);
			TableDemand.Raster.Init(bDemanded, NumSlots);
			TableDemand.Skinned.Init(bDemanded, NumSlots);
			TableDemand.Animated.Init(bDemanded, NumSlots);
			TableDemand.RayTracing.Init(bDemanded, NumSlots);
			TableDemand.Priorities.SetNumZeroed(NumSlots);
			return TableDemand;
		}

		void ClearRaster(FLODTableRange PrimitiveTables)
		{
			for (FLODTable& LODTable : PrimitiveTables)
			{
				FTableDemand* TableDemand = FindTable(LODTable.Handle);
				if (!TableDemand)
				{
					continue;
				}

				const bool bDemanded = false;
				TableDemand->Raster.SetRange(0, TableDemand->Raster.Num(), bDemanded);
			}
		}

#if RHI_RAYTRACING
		FRayTracingSlotDemand AddRayTracingSlots(const FPrimitive& Primitive)
		{
			Primitives[Primitive.Handle].FirstRayTracingSlot = uint32(RayTracingSlotPriorities.Num());
			RayTracingSlotPriorities.AddZeroed(Primitive.NumSlots);
			RayTracingSlotRasterLODs.AddUninitialized(Primitive.NumSlots);
			RayTracingSlotAdmittedLODs.AddUninitialized(Primitive.NumSlots);
			MaxRayTracingCosts += Primitive.NumSlots * uint32(Primitive.MaxLOD + 1);

			const FRayTracingSlotDemand SlotDemand = GetRayTracingSlots(Primitive);
			for (int8& SlotRasterLOD : SlotDemand.RasterLODs)
			{
				SlotRasterLOD = int8(Primitive.MaxLOD);
			}

			for (int8& SlotAdmittedLOD : SlotDemand.AdmittedLODs)
			{
				SlotAdmittedLOD = INDEX_NONE;
			}

			return SlotDemand;
		}

		/** Valid until the next AddRayTracingSlots. */
		FRayTracingSlotDemand GetRayTracingSlots(const FPrimitive& Primitive)
		{
			const int32 FirstSlot = int32(Primitives[Primitive.Handle].FirstRayTracingSlot);
			const int32 NumSlots = int32(Primitive.NumSlots);

			FRayTracingSlotDemand SlotDemand;
			SlotDemand.Priorities = MakeArrayView(RayTracingSlotPriorities).Slice(FirstSlot, NumSlots);
			SlotDemand.RasterLODs = MakeArrayView(RayTracingSlotRasterLODs).Slice(FirstSlot, NumSlots);
			SlotDemand.AdmittedLODs = MakeArrayView(RayTracingSlotAdmittedLODs).Slice(FirstSlot, NumSlots);
			return SlotDemand;
		}

		/** Admitted LODs of every ray traced slot, indexed by FirstRayTracingSlot + slot. */
		TArrayView<int8> GetRayTracingSlotAdmittedLODs()
		{
			return RayTracingSlotAdmittedLODs;
		}

		/** Upper bound of the per-LOD costs of all ray tracing candidates (every slot of every ray traced primitive). */
		uint32 GetMaxRayTracingCosts() const
		{
			return MaxRayTracingCosts;
		}
#endif

	private:
		TArray<FTableDemand, SceneRenderingAllocator> Tables;
		TArray<int32, SceneRenderingAllocator> TableIndices;
		TArray<FPrimitiveDemand, SceneRenderingAllocator> Primitives;
#if RHI_RAYTRACING
		TArray<float, SceneRenderingAllocator> RayTracingSlotPriorities;
		TArray<int8, SceneRenderingAllocator> RayTracingSlotRasterLODs;
		TArray<int8, SceneRenderingAllocator> RayTracingSlotAdmittedLODs;
		uint32 MaxRayTracingCosts = 0;
#endif
	};
}

void FSkinningCache::AddToRequiredStorage(TOptional<FStorage::FRequiredSize>& RequiredStorageSize, const FPrimitive& Primitive, const UE::SkinningCache::FLODRange& LODs) const
{
	if (!RequiredStorageSize.IsSet() || !Primitive.IsSkinnedForRaster())
	{
		return;
	}

	for (int32 LODIndex = LODs.Min; LODIndex <= LODs.Max; ++LODIndex)
	{
		if (!Primitive.Raster.IsCachedLOD(LODIndex))
		{
			continue;
		}

		if (const FLODTable* LODTable = FindLODTable(Primitive, LODIndex))
		{
			const uint32 NumNewEntries = LODTable->RasterEntries.GetMaxNumNewEntries(Primitive.NumSlots, Primitive.Instances.NumInstances);
			RequiredStorageSize->AddBlocks(NumNewEntries, LODTable->RasterEntries.GetNumEntryBytes());
			continue;
		}

		const FStaticMeshVertexBuffer& VertexBuffer = Primitive.RenderData->LODRenderData[LODIndex].StaticVertexBuffers.StaticMeshVertexBuffer;
		const uint32 NumPoseBytes = UE::HLSL::GetSkinningCacheNumPoseBytes(VertexBuffer.GetNumVertices(), VertexBuffer.GetUseHighPrecisionTangentBasis());
		const uint32 NumNewEntries = FMath::Min(Primitive.NumSlots, Primitive.Instances.NumInstances);
		RequiredStorageSize->AddBlocks(NumNewEntries, UE::SkinningCache::Layout::GetNumRasterEntryBytes(NumPoseBytes));
	}
}

UE::SkinningCache::FPlanCapacities FSkinningCache::SelectInstanceLODs(
	TConstArrayView<UE::SkinningCache::Views::FViewSnapshot> Views,
	int32 LODBias,
	TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData,
	TFunctionRef<UE::SkinningCache::FSingleMeshPose(int32 PrimitiveIndex)> GetSingleMeshPose,
	TArray<UE::SkinningCache::EPoseUpdate, SceneRenderingAllocator>& OutPoseUpdates)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::SelectInstanceLODs);

	using namespace UE::SkinningCache;

	OutPoseUpdates.Init(EPoseUpdate::None, Primitives.GetMaxIndex());

	TArray<FSkinningCacheInstances::FSelection, SceneRenderingAllocator> Selections;

	// Without reserved storage the buffer is sized before the plan runs, so it must hold every raster entry the plan can allocate.
	TOptional<FStorage::FRequiredSize> RequiredStorageSize = Storage->GetRequiredSize();

	for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
	{
		FPrimitive& Primitive = *PrimitivePtr;
		if (Primitive.Use == EUse::None)
		{
			continue;
		}

		// Streaming bounds the instance LODs: nothing finer than the first resident (or pending) LOD and the mesh object's minimum.
		Primitive.SelectableLODs = LODSelection::GetSelectableLODRange(Primitive.MeshObject->GetMinLOD(), *Primitive.RenderData, Primitive.MaxLOD);

		// Single meshes: one instance drawing the LOD of their latest pose, skinned when their pose changed since the previous selection.
		if (Primitive.MeshKind == EMeshKind::Single)
		{
			const FSingleMeshPose Pose = GetSingleMeshPose(Primitive.PrimitiveIndex);
			checkf(Primitive.SelectableLODs.Clamp(Pose.LODIndex) == Pose.LODIndex, TEXT("Skinning cache: single mesh posed at LOD %d, outside its selectable LODs [%d, %d]."), Pose.LODIndex, Primitive.SelectableLODs.Min, Primitive.SelectableLODs.Max);
			const uint8 LODIndex = uint8(Pose.LODIndex);

			if (Primitive.Instances.NumInstances != 1)
			{
				Instances.ResizeRange(Primitive.Instances, 1, LODIndex);

#if RHI_RAYTRACING
				Primitive.RayTracing.SlotOffsets = { 0, 1, 1 };
				Primitive.RayTracing.InstanceIndices = { 0 };
#endif
			}

			Instances.SetRangeLOD(Primitive.Instances, LODIndex, Pose.ScreenRadiusSquared);
			OutPoseUpdates[Primitive.Handle] = GetSingleMeshPoseUpdate(Primitive.SelectedPoseRevision, Pose);
			Primitive.SelectedPoseRevision = Pose.Revision;
			Primitive.PoseLODIndex = Pose.LODIndex;

			AddToRequiredStorage(RequiredStorageSize, Primitive, { .Min = int8(LODIndex), .Max = int8(LODIndex) });
			continue;
		}

		Selections.Add({ .Range = &Primitive.Instances, .PrimitiveIndex = Primitive.PrimitiveIndex, .SelectableLODs = Primitive.SelectableLODs });

		if (!Primitive.bAreInstancesDirty)
		{
			continue;
		}

		const FInstanceSceneDataBuffers* InstanceData = GetInstanceData(Primitive.PrimitiveIndex);
		if (!ensureMsgf(InstanceData, TEXT("Skinning cache: registered primitive %d has no instance data."), Primitive.PrimitiveIndex))
		{
			continue;
		}

		Primitive.bAreInstancesDirty = false;
		const int32 NumInstances = InstanceData->GetNumInstances();

		if (uint32(NumInstances) != Primitive.Instances.NumInstances)
		{
			Instances.ResizeRange(Primitive.Instances, uint32(NumInstances), uint8(Primitive.MaxLOD));
		}

#if RHI_RAYTRACING
		if (!Primitive.IsSkinnedForRayTracing())
		{
			continue;
		}

		// Instance indices grouped by slot for ray tracing views; the last group holds instances with invalid slots.
		const TArray<uint32>& SkinningData = InstanceData->GetReadView().InstanceSkinningData;
		const uint32 NumSlots = Primitive.NumSlots;

		using UE::SkinningCache::Private::FRayTracingState;

		const uint32 InvalidSlotGroup = FRayTracingState::GetInvalidSlotGroup(NumSlots);
		const auto GetGroup = [&SkinningData, InvalidSlotGroup](int32 InstanceIndex)
		{
			const uint32 Slot = SkinningData.IsValidIndex(InstanceIndex) ? (SkinningData[InstanceIndex] >> 1) : 0u;
			return FMath::Min(Slot, InvalidSlotGroup);
		};

		// Count each group's instances (offsets shifted by one), then turn the counts into first indices.
		TArray<uint32>& SlotOffsets = Primitive.RayTracing.SlotOffsets;
		SlotOffsets.Reset();
		SlotOffsets.SetNumZeroed(FRayTracingState::GetNumSlotOffsets(NumSlots));

		for (int32 InstanceIndex = 0; InstanceIndex < NumInstances; ++InstanceIndex)
		{
			++SlotOffsets[GetGroup(InstanceIndex) + 1];
		}

		for (int32 GroupIndex = 1; GroupIndex < SlotOffsets.Num(); ++GroupIndex)
		{
			SlotOffsets[GroupIndex] += SlotOffsets[GroupIndex - 1];
		}

		// Scatter the instances into their groups.
		TArray<uint32>& InstanceIndices = Primitive.RayTracing.InstanceIndices;
		InstanceIndices.SetNumUninitialized(NumInstances, EAllowShrinking::No);

		TArray<uint32, TInlineAllocator<64>> NextInGroup(SlotOffsets);
		for (int32 InstanceIndex = 0; InstanceIndex < NumInstances; ++InstanceIndex)
		{
			const uint32 Group = GetGroup(InstanceIndex);
			InstanceIndices[NextInGroup[Group]++] = uint32(InstanceIndex);
		}
#endif
	}

	Instances.SelectLODs(Views, LODBias, Selections, GetInstanceData);

	// Relevance reads the LODs each primitive's instances use (raster users only: ray tracing alone keeps the regular LOD selection).
	LODRanges.Reset();

	for (const FSkinningCacheInstances::FSelection& Selection : Selections)
	{
		const FPrimitive& Primitive = *Primitives[PrimitiveHandles[Selection.PrimitiveIndex]];
		const bool bHasInstances = (Selection.UsedLODs.Min <= Selection.UsedLODs.Max);
		if (!bHasInstances || !Primitive.IsSkinnedForRaster())
		{
			continue;
		}

		LODRanges.Add({ .PrimitiveIndex = Selection.PrimitiveIndex, .LODs = Selection.UsedLODs });

		AddToRequiredStorage(RequiredStorageSize, Primitive, Selection.UsedLODs);
	}

	return
	{
		  .States = { .NumStates = Instances.GetMaxNumStates() }
		, .RequiredStorageSize = RequiredStorageSize
		, .NumDynamicMeshBoundsSlots = DynamicMeshBounds->GetNumSlots()
	};
}

void FSkinningCache::SetRequestedActiveSlots(int32 PrimitiveIndex, const TBitArray<SceneRenderingBitArrayAllocator>& Requested)
{
#if RHI_RAYTRACING
	FPrimitive* Primitive = FindPrimitive(PrimitiveIndex);
	if (!Primitive || !Primitive->bReportsActiveSlots)
	{
		return;
	}

	TBitArray<>& ActiveSlots = Primitive->RayTracing.ProviderActiveSlots;
	const int32 NumCopiedSlots = FMath::Min(Requested.Num(), ActiveSlots.Num());

	ActiveSlots.SetRange(0, ActiveSlots.Num(), false);
	ActiveSlots.SetRangeFromRange(0, NumCopiedSlots, Requested.GetData());

#endif
}

void FSkinningCache::Plan(FRHICommandListBase& RHICmdList, FUpdatePacket& Packet, FSkinningCacheInstances::FGetSceneInstances GetSceneInstances)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Plan);

	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	CSV_CUSTOM_STAT(SkinningRasterCache, Plans, 1, ECsvCustomStatOp::Accumulate);

	CurrentStats = FStats();
	FRasterStats& RasterStats = CurrentStats.Raster;

	bool bCompactsStorage = false;

#if RHI_RAYTRACING
	FRayTracingStats& RayTracingStats = CurrentStats.RayTracing;
	bool bHasUnselectedBuilds = false;
	const int32 RayTracingLODBias = GetRayTracingSkeletalMeshLODBias();
	const bool bShareRasterEntries = (RayTracingLODBias <= 0);

	for (const TPair<int32, TBitArray<SceneRenderingBitArrayAllocator>*>& ActiveSlots : Packet.ActiveSlots)
	{
		SetRequestedActiveSlots(ActiveSlots.Key, *ActiveSlots.Value);
	}
#endif

	// =========================================================================
	// Phase 1: Reclaim
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Reclaim);

#if RHI_RAYTRACING
		// Return freed ray tracing geometries and retired ray tracing entries.
		for (const TPair<FRayTracingGeometryPool*, int32>& Released : ReleasedRayTracingGeometries)
		{
			Released.Key->Release(Released.Value);
		}

		ReleasedRayTracingGeometries.Reset();
		RemovedRayTracingEntries.Reset();

		// Initial builds scheduled by the last render have run: their BLASes are built.
		for (const FSlotRef& Ref : RayTracingBuilds.Scheduled)
		{
			FRayTracingSlotGeometry* SlotGeometry = FindSlotGeometry(Ref);
			if (!SlotGeometry || SlotGeometry->State != EBLASState::Pending)
			{
				continue;
			}

			SlotGeometry->State = EBLASState::Built;
		}

		RayTracingBuilds.Scheduled.Reset();

		CancelInitialBuilds();
#endif

		// Return unreferenced memory blocks to storage allocator.
		Releases.ReleaseBlocks();
		RemovedLODTables.Reset();

		ReleaseHandOffPrimitives();
		CSV_CUSTOM_STAT(SkinningRasterCache, HandOffPrimitives, NumHandOffs, ECsvCustomStatOp::Set);
		NumHandOffs = 0;

		// Defragment storage if fragmentation exceeds the watermark.
		bCompactsStorage = Storage->ShouldCompact();
		if (bCompactsStorage)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Compact);

			FReleaseList Compacted;
			for (TUniquePtr<FLODTable>& LODTable : LODTables)
			{
				LODTable->RasterEntries.ReleaseEntries(*Storage, Compacted);

#if RHI_RAYTRACING
				if (FRayTracingEntries* RayTracing = LODTable->RayTracing.Get())
				{
					RayTracing->Entries.ReleaseEntries(*Storage, Compacted);
				}
#endif
			}

			// Free immediately: reallocated entries will be populated before any render pass executes.
			Compacted.ReleaseBlocks();
		}
	}

	// =========================================================================
	// Phase 2: Update Residency
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::UpdateResidency);

		for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			if (Primitive.Use == EUse::None)
			{
				continue;
			}

			Primitive.ResidentLODs = LODSelection::GetResidentLODRange(*Primitive.RenderData, Primitive.MaxLOD);

			// LOD tables for every resident LOD (creation is retried by later plans while a LOD is not ready).
			for (int32 LODIndex = Primitive.ResidentLODs.Min; LODIndex <= Primitive.MaxLOD; ++LODIndex)
			{
				int32& LODTableIndex = Primitive.LODTablesByLOD[LODIndex];
				if (LODTableIndex == INDEX_NONE)
				{
					LODTableIndex = AddLODTable(RHICmdList, Primitive, LODIndex);
				}
			}

#if RHI_RAYTRACING
			if (!Primitive.IsSkinnedForRayTracing())
			{
				continue;
			}

			// A ray tracing LOD bias change switches between shared raster entries and own entries: the ray tracing halves start over.
			const bool bSharingChanged = (Primitive.RayTracing.bSharesRasterEntries != bShareRasterEntries);
			Primitive.RayTracing.bSharesRasterEntries = bShareRasterEntries;

			for (FLODTable& LODTable : EnumerateLODTables(Primitive))
			{
				if (LODTable.bRayTracingPending && LODTable.LODIndex >= Primitive.ResidentLODs.Min)
				{
					LODTable.bRayTracingPending = !InitLODTableRayTracing(LODTable, *Primitive.MeshObject);
				}

				TUniquePtr<FRayTracingEntries>& RayTracing = LODTable.RayTracing;

				if (bSharingChanged && RayTracing)
				{
					ReleaseRayTracingEntries(*RayTracing);
					RemovedRayTracingEntries.Add(MoveTemp(RayTracing));
				}

				if (!LODTable.SupportsRayTracing() || RayTracing)
				{
					continue;
				}

				RayTracing = MakeUnique<FRayTracingEntries>(LODTable.NumPoseBytes);
				RayTracing->Entries.SetNumSlots(Primitive.NumSlots, *Storage, Releases);
				RayTracing->Slots.SetNum(Primitive.NumSlots);
			}
#endif
		}
	}

	FPlanDemand Demand(LODTables.Num(), LODTables.GetMaxIndex(), Primitives.GetMaxIndex());

	// Required primitives first (they draw from the cache over budget), then the others, each in registry order.
	TArray<FPrimitive*, SceneRenderingAllocator> BudgetOrder;

	// =========================================================================
	// Phase 3: Request
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Request);

		TArray<FPrimitive*, SceneRenderingAllocator> OptionalPrimitives;

		for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			FPrimitiveDemand& PrimitiveDemand = Demand.GetPrimitive(Primitive.Handle);

			if (Primitive.bRequired)
			{
				BudgetOrder.Add(&Primitive);
			}
			else
			{
				OptionalPrimitives.Add(&Primitive);
			}

			if (Primitive.Use == EUse::None || Primitive.NumSlots == 0)
			{
				continue;
			}

			const TConstArrayView<FSkinningCacheInstances::FInstance> PrimitiveInstances = Instances.GetInstances(Primitive.Instances);
			PrimitiveDemand.bHasInstances = !PrimitiveInstances.IsEmpty();

			const bool bRequestsRaster = Primitive.IsSkinnedForRaster();
			const bool bIsSingleMesh = (Primitive.MeshKind == EMeshKind::Single);
			const bool bHasPoseUpdate = (Packet.PoseUpdates[Primitive.Handle] != EPoseUpdate::None);

#if RHI_RAYTRACING
			const bool bRequestsRayTracing = Primitive.IsSkinnedForRayTracing();
			FRayTracingSlotDemand RayTracingSlotDemand;
			bool bHasRayTracingPriority = false;

			if (bRequestsRayTracing)
			{
				RayTracingSlotDemand = Demand.AddRayTracingSlots(Primitive);
			}
#endif

			for (const FSkinningCacheInstances::FInstance& Instance : PrimitiveInstances)
			{
				if (Instance.Slot >= Primitive.NumSlots)
				{
					PrimitiveDemand.bHasValidSlots = false;
					continue;
				}

				const uint32 Slot = Instance.Slot;
				const int32 InstanceLOD = int32(Instance.LODIndex);

				const bool bRequestsRasterEntry = bRequestsRaster && Primitive.Raster.IsCachedLOD(InstanceLOD);
				const FLODTable* LODTable = bRequestsRasterEntry ? FindLODTable(Primitive, InstanceLOD) : nullptr;
				PrimitiveDemand.bHasAllTables &= (!bRequestsRasterEntry || LODTable != nullptr);

				if (LODTable)
				{
					PrimitiveDemand.bHasBlockedEntries |= LODTable->RasterEntries.IsAllocationBlocked();

					FTableDemand& TableDemand = Demand.FindOrAddTable(*LODTable);
					TableDemand.Read[Slot] = true;
					TableDemand.Raster[Slot] = true;
					TableDemand.Priorities[Slot] = FMath::Max(TableDemand.Priorities[Slot], Instance.ScreenRadiusSquared);

					if (bIsSingleMesh && bHasPoseUpdate)
					{
						TableDemand.Skinned[Slot] = true;
					}

					if (!bIsSingleMesh && Instance.bIsVisible)
					{
						TableDemand.Animated[Slot] = true;
					}
				}

#if RHI_RAYTRACING
				if (bRequestsRayTracing)
				{
					// Single meshes skip instance selection (no ray traced view radii): their update's screen radius ranks them.
					const float RayTracingPriority = bIsSingleMesh ? Instance.ScreenRadiusSquared : Instance.RayTracingRadiusSquared;
					RayTracingSlotDemand.Priorities[Slot] = FMath::Max(RayTracingSlotDemand.Priorities[Slot], RayTracingPriority);
					RayTracingSlotDemand.RasterLODs[Slot] = int8(FMath::Min(int32(RayTracingSlotDemand.RasterLODs[Slot]), InstanceLOD));
					bHasRayTracingPriority |= (RayTracingPriority > 0.0f);
				}
#endif
			}

#if RHI_RAYTRACING
			if (bRequestsRayTracing)
			{
				const bool bNearRayTracedView = PrimitiveDemand.bHasInstances
					&& (bIsSingleMesh || !Instances.HasViews() || bHasRayTracingPriority);

				uint32& NumPlansSinceRelevant = Primitive.RayTracing.NumPlansSinceRelevant;
				NumPlansSinceRelevant = bNearRayTracedView ? 0 : FMath::Min(NumPlansSinceRelevant + 1, RelevancePlans + 1);
			}
#endif
		}

		BudgetOrder.Append(OptionalPrimitives);
	}

	// =========================================================================
	// Phase 4: Budget
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Budget);

		// Raster: in budget order.
		{
			const bool bInstancedRasterEnabled = UE::SkinningCache::IsRasterCacheActive();
			const uint64 RasterBudgetBytes = GetBudgetBytes(GSkinningCacheRasterBudgetMB);
			uint64 RasterBytes = 0;

			RasterStats.BudgetBytes = RasterBudgetBytes;

			TArray<Budget::FRasterEntryCandidate, SceneRenderingAllocator> Candidates;

			for (FPrimitive* PrimitivePtr : BudgetOrder)
			{
				FPrimitive& Primitive = *PrimitivePtr;
				FPrimitiveDemand& PrimitiveDemand = Demand.GetPrimitive(Primitive.Handle);

				if (!Primitive.IsSkinnedForRaster() || !PrimitiveDemand.bHasInstances)
				{
					PrimitiveDemand.SetDrawMode(Primitive, Primitive.bRequired ? EDrawMode::Cache : EDrawMode::Inline);
					Demand.ClearRaster(EnumerateLODTables(Primitive));
					continue;
				}

				++RasterStats.CandidatePrimitives;

				uint64 DemandedBytes = 0;
				for (FLODTable& LODTable : EnumerateLODTables(Primitive))
				{
					const FTableDemand* TableDemand = Demand.FindTable(LODTable.Handle);
					const uint64 NumDemandedSlots = TableDemand ? uint64(TableDemand->Raster.CountSetBits()) : 0;
					DemandedBytes += NumDemandedSlots * LODTable.RasterEntries.GetNumEntryBytes();
				}

				const bool bFits = (RasterBytes + DemandedBytes <= RasterBudgetBytes);

				// Single meshes opt in through their own eligibility, not the instanced switches.
				const Budget::FRasterDraw RasterDraw = Budget::SelectRasterDraw(
				{
					  .bIsRequired = Primitive.bRequired
					, .bFitsBudget = bFits
					, .bIsCacheEnabled = (Primitive.MeshKind == EMeshKind::Single) || bInstancedRasterEnabled
					, .bHasValidSlots = PrimitiveDemand.bHasValidSlots
					, .bHasAllTables = PrimitiveDemand.bHasAllTables
					, .bHasBlockedEntries = PrimitiveDemand.bHasBlockedEntries
				});
				const bool bProbesEntries = RasterDraw.bProbesEntries;

				RasterStats.RejectedPrimitives += RasterDraw.bIsRejected ? 1 : 0;
				PrimitiveDemand.SetDrawMode(Primitive, RasterDraw.bUsesCache ? EDrawMode::Cache : EDrawMode::Inline);

				if (!PrimitiveDemand.bDrawsReadEntries && !bProbesEntries)
				{
					Demand.ClearRaster(EnumerateLODTables(Primitive));
					continue;
				}

				// Required primitives over budget keep their highest priority entries; the rest draw the reference pose.
				if (Primitive.bRequired && !bFits)
				{
					Candidates.Reset();

					for (FLODTable& LODTable : EnumerateLODTables(Primitive))
					{
						const FTableDemand* TableDemand = Demand.FindTable(LODTable.Handle);
						if (!TableDemand)
						{
							continue;
						}

						const uint32 NumEntryBytes = LODTable.RasterEntries.GetNumEntryBytes();

						for (const uint32 Slot : EnumerateSetBits(TableDemand->Raster))
						{
							Candidates.Add(
							{
								  .Priority = TableDemand->Priorities[Slot]
								, .Size = NumEntryBytes
								, .Slot = Slot
								, .LODIndex = uint16(LODTable.LODIndex)
							});
						}
					}

					const uint64 AvailableBytes = (RasterBudgetBytes > RasterBytes) ? (RasterBudgetBytes - RasterBytes) : 0;
					const int32 NumAdmitted = Budget::SelectRasterEntries(Candidates, AvailableBytes);

					DemandedBytes = 0;
					for (int32 CandidateIndex = 0; CandidateIndex < Candidates.Num(); ++CandidateIndex)
					{
						const Budget::FRasterEntryCandidate& Candidate = Candidates[CandidateIndex];
						const bool bAdmitted = (CandidateIndex < NumAdmitted);

						Demand.FindTable(Primitive.LODTablesByLOD[Candidate.LODIndex])->Raster[Candidate.Slot] = bAdmitted;
						DemandedBytes += bAdmitted ? Candidate.Size : 0;
					}

					RasterStats.ReferencePoseEntries += (Candidates.Num() - NumAdmitted);
				}

				// Draws reading entries this frame get all of them, also when switching to inline: such a frame may go over budget.
				RasterBytes += (PrimitiveDemand.DrawMode == EDrawMode::Cache || bProbesEntries) ? DemandedBytes : 0;
				RasterStats.CachedPrimitives += (PrimitiveDemand.DrawMode == EDrawMode::Cache) ? 1 : 0;
			}

			RasterStats.EntryBytes = RasterBytes;
			RasterStats.AdjacencyBytes = Packet.Adjacencies ? Packet.Adjacencies->GetAllocatedBytes() : 0;
		}

#if RHI_RAYTRACING
		// Ray tracing: active slots of relevant primitives, closest first; each slot's cost per LOD is its BLAS plus an entry raster does not
		// keep anyway.
		{
			const uint64 RayTracingBudgetBytes = GetBudgetBytes(GSkinningCacheRayTracingBudgetMB);

			TArray<Budget::FRayTracingCandidate, SceneRenderingAllocator> Candidates;
			TArray<uint32, SceneRenderingAllocator> CandidateSlotIndices;

			// Reserved for every slot: candidates keep views into it.
			TArray<uint64, SceneRenderingAllocator> CandidateCosts;
			CandidateCosts.Reserve(Demand.GetMaxRayTracingCosts());

			for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
			{
				FPrimitive& Primitive = *PrimitivePtr;

				if (!Primitive.IsSkinnedForRayTracing() || Primitive.RayTracing.NumPlansSinceRelevant > RelevancePlans)
				{
					continue;
				}

				const FRayTracingSlotDemand RayTracingSlotDemand = Demand.GetRayTracingSlots(Primitive);
				const uint32 FirstRayTracingSlot = Demand.GetPrimitive(Primitive.Handle).FirstRayTracingSlot;
				const bool bSharesRasterEntries = Primitive.RayTracing.bSharesRasterEntries;
				const int32 NumLODs = Primitive.MaxLOD + 1;

				for (const uint32 Slot : EnumerateSetBits(Primitive.RayTracing.ProviderActiveSlots))
				{
					const int32 FirstCost = CandidateCosts.Num();
					check(FirstCost + NumLODs <= CandidateCosts.Max());
					CandidateCosts.AddZeroed(NumLODs);
					const TArrayView<uint64> CostByLOD = MakeArrayView(CandidateCosts).Slice(FirstCost, NumLODs);

					for (FLODTable& LODTable : EnumerateLODTables(Primitive))
					{
						if (!LODTable.RayTracing)
						{
							continue;
						}

						const FTableDemand* TableDemand = Demand.FindTable(LODTable.Handle);
						const bool bEntryKeptForRaster = bSharesRasterEntries && TableDemand && TableDemand->Raster.IsValidIndex(int32(Slot)) && TableDemand->Raster[Slot];
						const uint32 NumEntryBytes = LODTable.GetRayTracedEntries(bSharesRasterEntries).GetNumEntryBytes();

						CostByLOD[LODTable.LODIndex] = LODTable.RayTracingBLASBytesPerSlot + (bEntryKeptForRaster ? 0 : NumEntryBytes);
					}

					const int32 RasterLOD = Primitive.SelectableLODs.Clamp(RayTracingSlotDemand.RasterLODs[Slot]);

					const int32 DesiredLOD = LODSelection::SelectRayTracingLOD(
						RasterLOD,
						RayTracingLODBias,
						Primitive.MeshObject->RayTracingMinLOD,
						Primitive.SelectableLODs.Min,
						NumLODs);

					Candidates.Add(
					{
						  .CostByLOD = CostByLOD
						, .Priority = RayTracingSlotDemand.Priorities[Slot]
						, .DesiredLOD = DesiredLOD
						, .MaxLOD = Primitive.MaxLOD
					});

					CandidateSlotIndices.Add(FirstRayTracingSlot + Slot);
				}
			}

			TArray<int32, SceneRenderingAllocator> AdmittedLODs;
			AdmittedLODs.SetNumUninitialized(Candidates.Num());

			RayTracingStats.AdmittedBytes = Budget::AdmitRayTracingSlots(Candidates, RayTracingBudgetBytes, AdmittedLODs);
			RayTracingStats.BudgetBytes = RayTracingBudgetBytes;

#if !UE_BUILD_SHIPPING
			if (GSkinningCacheRayTracingDebugForceOverBudget)
			{
				for (int32& AdmittedLOD : AdmittedLODs)
				{
					AdmittedLOD = INDEX_NONE;
				}

				RayTracingStats.AdmittedBytes = 0;
			}
#endif

			const TArrayView<int8> SlotAdmittedLODs = Demand.GetRayTracingSlotAdmittedLODs();
			for (int32 CandidateIndex = 0; CandidateIndex < CandidateSlotIndices.Num(); ++CandidateIndex)
			{
				const int32 AdmittedLOD = AdmittedLODs[CandidateIndex];

				SlotAdmittedLODs[CandidateSlotIndices[CandidateIndex]] = int8(AdmittedLOD);
				RayTracingStats.AdmittedSlots += (AdmittedLOD != INDEX_NONE) ? 1 : 0;
			}

			RayTracingStats.OverBudgetSlots = Candidates.Num() - RayTracingStats.AdmittedSlots;
		}
#endif
	}

	// =========================================================================
	// Phase 5: Allocate
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Allocate);

#if RHI_RAYTRACING
		// Ray tracing entries: each slot's admitted LOD.
		for (const TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			const FPrimitive& Primitive = *PrimitivePtr;
			if (!Primitive.IsSkinnedForRayTracing())
			{
				continue;
			}

			const TConstArrayView<int8> AdmittedLODs = Demand.GetRayTracingSlots(Primitive).AdmittedLODs;
			for (uint32 Slot = 0; Slot < Primitive.NumSlots; ++Slot)
			{
				const FLODTable* LODTable = FindLODTable(Primitive, AdmittedLODs[Slot]);
				if (LODTable && LODTable->RayTracing)
				{
					Demand.FindOrAddTable(*LODTable).RayTracing[Slot] = true;
				}
			}
		}
#endif

		// Tables that held entries last plan release the ones no longer demanded, and their BLASes (also after compaction emptied them).
		for (const int32 LODTableHandle : LODTablesWithEntries)
		{
			if (LODTables.IsValidIndex(LODTableHandle))
			{
				Demand.FindOrAddTable(*LODTables[LODTableHandle]);
			}
		}

		LODTablesWithEntries.Reset();
		bool bAnyMissing = false;

		// Slot tables match the decision; BLASes cover the ray traced entries.
		for (FTableDemand& TableDemand : Demand.GetTables())
		{
			FLODTable& LODTable = *LODTables[TableDemand.LODTableHandle];

			check(LODTable.PrimitiveHandle != INDEX_NONE);

#if RHI_RAYTRACING
			const bool bSharesRasterEntries = Primitives[LODTable.PrimitiveHandle]->RayTracing.bSharesRasterEntries;
			if (bSharesRasterEntries)
			{
				TableDemand.Raster.CombineWithBitwiseOR(TableDemand.RayTracing, EBitwiseOperatorFlags::MaintainSize);
				TableDemand.Animated.CombineWithBitwiseOR(TableDemand.RayTracing, EBitwiseOperatorFlags::MaintainSize);
			}
#endif

			LODTable.RasterEntries.Apply(RHICmdList, TableDemand.Raster, *Storage, Releases);
			bAnyMissing |= LODTable.RasterEntries.HasMissingAllocations();

#if RHI_RAYTRACING
			FRayTracingEntries* RayTracing = LODTable.RayTracing.Get();
			if (RayTracing && !bSharesRasterEntries)
			{
				RayTracing->Entries.Apply(RHICmdList, TableDemand.RayTracing, *Storage, Releases);
				bAnyMissing |= RayTracing->Entries.HasMissingAllocations();
			}
#endif

			if (LODTable.HasEntries())
			{
				LODTablesWithEntries.Add(LODTable.Handle);
			}

#if RHI_RAYTRACING
			if (!RayTracing)
			{
				continue;
			}

			// BLASes: released when no longer ray traced or their entry moved, created for ray traced entries without one.
			const FSlotTable& Entries = LODTable.GetRayTracedEntries(bSharesRasterEntries);
			const uint32 NumPoseBytes = LODTable.NumPoseBytes;

			for (uint32 Slot = 0; Slot < uint32(RayTracing->Slots.Num()); ++Slot)
			{
				FRayTracingSlotGeometry& SlotGeometry = RayTracing->Slots[Slot];
				const FSlotTable::FEntry& Entry = Entries[Slot];

				const bool bRayTraced = TableDemand.RayTracing[Slot] && Entry.IsActive();
				const uint32 EntryOffset = Entry.Block.Offset;

				// Raster entries hold two poses; ray tracing entries hold one. A moved entry's BLAS would make hit shading read the freed block.
				const bool bAtSecondPose = bSharesRasterEntries && (SlotGeometry.VertexOffset == EntryOffset + NumPoseBytes);
				const bool bEntryMoved = (SlotGeometry.VertexOffset != EntryOffset) && !bAtSecondPose;

				if (SlotGeometry.Geometry != INDEX_NONE && (!bRayTraced || bEntryMoved))
				{
					ReleaseGeometry(*RayTracing, Slot);
				}

				if (!bRayTraced || SlotGeometry.Geometry != INDEX_NONE)
				{
					continue;
				}

				SlotGeometry.VertexOffset = Layout::GetCurrentPoseOffset(Entry, NumPoseBytes);
				SlotGeometry.Geometry = RayTracing->Geometries.Create(
					RHICmdList,
					LODTable.RayTracingGeometryTemplate,
					Storage->GetBuffer(),
					SlotGeometry.VertexOffset,
					LODTable.LODIndex,
					Slot);

				const bool bCreated = (SlotGeometry.Geometry != INDEX_NONE);
				SlotGeometry.State = bCreated ? EBLASState::Unbuilt : EBLASState::None;
				bAnyMissing |= !bCreated;
			}
#endif
		}

		if (bAnyMissing && !bReportedAllocationFailure)
		{
			bReportedAllocationFailure = true;
			UE_LOGF(LogRenderer, Warning, "Skinning cache: failed to allocate vertex storage or a BLAS; affected instances draw inline or the reference pose and trace static geometry. Storage is retried with a backoff of up to %u plans, BLASes next plan.", FSlotTable::MaxActivationBackoff);
		}
	}

	// =========================================================================
	// Phase 6: Emit
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Emit);

		if (VertexStreams)
		{
			Packet.RemovedMeshViewTables = VertexStreams->TakeRemovedMeshViewTables();
		}

		int32 NumRestartedEntries = 0;

		TArray<Dispatch::FSlotWriteRange, SceneRenderingAllocator> SlotWriteRanges;

		const auto AdvanceEntries = [&Packet, &RasterStats, &NumRestartedEntries, &SlotWriteRanges](
			FSlotTable& Entries,
			int32 SourceHandle,
			const Layout::FSlotWrite& TableSlotWrite,
			Dispatch::EEntryKind EntryKind,
			const TBitArray<SceneRenderingBitArrayAllocator>& PoseChangedSlots,
			const TBitArray<SceneRenderingBitArrayAllocator>& AnimatedSlots,
			EPoseUpdate PoseUpdate,
			const TBitArray<SceneRenderingBitArrayAllocator>* RasterStatsSlots)
		{
			const uint32 FirstSlotWrite = Layout::GetNumSlotWrites(Packet.SlotWrites);
			const bool bHasPreviousPositions = (EntryKind != Dispatch::EEntryKind::RayTracing);
			const bool bReadsGatheredTransforms = (TableSlotWrite.BoneTransformOffset != SKINNING_CACHE_SCENE_BONE_TRANSFORMS);
			const bool bHasDynamicMeshBounds = (TableSlotWrite.DynamicMeshBoundsSlot != SKINNING_NO_DYNAMIC_MESH_BOUNDS);

			for (uint32 Slot = 0; Slot < Entries.GetNumSlots(); ++Slot)
			{
				FSlotTable::FEntry& Entry = Entries[Slot];
				if (!Entry.IsActive())
				{
					if (bHasDynamicMeshBounds)
					{
						Packet.DynamicMeshBoundsAllocator.Clear(TableSlotWrite.DynamicMeshBoundsSlot);
					}

					continue;
				}

				const Layout::FSlotWriteDecision Decision = Layout::SelectSlotWrite(Entry,
				{
					.bHasPreviousPositions = bHasPreviousPositions,
					.bPoseChanged = PoseChangedSlots[Slot],
					.bIsAnimated = AnimatedSlots[Slot],
					.bIsFirstPlanOfFrame = Packet.bIsFirstPlanOfFrame,
					.PoseUpdate = PoseUpdate
				});
				const bool bSkins = (Decision.Action == Layout::ESlotWriteAction::Skin);
				RasterStats.RepeatedSkins += Decision.bIsRepeatedSkin ? 1 : 0;

				if (RasterStatsSlots && (*RasterStatsSlots)[Slot])
				{
					++RasterStats.Entries;
					RasterStats.SkinnedEntries += bSkins ? 1 : 0;
					RasterStats.HeldEntries += bSkins ? 0 : 1;
				}

				if (Decision.Action != Layout::ESlotWriteAction::None)
				{
					NumRestartedEntries += (Decision.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS) != 0 ? 1 : 0;

					Layout::FSlotWrite SlotWrite = TableSlotWrite;
					SlotWrite.Slot = Slot;
					SlotWrite.Flags = Decision.SlotWriteFlags;
					SlotWrite.EntryOffset = Entry.Block.Offset;

					if (bHasDynamicMeshBounds && bSkins)
					{
						Packet.DynamicMeshBoundsAllocator.Clear(TableSlotWrite.DynamicMeshBoundsSlot);
					}
					else
					{
						SlotWrite.DynamicMeshBoundsSlot = SKINNING_NO_DYNAMIC_MESH_BOUNDS;
					}

					Layout::AppendSlotWrite(Packet.SlotWrites, SlotWrite);
				}

				Entry.CurrentPoseHalf = Decision.CurrentPoseHalf;
				Entry.bWasSkinnedLastPlan = Decision.bWasSkinnedLastPlan;
				Entry.bHasPose = true;
			}

			const uint32 NumSlotWrites = Layout::GetNumSlotWrites(Packet.SlotWrites) - FirstSlotWrite;
			if (NumSlotWrites > 0)
			{
				SlotWriteRanges.Add(
				{
					  .SourceHandle = SourceHandle
					, .FirstSlotWrite = FirstSlotWrite
					, .NumSlotWrites = NumSlotWrites
					, .EntryKind = EntryKind
					, .bReadsGatheredTransforms = bReadsGatheredTransforms
				});
			}
		};

		const auto GetBoneTransformOffset = [this, &Packet](const FPrimitive& Primitive, const FLODTable& LODTable)
		{
			if (!Primitive.IsBoneMapGatherRequired(LODTable.LODIndex))
			{
				return uint32(SKINNING_CACHE_SCENE_BONE_TRANSFORMS);
			}

			const TConstArrayView<FBoneIndexType> BoneMap = LODSources.GetBoneLayout(LODTable.SourceHandle).BoneMap;
			return GatherBoneTransforms(Packet.BoneTransforms, BoneMap, GetSkeletonBoneTransforms(*Primitive.MeshObject));
		};

		const RecomputeTangents::FAdjacencyRegistry* Adjacencies = Packet.Adjacencies;
		TArray<const RecomputeTangents::FAdjacency*, SceneRenderingAllocator> SourceAdjacencies;
		if (Adjacencies)
		{
			SourceAdjacencies.SetNumZeroed(LODSources.GetMaxIndex());
		}

#if RHI_RAYTRACING
		TArray<Budget::FBuildCandidate, SceneRenderingAllocator> BuildCandidates;
		RayTracingBuilds.Refits.Reset();
#endif

		for (const FTableDemand& TableDemand : Demand.GetTables())
		{
			FLODTable& LODTable = *LODTables[TableDemand.LODTableHandle];
			check(TableDemand.Read.Num() == int32(LODTable.RasterEntries.GetNumSlots()));

			check(LODTable.PrimitiveHandle != INDEX_NONE);
			const FPrimitive& Primitive = *Primitives[LODTable.PrimitiveHandle];
			const FPrimitiveDemand& PrimitiveDemand = Demand.GetPrimitive(LODTable.PrimitiveHandle);

			Layout::FSlotWrite TableSlotWrite =
			{
				  .PrimitiveIndex = uint32(Primitive.PrimitiveIndex)
				, .BoneTransformOffset = GetBoneTransformOffset(Primitive, LODTable)
			};

			if (Packet.DeformationInputs)
			{
				const UE::DeformationInputs::FMorphDeltaOffsets MorphDeltaOffsets = Packet.DeformationInputs->FindMorphDeltaOffsets(Primitive.PrimitiveIndex, LODTable.LODIndex);
				TableSlotWrite.MorphDeltaOffset = MorphDeltaOffsets.Current;
				TableSlotWrite.PreviousMorphDeltaOffset = MorphDeltaOffsets.Previous;
				TableSlotWrite.ClothSections = Packet.DeformationInputs->AppendClothSections(Primitive.PrimitiveIndex, LODTable.LODIndex, Packet.ClothSections);
			}

			const bool bHasDeformationInputs = (TableSlotWrite.MorphDeltaOffset != SKINNING_CACHE_NO_MORPH_DELTAS) || (TableSlotWrite.ClothSections != 0);
			const bool bStartsDeformationInputs = bHasDeformationInputs && !LODTable.bHasDeformationInputs;
			LODTable.bHasDeformationInputs = bHasDeformationInputs;

			// Raster entries. Raster stats count only the entries drawing instances read.
			{
				const TBitArray<SceneRenderingBitArrayAllocator>* RasterStatsSlots = PrimitiveDemand.bDrawsReadEntries ? &TableDemand.Read : nullptr;

				const RecomputeTangents::FLODAdjacency LODAdjacency = Adjacencies ? Adjacencies->FindAdjacency(Primitive.PrimitiveIndex, LODTable.LODIndex) : RecomputeTangents::FLODAdjacency{};
				const bool bRecomputesTangents = LODAdjacency.Adjacency != nullptr;
				const bool bIsMissingAdjacency = LODAdjacency.bIsRecomputed && !bRecomputesTangents;
				if (!ensureMsgf(!bIsMissingAdjacency, TEXT("Skinning cache: LOD %d recomputes tangents but has no adjacency; its entries keep skinned tangents."), LODTable.LODIndex))
				{
					++RasterStats.MissingAdjacencies;
				}

				if (bRecomputesTangents)
				{
					SourceAdjacencies[LODTable.SourceHandle] = LODAdjacency.Adjacency;
				}

				const Dispatch::EEntryKind RasterEntryKind = bRecomputesTangents ? Dispatch::EEntryKind::RasterWithRecomputedTangents : Dispatch::EEntryKind::Raster;
				LODTable.RecomputeMode = bRecomputesTangents ? Adjacencies->GetConfig().Mode : RecomputeTangents::EMode::Off;
				Layout::FSlotWrite RasterSlotWrite = TableSlotWrite;
				RasterSlotWrite.DynamicMeshBoundsSlot = Primitive.Raster.DynamicMeshBounds.GetSlot(LODTable.LODIndex);

				AdvanceEntries(LODTable.RasterEntries, LODTable.SourceHandle, RasterSlotWrite, RasterEntryKind, TableDemand.Skinned, TableDemand.Animated, Packet.PoseUpdates[Primitive.Handle], RasterStatsSlots);

				if (VertexStreams && LODTable.RasterEntries.GetNumSlots() == 1)
				{
					VertexStreams->AddUpdate(LODTable.Handle, LODTable.RasterEntries[0], LODTable.NumPoseBytes, Packet.StreamSlotUpdates);
				}
			}

#if RHI_RAYTRACING
			FRayTracingEntries* RayTracing = LODTable.RayTracing.Get();
			if (!RayTracing)
			{
				continue;
			}

			const bool bSharesRasterEntries = Primitive.RayTracing.bSharesRasterEntries;

			// Own ray tracing entries exist only while ray traced, so every active one is animated.
			if (!bSharesRasterEntries)
			{
				AdvanceEntries(RayTracing->Entries, LODTable.SourceHandle, TableSlotWrite, Dispatch::EEntryKind::RayTracing, TableDemand.Skinned, TableDemand.RayTracing, Packet.PoseUpdates[Primitive.Handle], nullptr);
			}

			const TArrayView<float> SlotPriorities = Demand.GetRayTracingSlots(Primitive).Priorities;

			// BLASes: built ones refit at the entry's new pose, unbuilt ones become initial build candidates.
			const FSlotTable& RayTracedEntries = LODTable.GetRayTracedEntries(bSharesRasterEntries);
			const uint32 NumPoseBytes = LODTable.NumPoseBytes;

			for (int32 Slot = 0; Slot < RayTracing->Slots.Num(); ++Slot)
			{
				FRayTracingSlotGeometry& SlotGeometry = RayTracing->Slots[Slot];
				const bool bHasGeometry = (SlotGeometry.Geometry != INDEX_NONE);

				if (bHasGeometry)
				{
					FRayTracingGeometry& Geometry = RayTracing->Geometries.Get(SlotGeometry.Geometry);

					SlotGeometry.VertexOffset = Layout::GetCurrentPoseOffset(RayTracedEntries[Slot], NumPoseBytes);

					if (SlotGeometry.State == EBLASState::Built && bStartsDeformationInputs)
					{
						SlotGeometry.State = EBLASState::Unbuilt;
					}

					if (SlotGeometry.State == EBLASState::Built)
					{
						const bool bRequiresUpdate = true;
						Geometry.SetRequiresUpdate(bRequiresUpdate);
						RayTracingBuilds.Refits.Add({ .LODTableIndex = LODTable.Handle, .Slot = uint32(Slot) });
					}
				}

				if (SlotGeometry.State == EBLASState::Unbuilt)
				{
					BuildCandidates.Add(
					{
						  .Ref = { .LODTableIndex = LODTable.Handle, .Slot = uint32(Slot) }
						, .Priority = SlotPriorities.IsValidIndex(Slot) ? SlotPriorities[Slot] : 0.0f
						, .NumTriangles = LODTable.RayTracingTrianglesPerSlot
					});
				}

				RayTracingStats.ActiveSlots += bHasGeometry ? 1 : 0;
				RayTracingStats.SharedSlots += (bHasGeometry && bSharesRasterEntries) ? 1 : 0;
				RayTracingStats.BuiltSlots += (SlotGeometry.State == EBLASState::Built) ? 1 : 0;
			}

			RayTracingStats.VertexBytes += uint64(RayTracing->Entries.GetNumActive()) * RayTracing->Entries.GetNumEntryBytes();
			RayTracingStats.BLASBytes += RayTracing->Geometries.GetBytes();
#endif
		}

		CSV_CUSTOM_STAT(SkinningRasterCache, RestartedEntries, NumRestartedEntries, ECsvCustomStatOp::Set);

		// Slot write dispatches: one per source, entry kind and bone transforms.
		{
			TArray<Dispatch::FSlotWriteRange, SceneRenderingAllocator> SlotWriteGroups;
			Dispatch::GroupSlotWriteRanges(SlotWriteRanges, Packet.SlotWrites, SKINNING_CACHE_NUM_SLOT_WRITE_WORDS, SlotWriteGroups);

			Packet.SlotWriteDispatches.Reserve(SlotWriteGroups.Num());
			for (const Dispatch::FSlotWriteRange& Group : SlotWriteGroups)
			{
				const FLODSource& Source = LODSources[Group.SourceHandle];

				const TConstArrayView<FSkinSpan> Spans = LODSources.GetBoneLayout(Group.SourceHandle).Spans;

				Packet.SlotWriteDispatches.Add(
				{
					  .Source = Source
					, .FirstSlotWrite = Group.FirstSlotWrite
					, .NumSlotWrites = Group.NumSlotWrites
					, .FirstSkinSpan = uint32(Packet.SkinSpans.Num())
					, .NumSkinSpans = uint32(Spans.Num())
					, .bHasPreviousPositions = (Group.EntryKind != Dispatch::EEntryKind::RayTracing)
					, .bReadsGatheredTransforms = Group.bReadsGatheredTransforms
				});

				Packet.SkinSpans.Append(Spans);

				if (Group.EntryKind != Dispatch::EEntryKind::RasterWithRecomputedTangents)
				{
					continue;
				}

				const RecomputeTangents::FSource& RecomputeSource = LODSources.GetRecomputeTangents(Group.SourceHandle);
				const RecomputeTangents::FAdjacencyRef Adjacency = SourceAdjacencies[Group.SourceHandle];
				const RecomputeTangents::FConfig& RecomputeConfig = Adjacencies->GetConfig();

				for (const RecomputeTangents::FSection& Section : RecomputeSource.Sections)
				{
					if (!RecomputeTangents::IsSectionRecomputed(RecomputeConfig.Mode, Section))
					{
						continue;
					}

					Packet.GatherDispatches.Add(
					{
						  .Adjacency = Adjacency
						, .Indices = RecomputeSource.Indices
						, .TexCoords = RecomputeSource.TexCoords
						, .Colors = RecomputeSource.Colors
						, .SourceTangents = Source.Tangents
						, .Section = Section
						, .FirstSlotWrite = Group.FirstSlotWrite
						, .NumSlotWrites = Group.NumSlotWrites
						, .NumVertices = Source.NumVertices
						, .NumPoseBytes = Source.NumPoseBytes
						, .NumTexCoords = RecomputeSource.NumTexCoords
						, .bHasHighPrecisionTangents = Source.bHasHighPrecisionTangents
						, .bMergesDuplicates = RecomputeConfig.bUsesDuplicatedVertices && Section.bHasDuplicatedVertices
					});
				}
			}
		}

#if RHI_RAYTRACING
		// Initial builds: highest priority first under the triangle cap.
		{
			const uint64 MaxInitialBuildTriangles = bCompactsStorage ? 0 : uint64(FMath::Max(GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame, 0));
			Budget::SelectRayTracingInitialBuilds(BuildCandidates, MaxInitialBuildTriangles, RayTracingBuilds.Initial);
			bHasUnselectedBuilds = (RayTracingBuilds.Initial.Num() < BuildCandidates.Num());

			for (const FSlotRef& Ref : RayTracingBuilds.Initial)
			{
				LODTables[Ref.LODTableIndex]->RayTracing->Slots[Ref.Slot].State = EBLASState::Pending;
			}
		}
#endif
	}

	// =========================================================================
	// Phase 7: Publish
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Publish);

		const int32 NumPendingVertexFactoryChanges = VertexFactoryChanges.Num();

		// Per primitive: the ray traced view, the draw mode switch, and the instance state words
		// (LOD and the entry draws read; the reference pose without one).
		for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			const FPrimitiveDemand& PrimitiveDemand = Demand.GetPrimitive(Primitive.Handle);

#if RHI_RAYTRACING
			if (Primitive.IsSkinnedForRayTracing())
			{
				const int32 NumUnbuiltAdmittedSlots = PublishRayTracingView(Primitive, Demand.GetRayTracingSlots(Primitive).AdmittedLODs);
				RayTracingStats.UnbuiltWithinBudget += bHasUnselectedBuilds ? 0 : NumUnbuiltAdmittedSlots;
				RayTracingStats.FallbackInstances += Primitive.RayTracing.StaticPoseInstanceIndices.Num();

				const bool bHasView = Primitive.RayTracing.HasSlotGroups(Primitive.NumSlots);
				RayTracingStats.MissingViews += bHasView ? 0 : 1;
			}
#endif

			if (PrimitiveDemand.DrawMode != Primitive.Raster.DrawMode)
			{
				VertexFactoryChanges.Add(
				{
					  .MeshObject = Primitive.MeshObject
					, .PrimitiveIndex = Primitive.PrimitiveIndex
					, .DynamicMeshBoundsIndex = Primitive.Raster.DynamicMeshBounds.GetMeshBoundsIndex()
					, .bUseRasterSkinningCache = (PrimitiveDemand.DrawMode == EDrawMode::Cache)
				});
			}

			const bool bDrawsReadEntries = PrimitiveDemand.bDrawsReadEntries;
			Primitive.Raster.DrawMode = PrimitiveDemand.DrawMode;
			Primitive.Raster.bDrawsReadEntries = bDrawsReadEntries;

			if (!Primitive.IsSkinnedForRaster())
			{
				Instances.UnpublishStates(Primitive.PrimitiveIndex);
				continue;
			}

			if (bDrawsReadEntries && PrimitiveDemand.DrawMode == EDrawMode::Cache)
			{
				RasterStats.CachedInstances += Primitive.Instances.NumInstances;
			}

			const TConstArrayView<FSkinningCacheInstances::FInstance> PrimitiveInstances = Instances.GetInstances(Primitive.Instances);
			const TArrayView<uint32> StateWords = Instances.PublishStates(Primitive.PrimitiveIndex, Primitive.Instances, GetSceneInstances(Primitive.PrimitiveIndex));

			for (int32 InstanceIndex = 0; InstanceIndex < PrimitiveInstances.Num(); ++InstanceIndex)
			{
				const FSkinningCacheInstances::FInstance& Instance = PrimitiveInstances[InstanceIndex];
				const int32 InstanceLOD = int32(Instance.LODIndex);
				const bool bReadsEntry = bDrawsReadEntries && (Instance.Slot < Primitive.NumSlots) && Primitive.Raster.IsCachedLOD(InstanceLOD);
				const FLODTable* LODTable = bReadsEntry ? FindLODTable(Primitive, InstanceLOD) : nullptr;

				uint32 EntryBits = SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK;
				if (LODTable)
				{
					EntryBits = Layout::GetInstanceStateEntryBits(LODTable->RasterEntries[Instance.Slot]);
				}

				StateWords[InstanceIndex] = FSkinningCacheInstances::PackState(Instance.LODIndex) | EntryBits;
			}
		}

		CSV_CUSTOM_STAT(SkinningRasterCache, DrawRebuilds, VertexFactoryChanges.Num() - NumPendingVertexFactoryChanges, ECsvCustomStatOp::Accumulate);
	}

	// The committed size is the last resolved commit (the previous frame's): this frame's commit resolves when the graph compiles.
	CurrentStats.StorageUsedBytes = Storage->GetUsedBytes();
	CurrentStats.StorageCommittedBytes = Storage->GetCommittedBytes();
	ReportFrameStats();

#if !UE_BUILD_SHIPPING
	if (GSkinningCacheAudit)
	{
		Audit();
	}
#endif
}

#if RHI_RAYTRACING
UE::SkinningCache::EBLASState FSkinningCache::GetBLASState(const FPrimitive& Primitive, int32 LODIndex, uint32 Slot) const
{
	using UE::SkinningCache::EBLASState;

	const FLODTable* LODTable = FindLODTable(Primitive, LODIndex);
	if (!LODTable || !LODTable->RayTracing || !LODTable->RayTracing->Slots.IsValidIndex(int32(Slot)))
	{
		return EBLASState::None;
	}

	return LODTable->RayTracing->Slots[Slot].State;
}

int32 FSkinningCache::PublishRayTracingView(FPrimitive& Primitive, TConstArrayView<int8> AdmittedLODs)
{
	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	int32 NumUnbuiltAdmittedSlots = 0;

	for (uint32 Slot = 0; Slot < Primitive.NumSlots; ++Slot)
	{
		const int32 AdmittedLOD = AdmittedLODs[Slot];
		const EBLASState AdmittedState = GetBLASState(Primitive, AdmittedLOD, Slot);
		NumUnbuiltAdmittedSlots += (AdmittedState == EBLASState::Unbuilt) ? 1 : 0;

		FSkinningRayTracingSlot& RayTracedSlot = Primitive.RayTracing.RayTracedSlots[Slot];
		RayTracedSlot = FSkinningRayTracingSlot();

		const FLODTable* RayTraced = IsRayTraceable(AdmittedState) ? FindLODTable(Primitive, AdmittedLOD) : nullptr;
		if (!RayTraced)
		{
			continue;
		}

		RayTracedSlot.Geometry = &RayTraced->RayTracing->Geometries.Get(RayTraced->RayTracing->Slots[Slot].Geometry);
		RayTracedSlot.VertexFactoryUniformBuffer = RayTraced->RayTracingUniformBuffer.GetReference();
		RayTracedSlot.LODIndex = AdmittedLOD;
	}

	Primitive.RayTracing.StaticPoseInstanceIndices.Reset();

	if (!Primitive.RayTracing.HasSlotGroups(Primitive.NumSlots))
	{
		return NumUnbuiltAdmittedSlots;
	}

	const uint32 InvalidSlotGroup = FRayTracingState::GetInvalidSlotGroup(Primitive.NumSlots);
	for (uint32 Group = 0; Group <= InvalidSlotGroup; ++Group)
	{
		const TConstArrayView<uint32> GroupInstances = Primitive.RayTracing.GetGroupInstances(Group);
		const bool bRayTracesStaticPose = (Group == InvalidSlotGroup) || !Primitive.RayTracing.RayTracedSlots[Group].Geometry;

		if (!GroupInstances.IsEmpty() && bRayTracesStaticPose)
		{
			Primitive.RayTracing.StaticPoseInstanceIndices.Append(GroupInstances);
		}
	}

	return NumUnbuiltAdmittedSlots;
}
#endif

int32 FSkinningCache::AddLODTable(FRHICommandListBase& RHICmdList, const FPrimitive& Primitive, int32 LODIndex)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::AddLODTable);

	const FSkeletalMeshObject& MeshObject = *Primitive.MeshObject;

	// Instances share transforms across LODs, which only a unified bone map lays out the same way.
	const FSkeletalMeshRenderData& RenderData = MeshObject.GetSkeletalMeshRenderData();
	const bool bHasVertices = RenderData.LODRenderData.IsValidIndex(LODIndex) && RenderData.LODRenderData[LODIndex].GetNumVertices() > 0;
	const bool bHasTransformLayout = RenderData.HasUnifiedBoneMap() || (Primitive.MeshKind == UE::SkinningCache::EMeshKind::Single);

	if (!bHasVertices || !bHasTransformLayout)
	{
		return INDEX_NONE;
	}

	const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
	const uint64 MaxDispatchVertices = uint64(GRHIMaxDispatchThreadGroupsPerDimension.X) * UE::SkinningCache::SkinThreadGroupSize;

	if (uint64(LODData.GetNumVertices()) > MaxDispatchVertices)
	{
		return INDEX_NONE;
	}

	const bool bHasVertexStreams = HasVertexStreams(Primitive);
	TOptional<FSkinnedGeometryVertexFactory::FStreamSlots> StreamSlots = bHasVertexStreams ? MeshObject.GetSkinningCacheStreamSlots(LODIndex) : TOptional<FSkinnedGeometryVertexFactory::FStreamSlots>();
	if (bHasVertexStreams && !StreamSlots.IsSet())
	{
		return INDEX_NONE;
	}

	const FSkinWeightVertexBufferInfo SkinWeights = MeshObject.GetSkinWeightVertexBuffer_RenderThread(LODIndex);
	const UE::SkinningCache::FLODSourceKey SourceKey = UE::SkinningCache::MakeLODSourceKey(LODData, SkinWeights);
	int32 SourceHandle = LODSources.AddReference(SourceKey);

	if (SourceHandle == INDEX_NONE)
	{
		// Buffers not ready yet: the next plan tries again.
		UE::SkinningCache::FLODSource Source;
		if (!Source.Init(RHICmdList, LODData, SkinWeights))
		{
			return INDEX_NONE;
		}

		SourceHandle = LODSources.Add(SourceKey, MoveTemp(Source), UE::SkinningCache::MakeBoneLayout(LODData.RenderSections, RenderData.GetUnifiedBoneMap(), uint32(LODData.GetNumVertices())), UE::SkinningCache::RecomputeTangents::MakeSource(LODData));
	}

	TUniquePtr<FLODTable> NewLODTable = MakeUnique<FLODTable>(LODSources[SourceHandle].NumPoseBytes);
	NewLODTable->SourceHandle = SourceHandle;
	NewLODTable->LODIndex = LODIndex;
	NewLODTable->PrimitiveHandle = Primitive.Handle;
	NewLODTable->RasterEntries.SetNumSlots(Primitive.NumSlots, *Storage, Releases);

#if RHI_RAYTRACING
	NewLODTable->bRayTracingPending = IsRayTracingEnabled() && RenderData.bSupportRayTracing;
#endif

	const int32 LODTableHandle = LODTables.Add(MoveTemp(NewLODTable));
	LODTables[LODTableHandle]->Handle = LODTableHandle;

	if (StreamSlots.IsSet() && StreamSlots->Positions)
	{
		AddVertexStreams(LODTableHandle, MoveTemp(StreamSlots.GetValue()), LODData);
	}

	return LODTableHandle;
}

bool FSkinningCache::HasVertexStreams(const FPrimitive& Primitive) const
{
	return VertexStreams && (Primitive.MeshKind == UE::SkinningCache::EMeshKind::Single) && Primitive.IsSkinnedForRaster();
}

void FSkinningCache::AddVertexStreams(int32 LODTableHandle, FSkinnedGeometryVertexFactory::FStreamSlots&& StreamSlots, const FSkeletalMeshLODRenderData& LODData)
{
	const bool bHasHighPrecisionTangents = LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis();
	VertexStreams->AddLODTable(LODTableHandle, MoveTemp(StreamSlots), bHasHighPrecisionTangents);
}

#if RHI_RAYTRACING
bool FSkinningCache::InitLODTableRayTracing(FLODTable& LODTable, const FSkeletalMeshObject& MeshObject) const
{
	const int32 LODIndex = LODTable.LODIndex;
	const FSkeletalMeshRenderData& RenderData = MeshObject.GetSkeletalMeshRenderData();
	const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
	const FVertexFactory* VertexFactory = MeshObject.GetStaticSkinVertexFactory(LODIndex, 0, ESkinVertexFactoryMode::RayTracing);
	const FRawStaticIndexBuffer16or32Interface* IndexBuffer = LODData.MultiSizeIndexContainer.GetIndexBuffer();

	if (!VertexFactory || VertexFactory->GetType() != &FLocalVertexFactory::StaticType || !IndexBuffer)
	{
		return true;
	}

	const FLocalVertexFactory& LocalVertexFactory = *static_cast<const FLocalVertexFactory*>(VertexFactory);
	if (!LocalVertexFactory.IsInitialized() || !IndexBuffer->IndexBufferRHI)
	{
		return false;
	}

	FRayTracingGeometryInitializer& Initializer = LODTable.RayTracingGeometryTemplate;
	Initializer.IndexBuffer = IndexBuffer->IndexBufferRHI;
	Initializer.IndexBufferStride = LODData.MultiSizeIndexContainer.GetDataTypeSize();
	Initializer.GeometryType = RTGT_Triangles;
	Initializer.bFastBuild = true;
	Initializer.bAllowUpdate = true;
	Initializer.bAllowCompaction = false;
	Initializer.OwnerName = RenderData.OwnerName;

	// Hit shaders read the pose's tangents after its positions through the segment's vertex buffer view, which spans MaxVertices vertices:
	// the view covers the whole pose, and the vertices past the mesh's (tangent bytes) are never indexed.
	const uint32 NumPoseViewVertices = UE::SkinningCache::Layout::GetNumPoseViewVertices(LODTable.NumPoseBytes);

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
		return true;
	}

	LODTable.RayTracingTrianglesPerSlot = Initializer.TotalPrimitiveCount;

	// The size query needs vertex buffers; the source positions have the same count and format as the skinned ones.
	FRayTracingGeometryInitializer SizeInitializer = Initializer;
	for (FRayTracingGeometrySegment& Segment : SizeInitializer.Segments)
	{
		Segment.VertexBuffer = LODData.StaticVertexBuffers.PositionVertexBuffer.VertexBufferRHI;
		Segment.VertexBufferStride = sizeof(FVector3f);
		Segment.MaxVertices = LODData.GetNumVertices();
	}

	LODTable.RayTracingBLASBytesPerSlot = RHICalcRayTracingGeometrySize(SizeInitializer).ResultSize;

	FLocalVertexFactoryUniformShaderParameters UniformParameters;
	GetLocalVFUniformShaderParameters(UniformParameters, &LocalVertexFactory, 0, nullptr, 0, 0);
	UniformParameters.Flags |= UE::HLSL::PackSkinningCacheVertexFactoryFlags(LODTable.NumPoseBytes, LODSources[LODTable.SourceHandle].bHasHighPrecisionTangents);

	LODTable.RayTracingUniformBuffer = TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters>::CreateUniformBufferImmediate(UniformParameters, UniformBuffer_MultiFrame);

	return true;
}
#endif

#if !UE_BUILD_SHIPPING
void FSkinningCache::Audit() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Audit);

	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	TArray<FString> Errors;
	uint64 UsedBytes = 0;

	const auto AuditSlotTable = [&Errors, &UsedBytes](const FSlotTable& Entries, const TCHAR* Kind, int32 LODTableIndex)
	{
		TArray<FString> TableErrors;
		Entries.Validate(TableErrors);

		for (const FString& Error : TableErrors)
		{
			Errors.Add(FString::Printf(TEXT("LOD table %d %s: %s"), LODTableIndex, Kind, *Error));
		}

		for (const FSlotTable::FEntry& Entry : Entries.GetEntries())
		{
			UsedBytes += Entry.Block.Size;
		}
	};

	for (const TUniquePtr<FLODTable>& LODTablePtr : LODTables)
	{
		const FLODTable& LODTable = *LODTablePtr;
		const bool bIsPrimitiveTable = Primitives.IsValidIndex(LODTable.PrimitiveHandle)
			&& Primitives[LODTable.PrimitiveHandle]->LODTablesByLOD[LODTable.LODIndex] == LODTable.Handle;

		if (!bIsPrimitiveTable)
		{
			Errors.Add(FString::Printf(TEXT("LOD table %d is not its primitive's table of LOD %d"), LODTable.Handle, LODTable.LODIndex));
			continue;
		}

		AuditSlotTable(LODTable.RasterEntries, TEXT("raster"), LODTable.Handle);

#if RHI_RAYTRACING
		const FRayTracingEntries* RayTracing = LODTable.RayTracing.Get();
		if (!RayTracing)
		{
			continue;
		}

		AuditSlotTable(RayTracing->Entries, TEXT("ray tracing"), LODTable.Handle);

		const bool bSharesRasterEntries = Primitives[LODTable.PrimitiveHandle]->RayTracing.bSharesRasterEntries;
		const FSlotTable& RayTraced = bSharesRasterEntries ? LODTable.RasterEntries : RayTracing->Entries;
		const uint32 NumPoseBytes = LODTable.NumPoseBytes;

		for (int32 Slot = 0; Slot < RayTracing->Slots.Num(); ++Slot)
		{
			const FRayTracingSlotGeometry& SlotGeometry = RayTracing->Slots[Slot];
			const FSlotTable::FEntry& Entry = RayTraced[Slot];
			const bool bHasGeometry = (SlotGeometry.Geometry != INDEX_NONE);

			if (bHasGeometry && (!Entry.IsActive() || Layout::GetCurrentPoseOffset(Entry, NumPoseBytes) != SlotGeometry.VertexOffset))
			{
				const TCHAR* EntryState = Entry.IsActive() ? TEXT("active") : TEXT("inactive");
				Errors.Add(FString::Printf(TEXT("LOD table %d slot %d: BLAS over offset %u, entry %s at %u"), LODTable.Handle, Slot, SlotGeometry.VertexOffset, EntryState, Entry.Block.Offset));
			}

			if (bHasGeometry == (SlotGeometry.State == EBLASState::None))
			{
				Errors.Add(FString::Printf(TEXT("LOD table %d slot %d: BLAS state %d with geometry %d"), LODTable.Handle, Slot, int32(SlotGeometry.State), SlotGeometry.Geometry));
			}
		}
#endif
	}

	for (const FReleaseList::FBlockRelease& Release : Releases.Blocks)
	{
		UsedBytes += (Release.Source == &Storage.Get()) ? Release.Block.Size : 0;
	}

	if (UsedBytes != Storage->GetUsedBytes())
	{
		Errors.Add(FString::Printf(TEXT("entries and pending releases use %llu bytes, the storage %llu"), UsedBytes, Storage->GetUsedBytes()));
	}

	for (const FString& Error : Errors)
	{
		UE_LOGF(LogRenderer, Error, "Skinning cache audit: %ls", *Error);
	}
}
#endif
