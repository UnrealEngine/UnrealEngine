// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheAdjacencyRegistry.h"
#include "Skinning/SkinningCachePlanDemand.h"
#include "Skinning/SkinningDeformationInputs.h"

#include "InstanceDataSceneProxy.h"
#include "InstanceLODOverrideDefinitions.h"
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
	TEXT("Raster skinning cache entries stay within this many MB. Primitives whose entries do not fit draw inline, or in the reference pose\n")
	TEXT("without inline skinning shaders."),
	ECVF_RenderThreadSafe);

#if !UE_BUILD_SHIPPING
static int32 GSkinningCacheAudit = 0;
static FAutoConsoleVariableRef CVarSkinningCacheAudit(
	TEXT("r.Skinning.Cache.Audit"),
	GSkinningCacheAudit,
	TEXT("Validates the skinning cache's entry, block and BLAS bookkeeping after every plan and logs inconsistencies as errors."),
	ECVF_RenderThreadSafe);
#endif

void FSkinningCache::AddToRequiredStorage(TOptional<FStorage::FRequiredSize>& RequiredStorageSize, FStorage::FRequiredSize& OptionalEntriesSize, const FPrimitive& Primitive, const UE::SkinningCache::FLODRange& LODRange) const
{
	if (!RequiredStorageSize.IsSet() || !Primitive.IsSkinnedForRaster())
	{
		return;
	}

	FStorage::FRequiredSize& EntriesSize = Primitive.bIsRequired ? RequiredStorageSize.GetValue() : OptionalEntriesSize;

	for (int32 LODIndex = LODRange.Min; LODIndex <= LODRange.Max; ++LODIndex)
	{
		if (!Primitive.Raster.IsRasterCacheLOD(LODIndex))
		{
			continue;
		}

		const FPrimitiveLOD* LOD = FindLOD(Primitive, LODs, LODIndex);
		const uint32 NumNewEntries = LOD ? LOD->Entries.GetMaxNumNewEntries(Primitive.NumSlots, Primitive.Instances.NumInstances) : FMath::Min(Primitive.NumSlots, Primitive.Instances.NumInstances);
		const uint32 NumPoseBytes = UE::SkinningCache::GetNumPoseBytes(Primitive, LODs, LODIndex);
		EntriesSize.AddBlocks(NumNewEntries, UE::SkinningCache::Layout::GetNumEntryBytes(NumPoseBytes, UE::SkinningCache::Layout::NumRasterPoseHalves));
	}
}

void FSkinningCache::SelectInstanceLODs(
	TConstArrayView<UE::SkinningCache::Views::FViewSnapshot> Views,
	int32 LODBias,
	TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData,
	TFunctionRef<UE::SkinningCache::FSingleMeshPose(int32 PrimitiveIndex)> GetSingleMeshPose,
	TFunctionRef<bool(int32 PrimitiveIndex)> IsCulledForRayTracing,
	TFunctionRef<void(int32 PrimitiveIndex, UE::SkinningCache::FLODRange UsedLODs)> SetUsedLODs,
	FUpdatePacket& Packet)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::SelectInstanceLODs);

	using namespace UE::SkinningCache;

	Packet.PoseUpdates.Init(EPoseUpdate::None, Primitives.GetMaxIndex());
	Packet.SelectableLODs.SetNum(Primitives.GetMaxIndex());

	TArray<FSkinningCacheInstances::FSelection, SceneRenderingAllocator> Selections;

	/*
	 * Without reserved storage the buffer is sized before the plan runs and raster entries end within it. It holds every new entry
	 * of required primitives, and the other primitives' new entries up to the raster budget, which admits no more than that;
	 * an admitted primitive whose entries don't fit draws inline until the next plan grows the buffer.
	 */
	TOptional<FStorage::FRequiredSize> RequiredStorageSize = Storage->GetRequiredSize();
	FStorage::FRequiredSize OptionalEntriesSize(0, Storage->GetAlignment());

	for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
	{
		FPrimitive& Primitive = *PrimitivePtr;
		if (Primitive.Use == EUse::None)
		{
			continue;
		}

		// Streaming bounds the instance LODs: nothing finer than the first resident (or pending) LOD and the mesh object's minimum.
		const FLODRange SelectableLODs = LODSelection::GetSelectableLODRange(Primitive.MeshObject->GetMinLOD(), *Primitive.RenderData, Primitive.MaxLOD);
		Packet.SelectableLODs[Primitive.Handle] = SelectableLODs;

		// Single meshes: one instance drawing the LOD of their latest pose, skinned when their pose changed since the previous selection.
		if (Primitive.MeshKind == EMeshKind::Single)
		{
			const FSingleMeshPose Pose = GetSingleMeshPose(Primitive.PrimitiveIndex);
			checkf(SelectableLODs.Clamp(Pose.LODIndex) == Pose.LODIndex, TEXT("Skinning cache: single mesh posed at LOD %d, outside its selectable LODs [%d, %d]."), Pose.LODIndex, SelectableLODs.Min, SelectableLODs.Max);
			const uint8 LODIndex = uint8(Pose.LODIndex);

			if (Primitive.Instances.NumInstances != 1)
			{
				Instances.ResizeRange(Primitive.Instances, 1, LODIndex);

#if RHI_RAYTRACING
				Primitive.RayTracing.SlotGroupOffsets = { 0, 1, 1 };
				Primitive.RayTracing.SlotGroupInstances = { 0 };
#endif
			}

			Instances.SetRangeLOD(Primitive.Instances, LODIndex, Pose.ScreenRadiusSquared);
			Packet.PoseUpdates[Primitive.Handle] = GetSingleMeshPoseUpdate(Primitive.LastPoseRevision, Pose);
			Primitive.LastPoseRevision = Pose.Revision;
			Primitive.PoseLODIndex = Pose.LODIndex;

			AddToRequiredStorage(RequiredStorageSize, OptionalEntriesSize, Primitive, { .Min = int8(LODIndex), .Max = int8(LODIndex) });
			continue;
		}

		Selections.Add({ .Range = &Primitive.Instances, .PrimitiveIndex = Primitive.PrimitiveIndex, .SelectableLODs = SelectableLODs });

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
		UE::SkinningCache::RayTracing::GroupSlotInstances(Primitive, InstanceData->GetReadView().InstanceSkinningData, NumInstances);
#endif
	}

	Instances.SelectLODs(Views, LODBias, Selections, GetInstanceData);

	// Relevance reads the LODs each primitive's instances use (raster users only: ray tracing alone keeps the regular LOD selection).
	for (const FSkinningCacheInstances::FSelection& Selection : Selections)
	{
		const FPrimitive& Primitive = *Primitives[PrimitiveHandles[Selection.PrimitiveIndex]];
		const bool bHasInstances = (Selection.UsedLODs.Min <= Selection.UsedLODs.Max);
		if (!bHasInstances || !Primitive.IsSkinnedForRaster())
		{
			continue;
		}

		SetUsedLODs(Selection.PrimitiveIndex, Selection.UsedLODs);

		AddToRequiredStorage(RequiredStorageSize, OptionalEntriesSize, Primitive, Selection.UsedLODs);
	}

