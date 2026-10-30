// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheAdjacencyRegistry.h"
#include "Skinning/SkinningCachePlanDemand.h"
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

void FSkinningCache::AddToRequiredStorage(TOptional<FStorage::FRequiredSize>& RequiredStorageSize, const FPrimitive& Primitive, const UE::SkinningCache::FLODRange& LODRange) const
{
	if (!RequiredStorageSize.IsSet() || !Primitive.IsSkinnedForRaster())
	{
		return;
	}

	for (int32 LODIndex = LODRange.Min; LODIndex <= LODRange.Max; ++LODIndex)
	{
		if (!Primitive.Raster.IsRasterCacheLOD(LODIndex))
		{
			continue;
		}

		if (const FPrimitiveLOD* LOD = FindLOD(Primitive, LODIndex))
		{
			const uint32 NumNewEntries = LOD->Entries.GetMaxNumNewEntries(Primitive.NumSlots, Primitive.Instances.NumInstances);
			RequiredStorageSize->AddBlocks(NumNewEntries, UE::SkinningCache::Layout::GetNumEntryBytes(LOD->NumPoseBytes, UE::SkinningCache::Layout::NumRasterPoseHalves));
			continue;
		}

		const FStaticMeshVertexBuffer& VertexBuffer = Primitive.RenderData->LODRenderData[LODIndex].StaticVertexBuffers.StaticMeshVertexBuffer;
		const uint32 NumPoseBytes = UE::HLSL::GetSkinningCacheNumPoseBytes(VertexBuffer.GetNumVertices(), VertexBuffer.GetUseHighPrecisionTangentBasis());
		const uint32 NumNewEntries = FMath::Min(Primitive.NumSlots, Primitive.Instances.NumInstances);
		RequiredStorageSize->AddBlocks(NumNewEntries, UE::SkinningCache::Layout::GetNumEntryBytes(NumPoseBytes, UE::SkinningCache::Layout::NumRasterPoseHalves));
	}
}

void FSkinningCache::SelectInstanceLODs(
	TConstArrayView<UE::SkinningCache::Views::FViewSnapshot> Views,
	int32 LODBias,
	TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData,
	TFunctionRef<UE::SkinningCache::FSingleMeshPose(int32 PrimitiveIndex)> GetSingleMeshPose,
	FUpdatePacket& Packet)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::SelectInstanceLODs);

	using namespace UE::SkinningCache;

	Packet.PoseUpdates.Init(EPoseUpdate::None, Primitives.GetMaxIndex());
	Packet.SelectableLODs.SetNum(Primitives.GetMaxIndex());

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

			AddToRequiredStorage(RequiredStorageSize, Primitive, { .Min = int8(LODIndex), .Max = int8(LODIndex) });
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
	Packet.SelectedLODs.Reserve(Selections.Num());

	for (const FSkinningCacheInstances::FSelection& Selection : Selections)
	{
		const FPrimitive& Primitive = *Primitives[PrimitiveHandles[Selection.PrimitiveIndex]];
		const bool bHasInstances = (Selection.UsedLODs.Min <= Selection.UsedLODs.Max);
		if (!bHasInstances || !Primitive.IsSkinnedForRaster())
		{
			continue;
		}

		Packet.SelectedLODs.Add({ .PrimitiveIndex = Selection.PrimitiveIndex, .LODs = Selection.UsedLODs });

		AddToRequiredStorage(RequiredStorageSize, Primitive, Selection.UsedLODs);
	}

	Packet.Capacities =
	{
		  .States = { .NumStates = Instances.GetMaxNumStates() }
		, .RequiredStorageSize = RequiredStorageSize
		, .NumDynamicMeshBoundsSlots = DynamicMeshBounds->GetNumSlots()
	};
}

namespace UE::SkinningCache::Private
{
	/** One plan's slot writes: appends each entry kind of each LOD and groups them into skin and tangent gather dispatches. */
	class FSlotWriteBuilder
	{
	public:
		struct FCounts
		{
			int32 Entries = 0;
			int32 SkinnedEntries = 0;
			int32 RestartedEntries = 0;
			int32 RepeatedSkins = 0;
		};

		FSlotWriteBuilder(FUpdatePacket& InPacket, int32 MaxSourceHandle)
			: Packet(InPacket)
		{
			if (Packet.Adjacencies)
			{
				SourceAdjacencies.SetNumZeroed(MaxSourceHandle);
			}
		}