#if RHI_RAYTRACING
	// Ray tracing admission reads each primitive's relevance. The buffer also holds the entries only ray traced that admission
	// may add, up to the ray tracing budget, so a slot is traced the frame it gets an entry.
	{
		FStorage::FRequiredSize RayTracingEntriesSize(0, Storage->GetAlignment());
		TArray<int8, SceneRenderingAllocator> FinestLODs;

		for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			if (Primitive.Use == EUse::None || Primitive.NumSlots == 0 || !Primitive.IsSkinnedForRayTracing())
			{
				continue;
			}

			const TConstArrayView<FSkinningCacheInstances::FInstance> PrimitiveInstances = Instances.GetInstances(Primitive.Instances);
			const bool bIsSingleMesh = (Primitive.MeshKind == EMeshKind::Single);
			bool bHasRayTracingPriority = false;
			FinestLODs.Init(MAX_int8, Primitive.NumSlots);

			for (const FSkinningCacheInstances::FInstance& Instance : PrimitiveInstances)
			{
				if (Instance.Slot >= Primitive.NumSlots)
				{
					continue;
				}

				// Single meshes skip instance selection (no ray traced view radii): their update's screen radius ranks them.
				const float RayTracingPriority = bIsSingleMesh ? Instance.ScreenRadiusSquared : Instance.RayTracingRadiusSquared;
				bHasRayTracingPriority |= (RayTracingPriority > 0.0f);

				int8& FinestLOD = FinestLODs[Instance.Slot];
				FinestLOD = FMath::Min(FinestLOD, int8(Instance.LODIndex));
			}

			const bool bIsCulledSingleMesh = bIsSingleMesh && IsCulledForRayTracing(Primitive.PrimitiveIndex);
			const bool bIsNearRayTracedView = !PrimitiveInstances.IsEmpty() && !bIsCulledSingleMesh && (bIsSingleMesh || !Instances.HasViews() || bHasRayTracingPriority);
			UE::SkinningCache::RayTracing::UpdateRelevance(Primitive, bIsNearRayTracedView);

			if (RequiredStorageSize.IsSet())
			{
				UE::SkinningCache::RayTracing::AddToRequiredStorage(RayTracingEntriesSize, Primitive, LODs, FinestLODs, Packet.SelectableLODs[Primitive.Handle]);
			}
		}

		if (RequiredStorageSize.IsSet())
		{
			// Over the budget, admission can move slots to coarser LODs without entries, and the entries it admits fit the budget.
			const uint64 MaxRayTracingEntryBytes = UE::SkinningCache::RayTracing::GetMaxRequiredEntryBytes();
			const uint64 NumNewRayTracingEntryBytes = RayTracingEntriesSize.GetNumBytes();
			RequiredStorageSize->AddBytes(FMath::Min(NumNewRayTracingEntryBytes, MaxRayTracingEntryBytes));
		}
	}
#endif

	if (RequiredStorageSize.IsSet())
	{
		const uint64 NumOptionalEntryBytes = FMath::Min(OptionalEntriesSize.GetNumBytes(), Budget::GetBudgetBytes(GSkinningCacheRasterBudgetMB));
		RequiredStorageSize->AddBytes(NumOptionalEntryBytes);
	}

	// The topmost entries move into free spans below them, so the allocated end (and committed memory) follows the used bytes.
	if (Storage->ShouldRelocate())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Relocate);

		uint32 NumAllocatedEntries = 0;
		for (const TUniquePtr<FPrimitiveLOD>& LOD : LODs)
		{
			NumAllocatedEntries += LOD->Entries.GetNumAllocated();
		}

		TArray<FRelocatableBlock, SceneRenderingAllocator> RelocatableBlocks;
		RelocatableBlocks.Reserve(NumAllocatedEntries);

		for (TUniquePtr<FPrimitiveLOD>& LOD : LODs)
		{
			LOD->Entries.AppendRelocatableBlocks(RelocatableBlocks);
		}

		const FRelocationBudget Budget;
		Storage->RelocateBlocksDown(RelocatableBlocks, Budget, Packet.StorageMoves, Packet.RelocatedBlocks);
	}

	Packet.Capacities =
	{
		  .States = { .NumStates = Instances.GetMaxNumStates() }
		, .RequiredStorageSize = RequiredStorageSize
	};
}

namespace UE::SkinningCache
{
	/** One plan's slot writes: appends each entry kind of each LOD and groups them into skin and tangent gather dispatches. */
	class FSlotWriteBuilder
	{
	public:
		FSlotWriteBuilder(FUpdatePacket& InPacket, FSkinningDynamicMeshBounds& InDynamicMeshBounds, FRasterStats& InRasterStats, int32 MaxSourceHandle)
			: Packet(InPacket)
			, DynamicMeshBounds(InDynamicMeshBounds)
			, RasterStats(InRasterStats)
		{
			if (Packet.Adjacencies)
			{
				SourceAdjacencies.SetNumZeroed(MaxSourceHandle);
			}
		}

		/**
		 * Raster kinds advance the entries with a previous pose, the ray tracing kind the others. RasterStatsSlots: the slots counted in raster stats.
		 * GatherBoneTransforms returns the gathered bone transform offset; it is called only for skinning writes that don't read the scene bone transforms.
		 */
		void AppendSlotWrites(
			FSlotEntries& Entries,
			int32 SourceHandle,
			const Layout::FSlotWrite& TableSlotWrite,
			Dispatch::EEntryKind EntryKind,
			const FLODDemand& LODDemand,
			EPoseUpdate PoseUpdate,
			const TBitArray<SceneRenderingBitArrayAllocator>* RasterStatsSlots,
			TFunctionRef<uint32()> GatherBoneTransforms);

		void SetAdjacency(int32 SourceHandle, const RecomputeTangents::FAdjacency* Adjacency)
		{
			SourceAdjacencies[SourceHandle] = Adjacency;
		}

		void AddDispatches(const FLODSources& LODSources);

	private:
		FUpdatePacket& Packet;
		FSkinningDynamicMeshBounds& DynamicMeshBounds;
		FRasterStats& RasterStats;
		TArray<Dispatch::FSlotWriteRange, SceneRenderingAllocator> Ranges;
		TArray<const RecomputeTangents::FAdjacency*, SceneRenderingAllocator> SourceAdjacencies;
	};

	void FSlotWriteBuilder::AppendSlotWrites(
		FSlotEntries& Entries,
		int32 SourceHandle,
		const Layout::FSlotWrite& TableSlotWrite,
		Dispatch::EEntryKind EntryKind,
		const FLODDemand& LODDemand,
		EPoseUpdate PoseUpdate,
		const TBitArray<SceneRenderingBitArrayAllocator>* RasterStatsSlots,
		TFunctionRef<uint32()> GatherBoneTransforms)
	{
		const uint32 FirstSlotWrite = Layout::GetNumSlotWrites(Packet.SlotWrites);
		const bool bHasPreviousPositions = (EntryKind != Dispatch::EEntryKind::RayTracing);
		const bool bReadsSceneBoneTransforms = (TableSlotWrite.BoneTransformOffset == SKINNING_CACHE_SCENE_BONE_TRANSFORMS);
		const EBoneTransformBuffer BoneTransformBuffer = bReadsSceneBoneTransforms ? EBoneTransformBuffer::Scene : EBoneTransformBuffer::Gathered;
		const bool bHasDynamicMeshBounds = (TableSlotWrite.DynamicMeshBoundsSlot != SKINNING_NO_DYNAMIC_MESH_BOUNDS);
		bool bClearsDynamicMeshBounds = false;

		for (uint32 Slot = 0; Slot < Entries.GetNumSlots(); ++Slot)
		{
			FSlotEntries::FEntry& Entry = Entries[Slot];
			const bool bIsEntryOfKind = Entry.IsAllocated() && (Entry.HasPreviousPose() == bHasPreviousPositions);
			if (!bIsEntryOfKind)
			{
				bClearsDynamicMeshBounds = bHasDynamicMeshBounds;
				continue;
			}

			const Layout::FSlotWriteDecision Decision = Layout::SelectSlotWrite(Entry,
			{
				.bHasPreviousPositions = bHasPreviousPositions,
				.bHasPoseChanged = LODDemand.PoseChangedSlots[Slot],
				.bIsAnimated = LODDemand.AnimatedSlots[Slot],
				.bIsFirstPlanOfFrame = (Entry.LastPlanFrame != Packet.FrameNumber),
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
				RasterStats.RestartedEntries += (Decision.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS) != 0 ? 1 : 0;

				Layout::FSlotWrite SlotWrite = TableSlotWrite;
				SlotWrite.Slot = Slot;
				SlotWrite.Flags = Decision.SlotWriteFlags;
				SlotWrite.EntryOffset = Entry.Block.Offset;

				if (bSkins && !bReadsSceneBoneTransforms)
				{
					SlotWrite.BoneTransformOffset = GatherBoneTransforms();
				}

				if (bHasDynamicMeshBounds && bSkins)
				{
					bClearsDynamicMeshBounds = true;
				}
				else
				{
					SlotWrite.DynamicMeshBoundsSlot = SKINNING_NO_DYNAMIC_MESH_BOUNDS;
				}

				Layout::AppendSlotWrite(Packet.SlotWrites, SlotWrite);
			}

			Entry.CurrentPoseHalf = Decision.CurrentPoseHalf;
			Entry.bWasSkinnedLastPlan = Decision.bWasSkinnedLastPlan;
			Entry.LastPlanFrame = Packet.FrameNumber;
			Entry.bHasPose = true;
		}

		if (bClearsDynamicMeshBounds)
		{
			DynamicMeshBounds.Clear(TableSlotWrite.DynamicMeshBoundsSlot);
		}

		const uint32 NumSlotWrites = Layout::GetNumSlotWrites(Packet.SlotWrites) - FirstSlotWrite;
		if (NumSlotWrites > 0)
		{
			Ranges.Add(
			{
				  .SourceHandle = SourceHandle
				, .FirstSlotWrite = FirstSlotWrite
				, .NumSlotWrites = NumSlotWrites
				, .EntryKind = EntryKind
				, .BoneTransformBuffer = BoneTransformBuffer
			});
		}
	}

	void FSlotWriteBuilder::AddDispatches(const FLODSources& LODSources)
	{
		TArray<Dispatch::FSlotWriteRange, SceneRenderingAllocator> Groups;
		Dispatch::GroupSlotWriteRanges(Ranges, Packet.SlotWrites, SKINNING_CACHE_NUM_SLOT_WRITE_WORDS, Groups);

		Packet.SlotWriteDispatches.Reserve(Groups.Num());
		for (const Dispatch::FSlotWriteRange& Group : Groups)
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
				, .BoneTransformBuffer = Group.BoneTransformBuffer
				, .bHasPreviousPositions = (Group.EntryKind != Dispatch::EEntryKind::RayTracing)
			});

			Packet.SkinSpans.Append(Spans);

			if (Group.EntryKind != Dispatch::EEntryKind::RasterWithRecomputedTangents)
			{
				continue;
			}

			const RecomputeTangents::FSource& RecomputeSource = LODSources.GetRecomputeTangents(Group.SourceHandle);
			const RecomputeTangents::FAdjacencyRef Adjacency = SourceAdjacencies[Group.SourceHandle];
			const RecomputeTangents::FConfig& RecomputeConfig = Packet.Adjacencies->GetConfig();

			for (const RecomputeTangents::FSection& Section : RecomputeSource.Sections)
			{
				if (!RecomputeTangents::IsSectionRecomputed(RecomputeConfig.Mode, Section))
				{
					continue;
				}

				Packet.TangentGatherDispatches.Add(
				{
					  .Adjacency = Adjacency
					, .Indices = RecomputeSource.Indices
					, .TexCoords = RecomputeSource.TexCoords
					, .Colors = RecomputeSource.Colors.GetReference()
					, .SourceTangents = Source.Tangents
					, .Section = Section
					, .FirstSlotWrite = Group.FirstSlotWrite
					, .NumSlotWrites = Group.NumSlotWrites
					, .NumVertices = Source.NumVertices
					, .NumPoseBytes = Source.NumPoseBytes
					, .NumTexCoords = RecomputeSource.NumTexCoords
					, .bHasHighPrecisionTangents = Source.bHasHighPrecisionTangents
					, .bIsMergingDuplicates = RecomputeConfig.bIsDuplicateMergingEnabled && Section.bHasDuplicatedVertices
				});
			}
		}
	}
}