		/** Raster kinds advance the entries with a previous pose, the ray tracing kind the others. RasterStatsSlots: the slots counted in raster stats. */
		void AppendSlotWrites(
			FSlotEntries& Entries,
			int32 SourceHandle,
			const Layout::FSlotWrite& TableSlotWrite,
			Dispatch::EEntryKind EntryKind,
			const FLODDemand& LODDemand,
			EPoseUpdate PoseUpdate,
			const TBitArray<SceneRenderingBitArrayAllocator>* RasterStatsSlots);

		void SetAdjacency(int32 SourceHandle, const RecomputeTangents::FAdjacency* Adjacency)
		{
			SourceAdjacencies[SourceHandle] = Adjacency;
		}

		void AddDispatches(const FLODSources& LODSources);

		const FCounts& GetCounts() const
		{
			return Counts;
		}

	private:
		FUpdatePacket& Packet;
		TArray<Dispatch::FSlotWriteRange, SceneRenderingAllocator> Ranges;
		TArray<const RecomputeTangents::FAdjacency*, SceneRenderingAllocator> SourceAdjacencies;
		FCounts Counts;
	};

	void FSlotWriteBuilder::AppendSlotWrites(
		FSlotEntries& Entries,
		int32 SourceHandle,
		const Layout::FSlotWrite& TableSlotWrite,
		Dispatch::EEntryKind EntryKind,
		const FLODDemand& LODDemand,
		EPoseUpdate PoseUpdate,
		const TBitArray<SceneRenderingBitArrayAllocator>* RasterStatsSlots)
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
				.bIsFirstPlanOfFrame = Packet.bIsFirstPlanOfFrame,
				.PoseUpdate = PoseUpdate
			});
			const bool bSkins = (Decision.Action == Layout::ESlotWriteAction::Skin);
			Counts.RepeatedSkins += Decision.bIsRepeatedSkin ? 1 : 0;

			if (RasterStatsSlots && (*RasterStatsSlots)[Slot])
			{
				++Counts.Entries;
				Counts.SkinnedEntries += bSkins ? 1 : 0;
			}

			if (Decision.Action != Layout::ESlotWriteAction::None)
			{
				Counts.RestartedEntries += (Decision.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS) != 0 ? 1 : 0;

				Layout::FSlotWrite SlotWrite = TableSlotWrite;
				SlotWrite.Slot = Slot;
				SlotWrite.Flags = Decision.SlotWriteFlags;
				SlotWrite.EntryOffset = Entry.Block.Offset;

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
			Entry.bHasPose = true;
		}

		if (bClearsDynamicMeshBounds)
		{
			Packet.DynamicMeshBoundsAllocator.Clear(TableSlotWrite.DynamicMeshBoundsSlot);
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
					, .Colors = RecomputeSource.Colors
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

void FSkinningCache::Plan(FRHICommandListBase& RHICmdList, FUpdatePacket& Packet, FSkinningCacheInstances::FGetSceneInstances GetSceneInstances)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Plan);

	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	CSV_CUSTOM_STAT(SkinningRasterCache, Plans, 1, ECsvCustomStatOp::Accumulate);

	FStats Stats;
	FRasterStats& RasterStats = Stats.Raster;

	bool bCompactsStorage = false;

#if RHI_RAYTRACING
	FRayTracingStats& RayTracingStats = Stats.RayTracing;
#endif

	// =========================================================================
	// Reclaim: blocks and BLASes the previous plans released, hand-offs, compaction.
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Reclaim);

#if RHI_RAYTRACING
		for (const auto& ActiveSlots : Packet.ActiveSlotsByPrimitive)
		{
			FPrimitive* Primitive = FindPrimitive(ActiveSlots.Key);
			if (Primitive && Primitive->bHasActiveSlotProvider)
			{
				UE::SkinningCache::RayTracing::SetActiveSlots(*Primitive, *ActiveSlots.Value);
			}
		}

		RayTracingUpdates.Reclaim(LODs);