void FSkinningCache::Plan(
	FRHICommandList& RHICmdList,
	FUpdatePacket& Packet,
	FSkinningCacheInstances::FGetSceneInstances GetSceneInstances,
	UE::SkinningCache::FQueryActiveSlots QueryActiveSlots)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Plan);

	using namespace UE::SkinningCache;

	CSV_CUSTOM_STAT(SkinningRasterCache, Plans, 1, ECsvCustomStatOp::Accumulate);

	FStats Stats;
	FRasterStats& RasterStats = Stats.Raster;

	bool bCompactsStorage = false;

	// Entries end within the buffer the required size commits.
	const uint64 MaxEntryEndBytes = Packet.Capacities.RequiredStorageSize.IsSet() ? Packet.Capacities.RequiredStorageSize->GetNumBytes() : MAX_uint64;

#if RHI_RAYTRACING
	FRayTracingStats& RayTracingStats = Stats.RayTracing;
#endif

	// =========================================================================
	// Reclaim: blocks and BLASes the previous plans released, hand-offs, compaction.
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Reclaim);

#if RHI_RAYTRACING
		RayTracingUpdates.Reclaim();
#endif

		DeferredReleases.ReleaseBlocks();
		DeferredReleases.Blocks.Append(MoveTemp(Packet.RelocatedBlocks.Blocks));

		ReleaseHandOffPrimitives();
		CSV_CUSTOM_STAT(SkinningRasterCache, HandOffPrimitives, NumHandOffs, ECsvCustomStatOp::Set);
		NumHandOffs = 0;

		bCompactsStorage = Storage->ShouldCompact();
		if (bCompactsStorage)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Compact);

			FReleaseList Compacted;
			for (TUniquePtr<FPrimitiveLOD>& LOD : LODs)
			{
				LOD->Entries.ReleaseEntries(*Storage, Compacted);
			}

			// Free immediately: reallocated entries will be populated before any render pass executes.
			Compacted.ReleaseBlocks();
		}
	}

	FPlanDemand Demand(LODs.Num(), LODs.GetMaxIndex(), Primitives.GetMaxIndex());

	// Required primitives first (they draw from the cache over budget), then the others, each in registry order.
	TArray<FPrimitive*, SceneRenderingAllocator> BudgetOrder;

	// =========================================================================
	// Gather: per primitive, its resident LODs and the slots its instances request.
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Gather);

		TArray<FPrimitive*, SceneRenderingAllocator> OptionalPrimitives;

		for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			FPrimitiveDemand& PrimitiveDemand = Demand.GetPrimitive(Primitive.Handle);

			if (Primitive.bIsRequired)
			{
				BudgetOrder.Add(&Primitive);
			}
			else
			{
				OptionalPrimitives.Add(&Primitive);
			}

			if (Primitive.Use == EUse::None)
			{
				continue;
			}

			const FLODRange ResidentLODs = LODSelection::GetResidentLODRange(*Primitive.RenderData, Primitive.MaxLOD);

			// A LOD for every resident LOD index (creation is retried by later plans while a LOD is not ready).
			const int32 NumLODs = LODs.Num();
			for (int32 LODIndex = ResidentLODs.Min; LODIndex <= Primitive.MaxLOD; ++LODIndex)
			{
				int32& LODHandle = Primitive.LODHandles[LODIndex];

				if (LODHandle == INDEX_NONE)
				{
					LODHandle = AddLOD(RHICmdList, Primitive, LODIndex);
				}
			}

			if (LODs.Num() != NumLODs)
			{
				Demand.ReserveLODs(LODs.Num(), LODs.GetMaxIndex());
			}

			const bool bRequestsRaster = Primitive.IsSkinnedForRaster();
			const bool bIsSingleMesh = (Primitive.MeshKind == EMeshKind::Single);
			const bool bHasPoseUpdate = (Packet.PoseUpdates[Primitive.Handle] != EPoseUpdate::None);

#if RHI_RAYTRACING
			const bool bRequestsRayTracing = Primitive.IsSkinnedForRayTracing();
			if (bRequestsRayTracing)
			{
				UE::SkinningCache::RayTracing::SetupLODs(Primitive, EnumerateLODs(Primitive), LODSources, ResidentLODs.Min);
			}
#endif

			if (Primitive.NumSlots == 0)
			{
				continue;
			}

			const TConstArrayView<FSkinningCacheInstances::FInstance> PrimitiveInstances = Instances.GetInstances(Primitive.Instances);
			PrimitiveDemand.bHasInstances = !PrimitiveInstances.IsEmpty();

#if RHI_RAYTRACING
			FRayTracingSlotDemand RayTracingSlotDemand;

			if (bRequestsRayTracing)
			{
				RayTracingSlotDemand = Demand.AddRayTracingSlots(Primitive);
			}
#endif

			for (const FSkinningCacheInstances::FInstance& Instance : PrimitiveInstances)
			{
				if (Instance.Slot >= Primitive.NumSlots)
				{
					PrimitiveDemand.bIsRasterEligible = false;
					continue;
				}

				const uint32 Slot = Instance.Slot;
				const int32 InstanceLOD = int32(Instance.LODIndex);

				const bool bRequestsRasterEntry = bRequestsRaster && Primitive.Raster.IsRasterCacheLOD(InstanceLOD);
				const FPrimitiveLOD* LOD = bRequestsRasterEntry ? FindLOD(Primitive, LODs, InstanceLOD) : nullptr;
				PrimitiveDemand.bIsRasterEligible &= (!bRequestsRasterEntry || LOD != nullptr);

				if (LOD)
				{
					FLODDemand& LODDemand = Demand.FindOrAddLOD(*LOD);

					if (!LODDemand.RasterSlots[Slot])
					{
						LODDemand.RasterSlots[Slot] = true;
						PrimitiveDemand.RequestedRasterBytes += Layout::GetNumEntryBytes(LOD->NumPoseBytes, Layout::NumRasterPoseHalves);
					}

					if (bHasPoseUpdate || LOD->bIsPoseReplaced)
					{
						LODDemand.PoseChangedSlots[Slot] = true;
					}

					if (!bIsSingleMesh && Instance.bIsVisible)
					{
						LODDemand.AnimatedSlots[Slot] = true;
					}
				}

#if RHI_RAYTRACING
				if (bRequestsRayTracing)
				{
					// Single meshes skip instance selection (no ray traced view radii): their update's screen radius ranks them.
					const float RayTracingPriority = bIsSingleMesh ? Instance.ScreenRadiusSquared : Instance.RayTracingRadiusSquared;
					RayTracingSlotDemand.Priorities[Slot] = FMath::Max(RayTracingSlotDemand.Priorities[Slot], RayTracingPriority);
					RayTracingSlotDemand.FinestRasterLODs[Slot] = int8(FMath::Min(int32(RayTracingSlotDemand.FinestRasterLODs[Slot]), InstanceLOD));
				}
#endif
			}
		}

		BudgetOrder.Append(OptionalPrimitives);
	}

	// =========================================================================
	// Admit: raster entries in budget order (greedy), then ray tracing slots by priority over all primitives (reads RasterSlots).
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Admit);

		AdmitRasterPrimitives(BudgetOrder, Demand, RasterStats);