#endif

		DeferredReleases.ReleaseBlocks();
		RemovedLODs.Reset();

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

				const bool bRequestsRasterEntry = bRequestsRaster && Primitive.Raster.IsRasterCacheLOD(InstanceLOD);
				const FPrimitiveLOD* LOD = bRequestsRasterEntry ? FindLOD(Primitive, InstanceLOD) : nullptr;
				PrimitiveDemand.bHasAllLODs &= (!bRequestsRasterEntry || LOD != nullptr);

				if (LOD)
				{
					FLODDemand& LODDemand = Demand.FindOrAddLOD(*LOD);
					LODDemand.RasterSlots[Slot] = true;
					LODDemand.Priorities[Slot] = FMath::Max(LODDemand.Priorities[Slot], Instance.ScreenRadiusSquared);

					if (bIsSingleMesh && bHasPoseUpdate)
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
					bHasRayTracingPriority |= (RayTracingPriority > 0.0f);
				}
#endif
			}

#if RHI_RAYTRACING
			if (bRequestsRayTracing)
			{
				const bool bNearRayTracedView = PrimitiveDemand.bHasInstances
					&& (bIsSingleMesh || !Instances.HasViews() || bHasRayTracingPriority);

				UE::SkinningCache::RayTracing::UpdateRelevance(Primitive, bNearRayTracedView);
			}
#endif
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
		UE::SkinningCache::RayTracing::AdmitSlots(Primitives, LODs, Packet.SelectableLODs, Demand, RayTracingStats);
#endif
	}

	FSlotWriteBuilder SlotWrites(Packet, LODSources.GetMaxIndex());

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
		bool bAnyMissing = false;

		for (FPrimitive* PrimitivePtr : BudgetOrder)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			const FPrimitiveDemand& PrimitiveDemand = Demand.GetPrimitive(Primitive.Handle);
			const EPoseUpdate PoseUpdate = Packet.PoseUpdates[Primitive.Handle];
			bool bIsMissingRasterEntries = false;

#if RHI_RAYTRACING
			if (Primitive.IsSkinnedForRayTracing())
			{
				UE::SkinningCache::RayTracing::RequestEntries(Primitive, LODs, Demand);
			}
#endif

			for (FPrimitiveLOD& LOD : EnumerateLODs(Primitive))
			{
				// LODs without demand release their entries and BLASes (after compaction, which released every entry, all of them).
				FLODDemand* FoundLODDemand = Demand.FindLOD(LOD.Handle);
				if (!FoundLODDemand && !LOD.HasEntries() && !bCompactsStorage)
				{
					continue;
				}

				FLODDemand& LODDemand = FoundLODDemand ? *FoundLODDemand : Demand.FindOrAddLOD(LOD);
				check(LODDemand.RasterSlots.Num() == int32(LOD.Entries.GetNumSlots()));

				// Ray traced entries animate: a BLAS reads them every frame.
				LODDemand.AnimatedSlots.CombineWithBitwiseOR(LODDemand.RayTraceSlots, EBitwiseOperatorFlags::MaintainSize);

				LOD.Entries.ResizeEntries(RHICmdList, LODDemand.RasterSlots, LODDemand.RayTraceSlots, *Storage, DeferredReleases);

				bIsMissingRasterEntries |= LOD.Entries.HasMissingRasterEntries();
				bAnyMissing |= LOD.Entries.HasMissingAllocations();

#if RHI_RAYTRACING
				bAnyMissing |= RayTracingUpdates.UpdateBLASes(RHICmdList, LOD, LODDemand.RayTraceSlots, Storage->GetBuffer(), RayTracingStats);
#endif

				Layout::FSlotWrite TableSlotWrite =
				{
					  .PrimitiveIndex = uint32(Primitive.PrimitiveIndex)
					, .BoneTransformOffset = GatherLODBoneTransforms(Packet, Primitive, LOD)
				};

				if (Packet.DeformationInputs)
				{
					const UE::DeformationInputs::FMorphDeltaOffsets MorphDeltaOffsets = Packet.DeformationInputs->FindMorphDeltaOffsets(Primitive.PrimitiveIndex, LOD.LODIndex);
					TableSlotWrite.MorphDeltaOffset = MorphDeltaOffsets.Current;
					TableSlotWrite.PreviousMorphDeltaOffset = MorphDeltaOffsets.Previous;
					TableSlotWrite.ClothSections = Packet.DeformationInputs->AppendClothSections(Primitive.PrimitiveIndex, LOD.LODIndex, Packet.ClothSections);
				}

				const bool bHasDeformationInputs = (TableSlotWrite.MorphDeltaOffset != SKINNING_CACHE_NO_MORPH_DELTAS) || (TableSlotWrite.ClothSections != 0);
				const bool bStartsDeformationInputs = bHasDeformationInputs && !LOD.bHasDeformationInputs;
				LOD.bHasDeformationInputs = bHasDeformationInputs;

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
					RasterSlotWrite.DynamicMeshBoundsSlot = Primitive.Raster.DynamicMeshBounds.GetSlot(LOD.LODIndex);

					SlotWrites.AppendSlotWrites(LOD.Entries, LOD.SourceHandle, RasterSlotWrite, RasterEntryKind, LODDemand, PoseUpdate, &LODDemand.RasterSlots);

					if (VertexStreams && LOD.Entries.GetNumSlots() == 1)
					{
						VertexStreams->AddUpdate(LOD.Handle, LOD.Entries[0], LOD.NumPoseBytes, Packet.VertexStreamUpdates);
					}
				}

				// Entries holding only the current pose: no recomputed tangents, no dynamic mesh bounds.
				if (LOD.Entries.GetNumAllocatedWithPreviousPose() != LOD.Entries.GetNumAllocated())
				{
					SlotWrites.AppendSlotWrites(LOD.Entries, LOD.SourceHandle, TableSlotWrite, Dispatch::EEntryKind::RayTracing, LODDemand, PoseUpdate, nullptr);
				}