#if RHI_RAYTRACING
		UE::SkinningCache::RayTracing::AdmitSlots(Primitives, LODs, Packet.SelectableLODs, QueryActiveSlots, Demand, RayTracingStats);
#endif
	}

	bool bAnyMissing = false;

	// =========================================================================
	// Allocate: raster entries of every primitive first, so entries only ray traced never take their space when the budgets cap
	// the required size; then entries only ray traced and releases.
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Allocate);

		for (FPrimitive* PrimitivePtr : BudgetOrder)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			FPrimitiveDemand& PrimitiveDemand = Demand.GetPrimitive(Primitive.Handle);

#if RHI_RAYTRACING
			if (Primitive.IsSkinnedForRayTracing())
			{
				UE::SkinningCache::RayTracing::RequestEntries(Primitive, LODs, Demand);
			}
#endif

			for (FPrimitiveLOD& LOD : EnumerateLODs(Primitive))
			{
				// LODs without demand get an empty demand, which releases their entries and BLASes; after compaction every LOD does.
				FLODDemand* FoundLODDemand = Demand.FindLOD(LOD.Handle);
				if (!FoundLODDemand && !LOD.HasEntries() && !bCompactsStorage)
				{
					continue;
				}

				FLODDemand& LODDemand = FoundLODDemand ? *FoundLODDemand : Demand.FindOrAddLOD(LOD);
				check(LODDemand.RasterSlots.Num() == int32(LOD.Entries.GetNumSlots()));

				const uint32 NumMissingRasterEntries = LOD.Entries.ResizeEntries(EResizePass::Raster, LODDemand.RasterSlots, LODDemand.RayTraceSlots, *Storage, DeferredReleases, MaxEntryEndBytes);

				const bool bIsMissingRasterEntries = (NumMissingRasterEntries > 0);
				PrimitiveDemand.bIsMissingRasterEntries |= bIsMissingRasterEntries;
				bAnyMissing |= bIsMissingRasterEntries;
			}
		}

		for (FPrimitive* PrimitivePtr : BudgetOrder)
		{
			for (FPrimitiveLOD& LOD : EnumerateLODs(*PrimitivePtr))
			{
				if (FLODDemand* LODDemand = Demand.FindLOD(LOD.Handle))
				{
					const uint32 NumMissingRayTracingEntries = LOD.Entries.ResizeEntries(EResizePass::RayTracing, LODDemand->RasterSlots, LODDemand->RayTraceSlots, *Storage, DeferredReleases, MaxEntryEndBytes);

#if RHI_RAYTRACING
					RayTracingStats.MissingEntries += NumMissingRayTracingEntries;
#endif
					bAnyMissing |= (NumMissingRayTracingEntries > 0);
				}
			}
		}
	}

	FSlotWriteBuilder SlotWrites(Packet, *DynamicMeshBounds, RasterStats, LODSources.GetMaxIndex());

#if RHI_RAYTRACING
	TArray<Budget::FRayTracingBuildCandidate, SceneRenderingAllocator> BuildCandidates;
#endif

	// =========================================================================
	// Apply (budget order): per LOD with demand or entries, entries, BLASes and slot writes; then the primitive's raster mode
	// and instance state words.
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Apply);

		const RecomputeTangents::FAdjacencyRegistry* Adjacencies = Packet.Adjacencies;
		const int32 NumPendingVertexFactoryChanges = VertexFactoryChanges.Num();
		int32 NumCachedOptionalPrimitives = 0;

		if (VertexStreams)
		{
			Packet.VertexStreamUpdates.Reserve(LODs.Num());
		}

		for (FPrimitive* PrimitivePtr : BudgetOrder)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			const FPrimitiveDemand& PrimitiveDemand = Demand.GetPrimitive(Primitive.Handle);
			const EPoseUpdate PrimitivePoseUpdate = Packet.PoseUpdates[Primitive.Handle];

			for (FPrimitiveLOD& LOD : EnumerateLODs(Primitive))
			{
				FLODDemand* FoundLODDemand = Demand.FindLOD(LOD.Handle);
				if (!FoundLODDemand)
				{
					continue;
				}

				FLODDemand& LODDemand = *FoundLODDemand;
				const bool bIsPoseReplaced = LOD.bIsPoseReplaced && (PrimitivePoseUpdate != EPoseUpdate::ResetsHistory);
				const EPoseUpdate PoseUpdate = bIsPoseReplaced ? EPoseUpdate::Replaced : PrimitivePoseUpdate;
				LOD.bIsPoseReplaced = false;

				// Instanced meshes sample their pose on the GPU every frame; pose updates (a single mesh's bones, a replaced pose source) change it in any plan.
				if (Primitive.MeshKind != EMeshKind::Single)
				{
					LODDemand.AnimatedSlots.CombineWithBitwiseOR(LODDemand.RayTraceSlots, EBitwiseOperatorFlags::MaintainSize);
				}

				if (PoseUpdate != EPoseUpdate::None)
				{
					LODDemand.PoseChangedSlots.CombineWithBitwiseOR(LODDemand.RayTraceSlots, EBitwiseOperatorFlags::MaintainSize);
				}

				const bool bGathersBoneTransforms = Primitive.IsBoneMapGatherRequired(LOD.LODIndex);
				Layout::FSlotWrite TableSlotWrite =
				{
					  .PrimitiveIndex = uint32(Primitive.PrimitiveIndex)
					, .BoneTransformOffset = bGathersBoneTransforms ? 0u : uint32(SKINNING_CACHE_SCENE_BONE_TRANSFORMS)
				};

				TOptional<uint32> GatheredBoneTransformOffset;
				const auto GatherBoneTransforms = [&]() -> uint32
				{
					if (!GatheredBoneTransformOffset.IsSet())
					{
						GatheredBoneTransformOffset = GatherLODBoneTransforms(Packet, Primitive, LOD);
					}

					return GatheredBoneTransformOffset.GetValue();
				};

				UE::DeformationInputs::EVertexDeformation VertexDeformations = UE::DeformationInputs::EVertexDeformation::None;
				if (Packet.DeformationInputs)
				{
					const UE::DeformationInputs::FMorphDeltaOffsets MorphDeltaOffsets = Packet.DeformationInputs->FindMorphDeltaOffsets(Primitive.PrimitiveIndex, LOD.LODIndex);
					const UE::DeformationInputs::FClothSections ClothSections = Packet.DeformationInputs->AppendClothSections(Primitive.PrimitiveIndex, LOD.LODIndex, Packet.ClothSections);
					TableSlotWrite.MorphDeltaOffset = MorphDeltaOffsets.Current;
					TableSlotWrite.PreviousMorphDeltaOffset = MorphDeltaOffsets.Previous;
					TableSlotWrite.ClothSections = ClothSections.Packed;
					VertexDeformations = UE::DeformationInputs::GetVertexDeformations(MorphDeltaOffsets, ClothSections);
				}

				LODDemand.bRequiresBLASRebuild = UE::DeformationInputs::StartsDeformation(LOD.VertexDeformations, VertexDeformations);
				LOD.VertexDeformations = VertexDeformations;

				// Entries with a previous pose. Raster stats count only the admitted ones.
				{

					const RecomputeTangents::FLODAdjacency LODAdjacency = Adjacencies ? Adjacencies->FindAdjacency(Primitive.PrimitiveIndex, LOD.LODIndex) : RecomputeTangents::FLODAdjacency{};
					const bool bRecomputesTangents = LODAdjacency.Adjacency != nullptr;
					const bool bIsMissingAdjacency = LODAdjacency.bIsRecomputed && !bRecomputesTangents;
					if (!ensureMsgf(!bIsMissingAdjacency, TEXT("Skinning cache: LOD %d recomputes tangents but has no adjacency; its entries keep skinned tangents."), LOD.LODIndex))
					{
						++RasterStats.MissingAdjacencies;
					}

					if (bRecomputesTangents)
					{
						SlotWrites.SetAdjacency(LOD.SourceHandle, LODAdjacency.Adjacency);
					}

					const Dispatch::EEntryKind RasterEntryKind = bRecomputesTangents ? Dispatch::EEntryKind::RasterWithRecomputedTangents : Dispatch::EEntryKind::Raster;
					LOD.RecomputeMode = bRecomputesTangents ? Adjacencies->GetConfig().Mode : RecomputeTangents::EMode::Off;
					Layout::FSlotWrite RasterSlotWrite = TableSlotWrite;
					RasterSlotWrite.DynamicMeshBoundsSlot = GetDynamicMeshBounds(Primitive.PrimitiveIndex).GetSlot(LOD.LODIndex);

					SlotWrites.AppendSlotWrites(LOD.Entries, LOD.SourceHandle, RasterSlotWrite, RasterEntryKind, LODDemand, PoseUpdate, &LODDemand.RasterSlots, GatherBoneTransforms);
				}

				// Entries holding only the current pose: no recomputed tangents, no dynamic mesh bounds.
				const uint32 NumCurrentPoseEntries = LOD.Entries.GetNumAllocated() - LOD.Entries.GetNumAllocatedWithPreviousPose();
				if (NumCurrentPoseEntries != 0)
				{
					SlotWrites.AppendSlotWrites(LOD.Entries, LOD.SourceHandle, TableSlotWrite, Dispatch::EEntryKind::RayTracing, LODDemand, PoseUpdate, nullptr, GatherBoneTransforms);

#if RHI_RAYTRACING
					RayTracingStats.EntryBytes += uint64(NumCurrentPoseEntries) * Layout::GetNumEntryBytes(LOD.NumPoseBytes, Layout::NumRayTracingPoseHalves);
#endif
				}

				if (VertexStreams && LOD.Entries.GetNumSlots() == 1)
				{
					VertexStreams->AddUpdate(LOD.Handle, LOD.Entries[0], LOD.NumPoseBytes, Primitive.bHasWPO, Packet.VertexStreamUpdates);
				}
			}

#if RHI_RAYTRACING
			if (Primitive.IsSkinnedForRayTracing())
			{
				RayTracingUpdates.UpdateSlots(Primitive, LODs, Demand, BuildCandidates, Packet.UnbuiltRayTracingSlots);
			}
#endif

			const bool bHasAllRasterEntries = !PrimitiveDemand.bIsMissingRasterEntries;
			const ERasterMode PendingMode = Budget::SelectRasterMode(Primitive.bIsRequired, PrimitiveDemand.Admission, bHasAllRasterEntries);

			if (PendingMode != Primitive.Raster.PendingMode)
			{
				VertexFactoryChanges.Add(
				{
					  .MeshObject = Primitive.MeshObject
					, .PrimitiveIndex = Primitive.PrimitiveIndex
					, .RasterMode = PendingMode
				});
			}

			Primitive.Raster.PendingMode = PendingMode;

			// This frame's draws already switch to inline (the primitive keeps no entries to read); a switch to the cache waits for the
			// next scene update.
			if (PendingMode == ERasterMode::Inline)
			{
				Primitive.Raster.CurrentMode = ERasterMode::Inline;
			}

			if (!Primitive.IsSkinnedForRaster())
			{
				Instances.UnpublishStates(Primitive.PrimitiveIndex);
				continue;
			}

			const bool bIsCached = (PendingMode == ERasterMode::Cache);
			RasterStats.CachedInstances += bIsCached ? Primitive.Instances.NumInstances : 0;
			NumCachedOptionalPrimitives += (bIsCached && !Primitive.bIsRequired) ? 1 : 0;

			PublishInstanceStates(Primitive, GetSceneInstances);
		}

		NumDemotablePrimitives = NumCachedOptionalPrimitives;

		CSV_CUSTOM_STAT(SkinningRasterCache, RasterModeChanges, VertexFactoryChanges.Num() - NumPendingVertexFactoryChanges, ECsvCustomStatOp::Accumulate);

		if (bAnyMissing)
		{
			ReportAllocationFailure();
		}
	}

	// =========================================================================
	// Finish: initial builds under the global cap, ray tracing views (after the cap), dispatches, stats.
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Finish);

#if RHI_RAYTRACING
		RayTracingUpdates.SelectInitialBuilds(BuildCandidates, bCompactsStorage);

		for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			if (Primitive.IsSkinnedForRayTracing())
			{
				const bool bHasView = UE::SkinningCache::RayTracing::PublishView(Primitive, LODs);
				RayTracingStats.MissingViews += bHasView ? 0 : 1;
				RayTracingStats.StaticPoseInstances += Primitive.RayTracing.StaticPoseInstanceIndices.Num();
			}

			RayTracingUpdates.UpdateReferencePose(RHICmdList, Primitive);
		}

		RayTracingStats.BLASBytes = RayTracingUpdates.GetNumGeometryBytes();