#if RHI_RAYTRACING
				if (LOD.RayTracing)
				{
					// BLASes: built ones refit at the entry's new pose, unbuilt ones become initial build candidates.
					RayTracingUpdates.AddRefits(LOD, bStartsDeformationInputs, Demand.GetRayTracingSlots(Primitive).Priorities, BuildCandidates, RayTracingStats);
				}
#endif
			}

			const bool bHasAllRasterEntries = !bIsMissingRasterEntries;
			const ERasterMode PendingMode = Budget::SelectRasterMode(Primitive.bIsRequired, PrimitiveDemand.Admission, bHasAllRasterEntries);

			if (PendingMode != Primitive.Raster.PendingMode)
			{
				VertexFactoryChanges.Add(
				{
					  .MeshObject = Primitive.MeshObject
					, .PrimitiveIndex = Primitive.PrimitiveIndex
					, .DynamicMeshBoundsIndex = Primitive.Raster.DynamicMeshBounds.GetMeshBoundsIndex()
					, .RasterMode = PendingMode
				});
			}

			Primitive.Raster.PendingMode = PendingMode;

			if (!Primitive.IsSkinnedForRaster())
			{
				Instances.UnpublishStates(Primitive.PrimitiveIndex);
				continue;
			}

			RasterStats.CachedInstances += (PendingMode == ERasterMode::Cache) ? Primitive.Instances.NumInstances : 0;

			PublishInstanceStates(Primitive, GetSceneInstances);
		}

		CSV_CUSTOM_STAT(SkinningRasterCache, RasterModeChanges, VertexFactoryChanges.Num() - NumPendingVertexFactoryChanges, ECsvCustomStatOp::Accumulate);

		if (bAnyMissing && !bHasReportedAllocationFailure)
		{
			bHasReportedAllocationFailure = true;
			UE_LOGF(LogRenderer, Warning, "Skinning cache: failed to allocate vertex storage or a BLAS; affected instances draw inline or the reference pose and trace static geometry. Storage is retried with a backoff of up to %u plans, BLASes next plan.", FSlotEntries::MaxNumBackoffPlans);
		}
	}

	// =========================================================================
	// Finish: initial builds under the global cap, ray tracing views (after the cap), dispatches, stats.
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Finish);

#if RHI_RAYTRACING
		const bool bHasUnselectedBuilds = RayTracingUpdates.SelectInitialBuilds(LODs, BuildCandidates, bCompactsStorage);

		for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			if (Primitive.IsSkinnedForRayTracing())
			{
				UE::SkinningCache::RayTracing::PublishView(Primitive, LODs, Demand.GetRayTracingSlots(Primitive).AdmittedLODs, bHasUnselectedBuilds, RayTracingStats);
			}
		}
#endif

		SlotWrites.AddDispatches(LODSources);

		if (VertexStreams)
		{
			Packet.RemovedMeshViewLODs = VertexStreams->TakeRemovedMeshViewLODs();
		}

		const FSlotWriteBuilder::FCounts& SlotWriteCounts = SlotWrites.GetCounts();
		RasterStats.Entries = SlotWriteCounts.Entries;
		RasterStats.SkinnedEntries = SlotWriteCounts.SkinnedEntries;
		RasterStats.HeldEntries = SlotWriteCounts.Entries - SlotWriteCounts.SkinnedEntries;
		RasterStats.RestartedEntries = SlotWriteCounts.RestartedEntries;
		RasterStats.RepeatedSkins = SlotWriteCounts.RepeatedSkins;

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
}

void FSkinningCache::AdmitRasterPrimitives(TConstArrayView<FPrimitive*> BudgetOrder, UE::SkinningCache::Private::FPlanDemand& Demand, FRasterStats& Stats)
{
	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	const bool bIsInstancedRasterEnabled = UE::SkinningCache::IsRasterCacheActive();
	Budget::FRasterBudget RasterBudget(Budget::GetBudgetBytes(GSkinningCacheRasterBudgetMB));

	TArray<Budget::FRasterEntryCandidate, SceneRenderingAllocator> Candidates;

	for (FPrimitive* PrimitivePtr : BudgetOrder)
	{
		FPrimitive& Primitive = *PrimitivePtr;
		FPrimitiveDemand& PrimitiveDemand = Demand.GetPrimitive(Primitive.Handle);

		if (Primitive.IsSkinnedForRaster() && PrimitiveDemand.bHasInstances)
		{
			uint64 RequestedBytes = 0;
			for (FPrimitiveLOD& LOD : EnumerateLODs(Primitive))
			{
				const FLODDemand* LODDemand = Demand.FindLOD(LOD.Handle);
				const uint64 NumRequestedSlots = LODDemand ? uint64(LODDemand->RasterSlots.CountSetBits()) : 0;
				RequestedBytes += NumRequestedSlots * Layout::GetNumEntryBytes(LOD.NumPoseBytes, Layout::NumRasterPoseHalves);
			}

			// Single meshes opt in through their own eligibility, not the instanced switches.
			const bool bIsCacheEnabled = (Primitive.MeshKind == EMeshKind::Single) || bIsInstancedRasterEnabled;
			const bool bIsEligible = bIsCacheEnabled && PrimitiveDemand.bHasValidSlots && PrimitiveDemand.bHasAllLODs;
			PrimitiveDemand.Admission = RasterBudget.AdmitPrimitive(Primitive.bIsRequired, bIsEligible, RequestedBytes);
		}

		const Budget::ERasterAdmission Admission = PrimitiveDemand.Admission;
		Stats.CachedPrimitives += (Admission == Budget::ERasterAdmission::Cached) ? 1 : 0;
		Stats.TrimmedPrimitives += (Admission == Budget::ERasterAdmission::Trimmed) ? 1 : 0;
		Stats.RejectedPrimitives += (Admission == Budget::ERasterAdmission::Rejected) ? 1 : 0;
		Stats.IneligiblePrimitives += (Admission == Budget::ERasterAdmission::Ineligible) ? 1 : 0;

		// Draws read entries until the next scene update switches their mode: they keep all of them, uncharged.
		const bool bIsAdmitted = (Admission == Budget::ERasterAdmission::Cached) || (Admission == Budget::ERasterAdmission::Trimmed);
		const bool bIsReadingEntries = (Primitive.Raster.CurrentMode == ERasterMode::Cache);
		const bool bHasRasterDemand = (Admission != Budget::ERasterAdmission::None) && (bIsAdmitted || bIsReadingEntries);

		if (!bHasRasterDemand)
		{
			Demand.ClearRaster(EnumerateLODs(Primitive));
			continue;
		}

		if (Admission != Budget::ERasterAdmission::Trimmed)
		{
			continue;
		}

		Candidates.Reset();

		for (FPrimitiveLOD& LOD : EnumerateLODs(Primitive))
		{
			const FLODDemand* LODDemand = Demand.FindLOD(LOD.Handle);
			if (!LODDemand)
			{
				continue;
			}

			const uint32 NumEntryBytes = Layout::GetNumEntryBytes(LOD.NumPoseBytes, Layout::NumRasterPoseHalves);

			for (const uint32 Slot : EnumerateSetBits(LODDemand->RasterSlots))
			{
				Candidates.Add(
				{
					  .Priority = LODDemand->Priorities[Slot]
					, .Size = NumEntryBytes
					, .Slot = Slot
					, .LODIndex = uint16(LOD.LODIndex)
				});
			}
		}

		const int32 NumAdmitted = RasterBudget.AdmitRasterEntries(Candidates);

		for (int32 CandidateIndex = NumAdmitted; CandidateIndex < Candidates.Num(); ++CandidateIndex)
		{
			const Budget::FRasterEntryCandidate& Candidate = Candidates[CandidateIndex];
			Demand.FindLOD(Primitive.LODHandles[Candidate.LODIndex])->RasterSlots[Candidate.Slot] = false;
		}

		Stats.ReferencePoseSlots += (Candidates.Num() - NumAdmitted);
	}

	Stats.BudgetBytes = RasterBudget.GetBudgetBytes();
	Stats.EntryBytes = RasterBudget.GetAdmittedBytes();
}