#endif

		SlotWrites.AddDispatches(LODSources);

		if (VertexStreams)
		{
			Packet.VertexStreamRemovedLODs = VertexStreams->TakeRemovedLODs();
		}

		// The committed size is the last resolved commit (the previous frame's): this frame's commit resolves when the graph compiles.
		RasterStats.AdjacencyBytes = Packet.Adjacencies ? Packet.Adjacencies->GetAllocatedBytes() : 0;
		Stats.StorageUsedBytes = Storage->GetUsedBytes();
		Stats.StorageCommittedBytes = Storage->GetCommittedBytes();
		ReportFrameStats(Stats);
	}

#if !UE_BUILD_SHIPPING
	if (GSkinningCacheAudit)
	{
		Audit();
	}
#endif

	if (Storage->IsReserved())
	{
		UpdateStorageBindings(RHICmdList, Packet, Packet.StorageBuffer);
	}
}

void FSkinningCache::ReportAllocationFailure()
{
	if (!bHasReportedAllocationFailure)
	{
		bHasReportedAllocationFailure = true;
		UE_LOGF(LogRenderer, Warning, "Skinning cache: failed to allocate vertex storage or a BLAS; affected instances draw inline or the reference pose and trace static geometry. Storage is retried with a backoff of up to %u plans, BLASes next plan.", FSlotEntries::MaxNumBackoffPlans);
	}
}

void FSkinningCache::AdmitRasterPrimitives(TConstArrayView<FPrimitive*> BudgetOrder, UE::SkinningCache::FPlanDemand& Demand, FRasterStats& Stats)
{
	using namespace UE::SkinningCache;

	const bool bIsInstancedRasterEnabled = UE::SkinningCache::IsRasterCacheActive();
	Budget::FRasterBudget RasterBudget(Budget::GetBudgetBytes(GSkinningCacheRasterBudgetMB));

	for (FPrimitive* PrimitivePtr : BudgetOrder)
	{
		FPrimitive& Primitive = *PrimitivePtr;
		FPrimitiveDemand& PrimitiveDemand = Demand.GetPrimitive(Primitive.Handle);

		if (Primitive.IsSkinnedForRaster() && PrimitiveDemand.bHasInstances)
		{
			// Single meshes opt in through their own eligibility, not the instanced switches.
			const bool bIsCacheEnabled = (Primitive.MeshKind == EMeshKind::Single) || bIsInstancedRasterEnabled;
			const bool bIsEligible = bIsCacheEnabled && PrimitiveDemand.bIsRasterEligible;
			PrimitiveDemand.Admission = RasterBudget.AdmitPrimitive(Primitive.bIsRequired, bIsEligible, PrimitiveDemand.RequestedRasterBytes);
		}

		const Budget::ERasterAdmission Admission = PrimitiveDemand.Admission;
		const bool bIsCached = (Admission == Budget::ERasterAdmission::Cached);
		const bool bIsOverBudget = bIsCached && (RasterBudget.GetAdmittedBytes() > RasterBudget.GetBudgetBytes());
		Stats.CachedPrimitives += bIsCached ? 1 : 0;
		Stats.OverBudgetPrimitives += bIsOverBudget ? 1 : 0;
		Stats.RejectedPrimitives += (Admission == Budget::ERasterAdmission::Rejected) ? 1 : 0;
		Stats.IneligiblePrimitives += (Admission == Budget::ERasterAdmission::Ineligible) ? 1 : 0;

		// A primitive the budget turns away draws inline from this frame on, so it keeps no raster entries.
		if (!bIsCached)
		{
			Demand.ClearRaster(EnumerateLODs(Primitive));
		}
	}

	Stats.BudgetBytes = RasterBudget.GetBudgetBytes();
	Stats.EntryBytes = RasterBudget.GetAdmittedBytes();
}

uint32 FSkinningCache::GatherLODBoneTransforms(FUpdatePacket& Packet, const FPrimitive& Primitive, const FPrimitiveLOD& LOD) const
{
	const TConstArrayView<FBoneIndexType> BoneMap = LODSources.GetBoneLayout(LOD.SourceHandle).BoneMap;
	return UE::SkinningCache::GatherBoneTransforms(Packet.BoneTransforms, BoneMap, UE::SkinningCache::GetSkeletonBoneTransforms(*Primitive.MeshObject));
}

void FSkinningCache::PublishInstanceStates(const FPrimitive& Primitive, FSkinningCacheInstances::FGetSceneInstances GetSceneInstances)
{
	const bool bIsRasterFromCache = Primitive.IsRasterFromCache();
	const bool bIsSingleMesh = (Primitive.MeshKind == UE::SkinningCache::EMeshKind::Single);

	const TConstArrayView<FSkinningCacheInstances::FInstance> PrimitiveInstances = Instances.GetInstances(Primitive.Instances);
	const TArrayView<uint32> StateWords = Instances.PublishStates(Primitive.PrimitiveIndex, Primitive.Instances, GetSceneInstances(Primitive.PrimitiveIndex));

	for (int32 InstanceIndex = 0; InstanceIndex < PrimitiveInstances.Num(); ++InstanceIndex)
	{
		const FSkinningCacheInstances::FInstance& Instance = PrimitiveInstances[InstanceIndex];
		const int32 InstanceLOD = int32(Instance.LODIndex);
		const bool bReadsEntry = bIsRasterFromCache && (Instance.Slot < Primitive.NumSlots) && Primitive.Raster.IsRasterCacheLOD(InstanceLOD);
		const FPrimitiveLOD* LOD = bReadsEntry ? FindLOD(Primitive, LODs, InstanceLOD) : nullptr;

		uint32 EntryBits = SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK;
		if (LOD)
		{
			EntryBits = UE::SkinningCache::Layout::GetInstanceStateEntryBits(LOD->Entries[Instance.Slot]);
		}

		const int32 StateLOD = bIsSingleMesh ? FMath::Min(InstanceLOD, int32(INSTANCE_LOD_OVERRIDE_MAX_LODS) - 1) : InstanceLOD;
		StateWords[InstanceIndex] = FSkinningCacheInstances::PackState(StateLOD) | EntryBits;
	}
}