uint32 FSkinningCache::GatherLODBoneTransforms(FUpdatePacket& Packet, const FPrimitive& Primitive, const FPrimitiveLOD& LOD) const
{
	if (!Primitive.IsBoneMapGatherRequired(LOD.LODIndex))
	{
		return uint32(SKINNING_CACHE_SCENE_BONE_TRANSFORMS);
	}

	const TConstArrayView<FBoneIndexType> BoneMap = LODSources.GetBoneLayout(LOD.SourceHandle).BoneMap;
	return UE::SkinningCache::GatherBoneTransforms(Packet.BoneTransforms, BoneMap, UE::SkinningCache::GetSkeletonBoneTransforms(*Primitive.MeshObject));
}

void FSkinningCache::PublishInstanceStates(const FPrimitive& Primitive, FSkinningCacheInstances::FGetSceneInstances GetSceneInstances)
{
	const bool bIsRasterFromCache = Primitive.IsRasterFromCache();

	const TConstArrayView<FSkinningCacheInstances::FInstance> PrimitiveInstances = Instances.GetInstances(Primitive.Instances);
	const TArrayView<uint32> StateWords = Instances.PublishStates(Primitive.PrimitiveIndex, Primitive.Instances, GetSceneInstances(Primitive.PrimitiveIndex));

	for (int32 InstanceIndex = 0; InstanceIndex < PrimitiveInstances.Num(); ++InstanceIndex)
	{
		const FSkinningCacheInstances::FInstance& Instance = PrimitiveInstances[InstanceIndex];
		const int32 InstanceLOD = int32(Instance.LODIndex);
		const bool bReadsEntry = bIsRasterFromCache && (Instance.Slot < Primitive.NumSlots) && Primitive.Raster.IsRasterCacheLOD(InstanceLOD);
		const FPrimitiveLOD* LOD = bReadsEntry ? FindLOD(Primitive, InstanceLOD) : nullptr;

		uint32 EntryBits = SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK;
		if (LOD)
		{
			EntryBits = UE::SkinningCache::Layout::GetInstanceStateEntryBits(LOD->Entries[Instance.Slot]);
		}

		StateWords[InstanceIndex] = FSkinningCacheInstances::PackState(Instance.LODIndex) | EntryBits;
	}
}

int32 FSkinningCache::AddLOD(FRHICommandListBase& RHICmdList, const FPrimitive& Primitive, int32 LODIndex)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::AddLOD);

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

	TUniquePtr<FPrimitiveLOD> NewLOD = MakeUnique<FPrimitiveLOD>(LODSources[SourceHandle].NumPoseBytes);
	NewLOD->SourceHandle = SourceHandle;
	NewLOD->LODIndex = LODIndex;
	NewLOD->PrimitiveHandle = Primitive.Handle;
	NewLOD->Entries.SetNumSlots(Primitive.NumSlots, *Storage, DeferredReleases);

#if RHI_RAYTRACING
	const bool bIsRayTraceable = IsRayTracingEnabled() && RenderData.bSupportRayTracing;
	NewLOD->RayTracingSetup = bIsRayTraceable ? UE::SkinningCache::Private::ERayTracingSetup::Pending : UE::SkinningCache::Private::ERayTracingSetup::Unsupported;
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
	return VertexStreams && (Primitive.MeshKind == UE::SkinningCache::EMeshKind::Single) && Primitive.IsSkinnedForRaster();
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
	using namespace UE::SkinningCache::Private;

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

#if RHI_RAYTRACING
		UE::SkinningCache::RayTracing::AuditLOD(LOD, Errors);
#endif
	}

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