int32 FSkinningCache::AddLOD(FRHICommandListBase& RHICmdList, const FPrimitive& Primitive, int32 LODIndex)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::AddLOD);

	const FSkeletalMeshObject& MeshObject = *Primitive.MeshObject;

	const FSkeletalMeshRenderData& RenderData = MeshObject.GetSkeletalMeshRenderData();
	const bool bHasVertices = RenderData.LODRenderData.IsValidIndex(LODIndex) && RenderData.LODRenderData[LODIndex].GetNumVertices() > 0;

	if (!bHasVertices)
	{
		return INDEX_NONE;
	}

	const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];

	// Without inline skinning shaders the pose LOD of a required single mesh draws only from its entry, from the mesh's first frame: the LOD
	// selection and the mesh's eligibility guarantee its LOD can be created now.
	const bool bMustCreateLOD = Primitive.bIsRequired
		&& (Primitive.MeshKind == UE::SkinningCache::EMeshKind::Single)
		&& Primitive.IsSkinnedForRaster()
		&& Primitive.Raster.IsRasterCacheLOD(LODIndex)
		&& (LODIndex == Primitive.PoseLODIndex);

	const bool bHasVertexStreams = HasVertexStreams(Primitive);
	TOptional<FSkinnedGeometryVertexFactory::FStreamSlots> StreamSlots = bHasVertexStreams ? MeshObject.GetSkinningCacheStreamSlots(LODIndex) : TOptional<FSkinnedGeometryVertexFactory::FStreamSlots>();
	if (bHasVertexStreams && !StreamSlots.IsSet())
	{
		checkf(!bMustCreateLOD, TEXT("Skinning cache: required LOD %d has no initialized cache vertex factory."), LODIndex);
		return INDEX_NONE;
	}

	check(!Primitive.bHasWPO || (StreamSlots.IsSet() && StreamSlots->LooseParametersUniformBuffer));

	const FSkinWeightVertexBufferInfo SkinWeights = MeshObject.GetSkinWeightVertexBuffer_RenderThread(LODIndex);
	const FColorVertexBuffer& Colors = UE::SkinningCache::RecomputeTangents::SelectColors(GetRecomputeMode(), LODData, MeshObject.GetColorVertexBuffer_RenderThread(LODIndex));
	const UE::SkinningCache::FLODSourceKey SourceKey = UE::SkinningCache::MakeLODSourceKey(LODData, SkinWeights, Colors);
	int32 SourceHandle = LODSources.AddReference(SourceKey);

	if (SourceHandle == INDEX_NONE)
	{
		// Buffers of a resident LOD that no draw reads yet may still be initializing: a later plan tries again.
		UE::SkinningCache::FLODSource Source;
		if (!Source.Init(RHICmdList, LODData, SkinWeights))
		{
			checkf(!bMustCreateLOD, TEXT("Skinning cache: required LOD %d has uninitialized source buffers."), LODIndex);
			return INDEX_NONE;
		}

		const uint32 MaxSpanVertices = UE::SkinningCache::GetMaxDispatchThreads(UE::SkinningCache::SkinThreadGroupSize);
		SourceHandle = LODSources.Add(SourceKey, MoveTemp(Source), UE::SkinningCache::MakeBoneLayout(LODData.RenderSections, RenderData.GetUnifiedBoneMap(), uint32(LODData.GetNumVertices()), MaxSpanVertices), UE::SkinningCache::RecomputeTangents::MakeSource(LODData, Colors));
	}

	TUniquePtr<FPrimitiveLOD> NewLOD = MakeUnique<FPrimitiveLOD>(LODSources[SourceHandle].NumPoseBytes);
	NewLOD->SourceHandle = SourceHandle;
	NewLOD->LODIndex = LODIndex;
	NewLOD->PrimitiveHandle = Primitive.Handle;
	NewLOD->Entries.SetNumSlots(Primitive.NumSlots, *Storage, DeferredReleases);

#if RHI_RAYTRACING
	NewLOD->bIsRayTracingSetupPending = IsRayTracingEnabled() && RenderData.bSupportRayTracing;
#endif

	const int32 LODHandle = LODs.Add(MoveTemp(NewLOD));
	LODs[LODHandle]->Handle = LODHandle;

	if (StreamSlots.IsSet() && StreamSlots->Positions)
	{
		AddVertexStreams(LODHandle, MoveTemp(StreamSlots.GetValue()), LODData);
	}

	return LODHandle;
}

bool FSkinningCache::HasVertexStreams(const FPrimitive& Primitive) const
{
	return VertexStreams && UE::SkinningCache::HasVertexStreams(Primitive.MeshKind, Primitive.Use, Primitive.bHasWPO);
}

UE::SkinningCache::RecomputeTangents::EMode FSkinningCache::GetRecomputeMode() const
{
	return UE::SkinningCache::RecomputeTangents::SelectMode(UE::SkinningCache::RecomputeTangents::ReadConfig().Mode, bIsRecomputeTangentsAvailable);
}

void FSkinningCache::AddVertexStreams(int32 LODHandle, FSkinnedGeometryVertexFactory::FStreamSlots&& StreamSlots, const FSkeletalMeshLODRenderData& LODData)
{
	const bool bHasHighPrecisionTangents = LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis();
	VertexStreams->AddLOD(LODHandle, MoveTemp(StreamSlots), bHasHighPrecisionTangents);
}

#if !UE_BUILD_SHIPPING
void FSkinningCache::Audit() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Audit);

	using namespace UE::SkinningCache;

	TArray<FString> Errors;
	uint64 UsedBytes = 0;

	const auto AuditEntries = [&Errors, &UsedBytes](const FSlotEntries& Entries, const TCHAR* Kind, int32 LODHandle)
	{
		TArray<FString> TableErrors;
		Entries.Validate(TableErrors);

		for (const FString& Error : TableErrors)
		{
			Errors.Add(FString::Printf(TEXT("LOD handle %d %s: %s"), LODHandle, Kind, *Error));
		}

		for (const FSlotEntries::FEntry& Entry : Entries.GetEntries())
		{
			UsedBytes += Entry.Block.Size;
		}
	};

	for (const TUniquePtr<FPrimitiveLOD>& LODPtr : LODs)
	{
		const FPrimitiveLOD& LOD = *LODPtr;
		const bool bIsPrimitiveTable = Primitives.IsValidIndex(LOD.PrimitiveHandle)
			&& Primitives[LOD.PrimitiveHandle]->LODHandles[LOD.LODIndex] == LOD.Handle;

		if (!bIsPrimitiveTable)
		{
			Errors.Add(FString::Printf(TEXT("LOD handle %d is not its primitive's handle of LOD %d"), LOD.Handle, LOD.LODIndex));
			continue;
		}

		AuditEntries(LOD.Entries, TEXT("entries"), LOD.Handle);
	}

#if RHI_RAYTRACING
	for (const TUniquePtr<FPrimitive>& Primitive : Primitives)
	{
		UE::SkinningCache::RayTracing::AuditPrimitive(*Primitive, LODs, Errors);
	}

	RayTracingUpdates.AuditReferencePoses(Primitives, Errors);
	RayTracingUpdates.AuditWorldPositionOffsetSlots(Primitives, VertexStreams.Get(), Errors);
#endif

	for (const FReleaseList::FBlockRelease& Release : DeferredReleases.Blocks)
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
