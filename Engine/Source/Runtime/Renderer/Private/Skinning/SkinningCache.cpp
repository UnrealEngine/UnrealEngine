// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheTypes.h"

#include "Algo/AnyOf.h"
#include "Algo/Count.h"
#include "InstanceDataSceneProxy.h"
#include "LogRenderer.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SceneUniformBuffer.h"
#include "SkeletalRenderPublic.h"
#include "SkinningCacheDefinitions.h"
#include "SkinningSceneExtensionInterface.h"
#include "SkinningDefinitions.h"

#if RHI_RAYTRACING
#include "LocalVertexFactory.h"
#include "RayTracingGeometry.h"
#include "RenderUtils.h"
#endif

DECLARE_GPU_STAT(SkinningRasterCache);

#if RHI_RAYTRACING
DECLARE_DWORD_COUNTER_STAT(TEXT("Ray Tracing: Initial Build Triangles"), STAT_SkinningCacheRayTracing_InitialBuildTriangles, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Ray Tracing: Refit Candidates"), STAT_SkinningCacheRayTracing_RefitCandidates, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Ray Tracing: Refits Granted"), STAT_SkinningCacheRayTracing_RefitsGranted, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Ray Tracing: Refits Skipped"), STAT_SkinningCacheRayTracing_RefitsSkipped, STATGROUP_SkinningCache);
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

static int32 GSkinningRasterCacheAsyncCompute = 0;
static FAutoConsoleVariableRef CVarSkinningRasterCacheAsyncCompute(
	TEXT("r.Skinning.Cache.Raster.AsyncCompute"),
	GSkinningRasterCacheAsyncCompute,
	TEXT("Skins cache entries on the async compute queue when the platform supports efficient async compute."),
	ECVF_RenderThreadSafe);

#if !UE_BUILD_SHIPPING
static int32 GSkinningCacheAudit = 0;
static FAutoConsoleVariableRef CVarSkinningCacheAudit(
	TEXT("r.Skinning.Cache.Audit"),
	GSkinningCacheAudit,
	TEXT("Validates the skinning cache's entry, block and BLAS bookkeeping after every plan and logs inconsistencies as errors."),
	ECVF_RenderThreadSafe);

static int32 GSkinningCacheValidateHistory = 0;
static FAutoConsoleVariableRef CVarSkinningCacheValidateHistory(
	TEXT("r.Skinning.Cache.ValidateHistory"),
	GSkinningCacheValidateHistory,
	TEXT("Reads back both poses of a few raster entries every frame and logs an error when the alternating history is wrong (a skin must keep the last frame's pose as the previous one, a hold must leave no motion)."),
	ECVF_RenderThreadSafe);
#endif

bool FSkinningCache::IsAsyncPlanSupported() const
{
#if !UE_BUILD_SHIPPING
	if (GSkinningCacheValidateHistory != 0 || UE::SkinningInstanceLOD::IsValidationEnabled())
	{
		return false;
	}
#endif

	return Storage->HasStableBuffer();
}

#if RHI_RAYTRACING
static int32 GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame = 250000;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame(
	TEXT("r.Skinning.Cache.RayTracing.MaxInitialBuildTrianglesPerFrame"),
	GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame,
	TEXT("Maximum number of triangles of newly active instanced skinned mesh ray tracing cache slots built per frame, so mass\n")
	TEXT("activations spread over frames (slots waiting for their first build use static ray tracing geometry). Highest ray tracing priority first;\n")
	TEXT("at least one slot is built per frame while any is waiting. Primitives without built slots yet (new or recreated render states) build\n")
	TEXT("all their slots right away. Refits share the dynamic geometry budget instead. 0 = unlimited."),
	ECVF_RenderThreadSafe);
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
}

FSkinningCache::FSkinningCache(TSharedRef<FStorage> InStorage)
	: Storage(MoveTemp(InStorage))
{
	UE::SkinningCache::Private::AddCacheOnScreenMessage();
}

FSkinningCache::~FSkinningCache()
{
	ReportStats(FStats());
	UE::SkinningCache::Private::RemoveCacheOnScreenMessage();
}

void FSkinningCache::UpdatePrimitive(int32 PrimitiveIndex, const FPrimitiveDesc& Desc)
{
	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	const bool bHasSkinning = (Desc.NumSlots > 0) && (Desc.MeshObject != nullptr);
	const EUse Use = bHasSkinning ? Desc.Use : EUse::None;

	// Hand-off keys apply to a primitive's first registration since it entered the scene.
	const bool bFirstRegistration = !RegisteredPrimitives.IsValidIndex(PrimitiveIndex) || !RegisteredPrimitives[PrimitiveIndex];

	if (FPrimitive* Primitive = FindPrimitive(PrimitiveIndex))
	{
		const bool bSameRegistration = (Primitive->Use == Use)
			&& (Primitive->MeshObject == Desc.MeshObject)
			&& (Primitive->bReportsActiveSlots == Desc.bReportsActiveSlots)
			&& (Primitive->MeshKind == Desc.MeshKind)
			&& (Primitive->bRequired == Desc.bRequired);

		if (bSameRegistration)
		{
			if (Primitive->NumSlots != Desc.NumSlots)
			{
				ResizePrimitive(*Primitive, Desc.NumSlots);
			}

			return;
		}

		RemovePrimitiveRecord(PrimitiveIndex);
	}

	if (!Desc.MeshObject || (Use == EUse::None && !Desc.bUseRasterSkinningCache))
	{
		return;
	}

	RegisteredPrimitives.PadToNum(PrimitiveIndex + 1, false);
	RegisteredPrimitives[PrimitiveIndex] = true;

	const EDrawMode DrawMode = Desc.bUseRasterSkinningCache ? EDrawMode::Cache : EDrawMode::Inline;

	// A recreated render state takes over the removed record of the mesh object it replaces (its tables, entries and BLASes).
	const FHandOffKey RegisteredKey
	{
		  .MeshObject = bFirstRegistration ? Desc.PreviousMeshObject : nullptr
		, .RenderData = &Desc.MeshObject->GetSkeletalMeshRenderData()
		, .NumSlots = Desc.NumSlots
		, .Use = uint8(Use)
		, .bRequired = Desc.bRequired
		, .bReportsActiveSlots = Desc.bReportsActiveSlots
	};

	const auto MatchesRegisteredKey = [&RegisteredKey](const TUniquePtr<FPrimitive>& HandOffPrimitive)
	{
		return CanHandOff(HandOffPrimitive->GetHandOffKey(), RegisteredKey);
	};

	const int32 HandOffIndex = (Use != EUse::None) ? HandOffPrimitives.IndexOfByPredicate(MatchesRegisteredKey) : INDEX_NONE;

	if (HandOffIndex != INDEX_NONE)
	{
		TUniquePtr<FPrimitive> AdoptedPrimitive = MoveTemp(HandOffPrimitives[HandOffIndex]);
		HandOffPrimitives.RemoveAtSwap(HandOffIndex, EAllowShrinking::No);
		++NumHandOffs;

		AdoptedPrimitive->MeshObject = Desc.MeshObject;
		FSkinningCacheInstances::InitLODRules(AdoptedPrimitive->Instances, *Desc.MeshObject);
		AdoptedPrimitive->Raster.DrawMode = DrawMode;
		AdoptedPrimitive->Raster.bDrawsReadEntries = false;
		AdoptedPrimitive->bAreInstancesDirty = true;

		AddPrimitiveRecord(PrimitiveIndex, MoveTemp(AdoptedPrimitive));
		return;
	}

	TUniquePtr<FPrimitive> NewPrimitive = MakeUnique<FPrimitive>();
	NewPrimitive->RenderData = &Desc.MeshObject->GetSkeletalMeshRenderData();
	NewPrimitive->MeshObject = Desc.MeshObject;
	NewPrimitive->Use = Use;
	NewPrimitive->bRequired = Desc.bRequired;
	NewPrimitive->bReportsActiveSlots = Desc.bReportsActiveSlots;
	NewPrimitive->MeshKind = Desc.MeshKind;
	NewPrimitive->MaxLOD = LODSelection::GetMaxLOD(*NewPrimitive->RenderData);
	NewPrimitive->LODTablesByLOD.Init(INDEX_NONE, NewPrimitive->MaxLOD + 1);
	NewPrimitive->Raster.DrawMode = DrawMode;
	FSkinningCacheInstances::InitLODRules(NewPrimitive->Instances, *Desc.MeshObject);

	FPrimitive& Primitive = *Primitives[AddPrimitiveRecord(PrimitiveIndex, MoveTemp(NewPrimitive))];
	ResizePrimitive(Primitive, (Use != EUse::None) ? Desc.NumSlots : 0);
}

void FSkinningCache::RemovePrimitive(int32 PrimitiveIndex)
{
	// Its next registration is a first registration (a recreated render state that may take over a removed record).
	if (RegisteredPrimitives.IsValidIndex(PrimitiveIndex))
	{
		RegisteredPrimitives[PrimitiveIndex] = false;
	}

	RemovePrimitiveRecord(PrimitiveIndex);
}

void FSkinningCache::RemovePrimitiveRecord(int32 PrimitiveIndex)
{
	const int32 Handle = PrimitiveHandles.IsValidIndex(PrimitiveIndex) ? PrimitiveHandles[PrimitiveIndex] : INDEX_NONE;
	if (Handle == INDEX_NONE)
	{
		return;
	}

	PrimitiveHandles[PrimitiveIndex] = INDEX_NONE;
	Instances.UnpublishStates(PrimitiveIndex);

	for (FLODTable& LODTable : EnumerateLODTables(*Primitives[Handle]))
	{
		LODTable.PrimitiveHandle = INDEX_NONE;
	}

	HandOffPrimitives.Add(MoveTemp(Primitives[Handle]));
	Primitives.RemoveAt(Handle);
}

TArray<FSkinningCache::FVertexFactoryChange> FSkinningCache::TakeVertexFactoryChanges()
{
	// A primitive removed, or registered again with another mesh object, since the plan decided keeps its draw mode.
	TArray<FVertexFactoryChange> Changes = MoveTemp(VertexFactoryChanges);

	Changes.RemoveAll([this](const FVertexFactoryChange& Change)
	{
		const FPrimitive* Primitive = FindPrimitive(Change.PrimitiveIndex);
		return !Primitive || Primitive->MeshObject != Change.MeshObject;
	});

	return Changes;
}

void FSkinningCache::ReleaseHandOffPrimitives()
{
#if RHI_RAYTRACING
	CancelInitialBuilds();
#endif

	for (const TUniquePtr<FPrimitive>& Primitive : HandOffPrimitives)
	{
		Instances.FreeRange(Primitive->Instances);

		for (FLODTable& LODTable : EnumerateLODTables(*Primitive))
		{
			RemoveLODTable(LODTable.Handle);
		}
	}

	HandOffPrimitives.Reset();
}

int32 FSkinningCache::AddPrimitiveRecord(int32 PrimitiveIndex, TUniquePtr<FPrimitive> InPrimitive)
{
	if (const int32 OldNum = PrimitiveHandles.Num(); PrimitiveIndex >= OldNum)
	{
		PrimitiveHandles.AddUninitialized(PrimitiveIndex + 1 - OldNum);

		for (int32 Index = OldNum; Index <= PrimitiveIndex; ++Index)
		{
			PrimitiveHandles[Index] = INDEX_NONE;
		}
	}

	check(PrimitiveHandles[PrimitiveIndex] == INDEX_NONE);

	FPrimitive& Primitive = *InPrimitive;
	const int32 Handle = Primitives.Emplace(MoveTemp(InPrimitive));
	PrimitiveHandles[PrimitiveIndex] = Handle;

	Primitive.Handle = Handle;
	Primitive.PrimitiveIndex = PrimitiveIndex;

	// An adopted record brings its LOD tables, which point back at it.
	for (FLODTable& LODTable : EnumerateLODTables(Primitive))
	{
		LODTable.PrimitiveHandle = Handle;
	}

	return Handle;
}

FSkinningCache::FPrimitive* FSkinningCache::FindPrimitive(int32 PrimitiveIndex)
{
	const int32 Handle = PrimitiveHandles.IsValidIndex(PrimitiveIndex) ? PrimitiveHandles[PrimitiveIndex] : INDEX_NONE;
	return (Handle != INDEX_NONE) ? Primitives[Handle].Get() : nullptr;
}

const FSkinningCache::FPrimitive* FSkinningCache::FindPrimitive(int32 PrimitiveIndex) const
{
	return const_cast<FSkinningCache*>(this)->FindPrimitive(PrimitiveIndex);
}

void FSkinningCache::ResizePrimitive(FPrimitive& Primitive, uint32 NumSlots)
{
	Primitive.NumSlots = NumSlots;
	Primitive.bAreInstancesDirty = true;

	for (FLODTable& LODTable : EnumerateLODTables(Primitive))
	{
		LODTable.RasterEntries.SetNumSlots(NumSlots, *Storage, Releases);

#if RHI_RAYTRACING
		UE::SkinningCache::Private::FRayTracingEntries* RayTracing = LODTable.RayTracing.Get();
		if (!RayTracing)
		{
			continue;
		}

		for (uint32 Slot = NumSlots; Slot < uint32(RayTracing->Slots.Num()); ++Slot)
		{
			ReleaseGeometry(*RayTracing, Slot);
		}

		RayTracing->Slots.SetNum(NumSlots);
		RayTracing->Entries.SetNumSlots(NumSlots, *Storage, Releases);
#endif
	}

#if RHI_RAYTRACING
	// Primitives that do not report active slots ray trace every slot.
	Primitive.RayTracing.ProviderActiveSlots.SetNum(int32(NumSlots), !Primitive.bReportsActiveSlots);
	Primitive.RayTracing.Slots.SetNum(NumSlots);
	Primitive.RayTracing.RayTracedSlots.SetNum(NumSlots);
#endif
}

void FSkinningCache::RemoveLODTable(int32 LODTableIndex)
{
	FLODTable& LODTable = *LODTables[LODTableIndex];
	LODTable.RasterEntries.SetNumSlots(0, *Storage, Releases);

#if RHI_RAYTRACING
	if (UE::SkinningCache::Private::FRayTracingEntries* RayTracing = LODTable.RayTracing.Get())
	{
		for (uint32 Slot = 0; Slot < uint32(RayTracing->Slots.Num()); ++Slot)
		{
			ReleaseGeometry(*RayTracing, Slot);
		}

		RayTracing->Entries.SetNumSlots(0, *Storage, Releases);
	}
#endif

	// Released by the next plan: renders of this frame may still read the table's resources.
	RemovedLODTables.Add(MoveTemp(LODTables[LODTableIndex]));
	LODTables.RemoveAt(LODTableIndex);
}

#if RHI_RAYTRACING
void FSkinningCache::ReleaseGeometry(UE::SkinningCache::Private::FRayTracingEntries& RayTracing, uint32 Slot)
{
	UE::SkinningCache::Private::FRayTracingSlotGeometry& SlotGeometry = RayTracing.Slots[Slot];

	if (SlotGeometry.Geometry != INDEX_NONE)
	{
		ReleasedRayTracingGeometries.Add({ &RayTracing.Geometries, SlotGeometry.Geometry });
	}

	SlotGeometry = UE::SkinningCache::Private::FRayTracingSlotGeometry();
}
#endif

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

void FSkinningCache::MarkInstancesDirty(int32 PrimitiveIndex)
{
	if (FPrimitive* Primitive = FindPrimitive(PrimitiveIndex))
	{
		Primitive->bAreInstancesDirty = true;
	}
}

void FSkinningCache::ApplyVisibilityFeedback()
{
	TArray<const UE::SkinningCache::Private::FInstanceRange*, SceneRenderingAllocator> Ranges;
	Ranges.Reserve(Primitives.Num());

	for (const TUniquePtr<FPrimitive>& Primitive : Primitives)
	{
		Ranges.Add(&Primitive->Instances);
	}

	Instances.ApplyVisibilityFeedback(Ranges);
}

FSkinningCacheInstances::FLayoutBounds FSkinningCache::SelectInstanceLODs(
	TConstArrayView<UE::SkinningCache::Views::FViewSnapshot> Views,
	TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData,
	TConstArrayView<UE::SkinningCache::FMeshObjectUpdate> MeshObjectUpdates,
	TArray<UE::SkinningCache::EPoseUpdate, SceneRenderingAllocator>& OutPoseUpdates)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::SelectInstanceLODs);

	using namespace UE::SkinningCache;

	// Single meshes: one instance drawing the LOD of their latest update event, skinned in the plans of their update events only.
	OutPoseUpdates.Init(EPoseUpdate::None, Primitives.GetMaxIndex());

	for (const FMeshObjectUpdate& Update : MeshObjectUpdates)
	{
		FPrimitive* Primitive = FindPrimitive(Update.PrimitiveIndex);
		if (!Primitive || Primitive->MeshKind != EMeshKind::Single)
		{
			continue;
		}

		const uint8 LODIndex = uint8(FMath::Clamp(Update.LODIndex, 0, Primitive->MaxLOD));
		if (Primitive->Instances.NumInstances != 1)
		{
			Instances.ResizeRange(Primitive->Instances, 1, LODIndex);

#if RHI_RAYTRACING
			Primitive->RayTracing.SlotOffsets = { 0, 1, 1 };
			Primitive->RayTracing.InstanceIndices = { 0 };
#endif
		}

		Instances.SetRangeLOD(Primitive->Instances, LODIndex, Update.ScreenRadiusSquared);
		OutPoseUpdates[Primitive->Handle] = Update.PoseUpdate;
	}

	TArray<FSkinningCacheInstances::FSelection, SceneRenderingAllocator> Selections;

	for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
	{
		FPrimitive& Primitive = *PrimitivePtr;
		if (Primitive.Use == EUse::None || Primitive.MeshKind == EMeshKind::Single)
		{
			continue;
		}

		// Streaming bounds the instance LODs: nothing finer than the first resident (or pending) LOD and the mesh object's minimum.
		Primitive.SelectableLODs = LODSelection::GetSelectableLODRange(Primitive.MeshObject->GetMinLOD(), *Primitive.RenderData, Primitive.MaxLOD);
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
		if (!Primitive.UsesRayTracing())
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

	Instances.SelectLODs(Views, Selections, GetInstanceData);

	// Relevance reads the LODs each primitive's instances use (raster users only: ray tracing alone keeps the regular LOD selection).
	LODRanges.Reset();

	for (const FSkinningCacheInstances::FSelection& Selection : Selections)
	{
		const bool bHasInstances = (Selection.UsedLODs.Min <= Selection.UsedLODs.Max);
		if (bHasInstances && Primitives[PrimitiveHandles[Selection.PrimitiveIndex]]->UsesRaster())
		{
			LODRanges.Add({ .PrimitiveIndex = Selection.PrimitiveIndex, .LODs = Selection.UsedLODs });
		}
	}

	return { .NumStateRanges = uint32(PrimitiveHandles.Num()), .NumStates = Instances.GetNumStatesBound() };
}

void FSkinningCache::Plan(FRHICommandListBase& RHICmdList, FUpdatePacket& Packet)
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

		// Initial builds a render scheduled have run: their BLASes are built.
		for (const FSlotRef& Ref : RayTracingBuilds.Scheduled)
		{
			FRayTracingSlotGeometry* SlotGeometry = FindSlotGeometry(Ref);
			if (!SlotGeometry || SlotGeometry->State != EBLASState::Pending)
			{
				continue;
			}

			SlotGeometry->State = EBLASState::Built;

			const int32 PrimitiveHandle = LODTables[Ref.LODTableIndex]->PrimitiveHandle;
			if (PrimitiveHandle != INDEX_NONE)
			{
				Primitives[PrimitiveHandle]->RayTracing.bHasBuiltSlots = true;
			}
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
		bCompactsStorage = Storage->DecideCompaction();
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

			const FSkeletalMeshRenderData& RenderData = *Primitive.RenderData;
			Primitive.ResidentLODs = LODSelection::GetResidentLODRange(RenderData, Primitive.MaxLOD);

			// LOD tables for every resident LOD (creation is retried by later plans while a LOD is not ready).
			for (int32 LODIndex = Primitive.ResidentLODs.Min; LODIndex <= Primitive.MaxLOD; ++LODIndex)
			{
				int32& LODTableIndex = Primitive.LODTablesByLOD[LODIndex];
				if (LODTableIndex != INDEX_NONE)
				{
					continue;
				}

				TUniquePtr<FLODTable> NewLODTable = CreateLODTable(RHICmdList, *Primitive.MeshObject, LODIndex);
				if (!NewLODTable)
				{
					continue;
				}

				NewLODTable->PrimitiveHandle = Primitive.Handle;
				NewLODTable->RasterEntries.SetNumSlots(Primitive.NumSlots, *Storage, Releases);

				LODTableIndex = LODTables.Add(MoveTemp(NewLODTable));
				LODTables[LODTableIndex]->Handle = LODTableIndex;
			}

#if RHI_RAYTRACING
			if (!Primitive.UsesRayTracing())
			{
				continue;
			}

			// A ray tracing LOD bias change switches between shared raster entries and own entries: the ray tracing halves start over.
			const bool bSharingChanged = (Primitive.RayTracing.bSharesRasterEntries != bShareRasterEntries);
			Primitive.RayTracing.bSharesRasterEntries = bShareRasterEntries;

			if (bSharingChanged)
			{
				for (FRayTracingSlot& Slot : Primitive.RayTracing.Slots)
				{
					Slot = FRayTracingSlot();
				}
			}

			for (FLODTable& LODTable : EnumerateLODTables(Primitive))
			{
				if (LODTable.bRayTracingPending && LODTable.LODIndex >= Primitive.ResidentLODs.Min)
				{
					LODTable.bRayTracingPending = !InitLODTableRayTracing(LODTable, *Primitive.MeshObject, LODTable.LODIndex);
				}

				TUniquePtr<FRayTracingEntries>& RayTracing = LODTable.RayTracing;

				if (bSharingChanged && RayTracing)
				{
					for (uint32 Slot = 0; Slot < uint32(RayTracing->Slots.Num()); ++Slot)
					{
						ReleaseGeometry(*RayTracing, Slot);
					}

					RayTracing->Entries.SetNumSlots(0, *Storage, Releases);
					RemovedRayTracingEntries.Add(MoveTemp(RayTracing));
				}

				if (!LODTable.SupportsRayTracing() || RayTracing)
				{
					continue;
				}

				RayTracing = MakeUnique<FRayTracingEntries>(LODTable.NumVertices);
				RayTracing->Entries.SetNumSlots(Primitive.NumSlots, *Storage, Releases);
				RayTracing->Slots.SetNum(Primitive.NumSlots);
			}
#endif
		}
	}

	// Per-frame demand, by LOD table handle and primitive handle.
	struct FTableDemand
	{
		/** An instance reads the slot's entry of this table (whatever the budget decides). */
		TBitArray<SceneRenderingBitArrayAllocator> Read;
		TBitArray<SceneRenderingBitArrayAllocator> Raster;
		/** Raster entries skinned this frame: an instance can see them (Request), or a ray traced slot uses them (Allocate). Others hold their pose. */
		TBitArray<SceneRenderingBitArrayAllocator> Skinned;
		TBitArray<SceneRenderingBitArrayAllocator> RayTracing;
		TArray<float, SceneRenderingAllocator> Priorities;
	};

	struct FPrimitiveDemand
	{
		uint32 FirstRayTracingSlot = 0;
		/** Decided by Budget: the draw mode from the next scene update, and whether draws read entries this frame (the mode they use) or the next. */
		EDrawMode DrawMode = EDrawMode::Inline;
		bool bDrawsReadEntries = false;
		bool bHasInstances = false;
		bool bHasValidSlots = true;
		bool bHasAllTables = true;
		bool bHasBlockedEntries = false;
	};

	TArray<FTableDemand, SceneRenderingAllocator> TableDemands;
	TArray<FPrimitiveDemand, SceneRenderingAllocator> PrimitiveDemands;

	TableDemands.SetNum(LODTables.GetMaxIndex());
	PrimitiveDemands.SetNum(Primitives.GetMaxIndex());

	// A table's demand is set up the first time a phase writes it; tables no instance uses and holding no entries are skipped.
	const auto GetTableDemand = [&TableDemands](const FLODTable& LODTable) -> FTableDemand&
	{
		FTableDemand& Demand = TableDemands[LODTable.Handle];
		if (Demand.Read.Num() == 0)
		{
			const int32 NumSlots = int32(LODTable.RasterEntries.GetNumSlots());
			const bool bDemanded = false;
			Demand.Read.Init(bDemanded, NumSlots);
			Demand.Raster.Init(bDemanded, NumSlots);
			Demand.Skinned.Init(bDemanded, NumSlots);
			Demand.RayTracing.Init(bDemanded, NumSlots);
			Demand.Priorities.SetNumZeroed(NumSlots);
		}

		return Demand;
	};

	const auto IsIdleTable = [&TableDemands](const FLODTable& LODTable)
	{
		const bool bHasDemand = (TableDemands[LODTable.Handle].Read.Num() != 0);
		bool bHasRayTracingEntries = false;
#if RHI_RAYTRACING
		bHasRayTracingEntries = LODTable.RayTracing && (LODTable.RayTracing->Entries.GetNumActive() != 0);
#endif
		return !bHasDemand && LODTable.RasterEntries.GetNumActive() == 0 && !bHasRayTracingEntries;
	};

	// Budget order, built by Request: Required primitives first (they draw from the cache over budget), then the others.
	TArray<FPrimitive*, SceneRenderingAllocator> BudgetOrder;
	TArray<FPrimitive*, SceneRenderingAllocator> OptionalPrimitives;

#if RHI_RAYTRACING
	// Per ray traced slot: its largest instance screen radius in a ray traced view, and its instances' min LOD (most detail).
	TArray<float, SceneRenderingAllocator> RayTracingSlotPriorities;
	TArray<int8, SceneRenderingAllocator> RayTracingSlotMinLODs;

	struct FRayTracingSlotScratch
	{
		TArrayView<float> Priorities;
		TArrayView<int8> MinLODs;
	};

	// Views over a primitive's slots (valid until the arrays grow, so taken after a primitive's slots were added).
	const auto GetRayTracingSlotScratch = [&RayTracingSlotPriorities, &RayTracingSlotMinLODs](const FPrimitiveDemand& PrimitiveDemand, uint32 NumSlots)
	{
		const int32 FirstSlot = int32(PrimitiveDemand.FirstRayTracingSlot);

		FRayTracingSlotScratch Scratch;
		Scratch.Priorities = MakeArrayView(RayTracingSlotPriorities).Slice(FirstSlot, int32(NumSlots));
		Scratch.MinLODs = MakeArrayView(RayTracingSlotMinLODs).Slice(FirstSlot, int32(NumSlots));
		return Scratch;
	};
#endif

	// =========================================================================
	// Phase 3: Request
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Request);

		for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			FPrimitiveDemand& PrimitiveDemand = PrimitiveDemands[Primitive.Handle];

			(Primitive.bRequired ? BudgetOrder : OptionalPrimitives).Add(&Primitive);

			if (Primitive.Use == EUse::None || Primitive.NumSlots == 0)
			{
				continue;
			}

			const TConstArrayView<FSkinningCacheInstances::FInstance> PrimitiveInstances = Instances.GetInstances(Primitive.Instances);
			PrimitiveDemand.bHasInstances = !PrimitiveInstances.IsEmpty();

			const bool bRequestsRaster = Primitive.UsesRaster();
			const bool bIsSingleMesh = (Primitive.MeshKind == EMeshKind::Single);
			const bool bHasPoseUpdate = (Packet.PoseUpdates[Primitive.Handle] != EPoseUpdate::None);

#if RHI_RAYTRACING
			const bool bRequestsRayTracing = Primitive.UsesRayTracing();
			FRayTracingSlotScratch RayTracingScratch;

			if (bRequestsRayTracing)
			{
				PrimitiveDemand.FirstRayTracingSlot = uint32(RayTracingSlotPriorities.Num());
				RayTracingSlotPriorities.AddZeroed(Primitive.NumSlots);
				RayTracingSlotMinLODs.AddUninitialized(Primitive.NumSlots);

				RayTracingScratch = GetRayTracingSlotScratch(PrimitiveDemand, Primitive.NumSlots);
				for (int8& SlotMinLOD : RayTracingScratch.MinLODs)
				{
					SlotMinLOD = int8(Primitive.MaxLOD);
				}
			}
#endif

			for (const FSkinningCacheInstances::FInstance& Instance : PrimitiveInstances)
			{
				// Invalid slots only occur while switching to inline (clamped for that frame).
				PrimitiveDemand.bHasValidSlots &= (Instance.Slot < Primitive.NumSlots);

				const uint32 Slot = FMath::Min(Instance.Slot, Primitive.NumSlots - 1);
				const int32 InstanceLOD = int32(Instance.LODIndex);

				const int32 LODTableIndex = bRequestsRaster ? LODSelection::FindLODTableIndex(Primitive.LODTablesByLOD, InstanceLOD) : INDEX_NONE;
				PrimitiveDemand.bHasAllTables &= (!bRequestsRaster || LODTableIndex != INDEX_NONE);

				if (LODTableIndex != INDEX_NONE)
				{
					PrimitiveDemand.bHasBlockedEntries |= LODTables[LODTableIndex]->RasterEntries.IsAllocationBlocked();
					FTableDemand& Demand = GetTableDemand(*LODTables[LODTableIndex]);
					Demand.Read[Slot] = true;
					Demand.Raster[Slot] = true;
					Demand.Priorities[Slot] = FMath::Max(Demand.Priorities[Slot], Instance.ScreenRadiusSquared);

					const bool bSkinsSlot = bIsSingleMesh ? bHasPoseUpdate : Instance.bIsVisible;
					if (bSkinsSlot)
					{
						Demand.Skinned[Slot] = true;
					}
				}

#if RHI_RAYTRACING
				if (bRequestsRayTracing)
				{
					// Single meshes skip instance selection (no ray traced view radii): their update's screen radius ranks them.
					const float RayTracingPriority = bIsSingleMesh ? Instance.ScreenRadiusSquared : Instance.RayTracingRadiusSquared;
					RayTracingScratch.Priorities[Slot] = FMath::Max(RayTracingScratch.Priorities[Slot], RayTracingPriority);
					RayTracingScratch.MinLODs[Slot] = int8(FMath::Min(int32(RayTracingScratch.MinLODs[Slot]), InstanceLOD));
				}
#endif
			}

#if RHI_RAYTRACING
			if (bRequestsRayTracing)
			{
				const bool bNearRayTracedView = PrimitiveDemand.bHasInstances
					&& (bIsSingleMesh || !Instances.HasViews() || Algo::AnyOf(RayTracingScratch.Priorities, [](float Priority) { return Priority > 0.0f; }));

				uint32& NumPlansSinceRelevant = Primitive.RayTracing.NumPlansSinceRelevant;
				NumPlansSinceRelevant = bNearRayTracedView ? 0 : FMath::Min(NumPlansSinceRelevant + 1, RelevancePlans + 1);
			}
#endif
		}
	}

	// =========================================================================
	// Phase 4: Budget
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Budget);

		// Raster: Required primitives first (they draw from the cache over budget), then the others, each in registry order.
		{
			const bool bInstancedRasterEnabled = UE::SkinningCache::IsRasterCacheActive();
			const uint64 RasterBudgetBytes = GetBudgetBytes(GSkinningCacheRasterBudgetMB);
			uint64 RasterBytes = 0;

			RasterStats.BudgetBytes = RasterBudgetBytes;

			BudgetOrder.Append(OptionalPrimitives);

			const auto DecideDrawMode = [](const FPrimitive& Primitive, FPrimitiveDemand& PrimitiveDemand, EDrawMode DrawMode)
			{
				PrimitiveDemand.DrawMode = DrawMode;
				PrimitiveDemand.bDrawsReadEntries = Primitive.UsesRaster() && (Primitive.Raster.DrawMode == EDrawMode::Cache || DrawMode == EDrawMode::Cache);
			};

			for (FPrimitive* PrimitivePtr : BudgetOrder)
			{
				FPrimitive& Primitive = *PrimitivePtr;
				FPrimitiveDemand& PrimitiveDemand = PrimitiveDemands[Primitive.Handle];

				const auto ClearRasterDemand = [this, &Primitive, &TableDemands]()
				{
					for (FLODTable& LODTable : EnumerateLODTables(Primitive))
					{
						TBitArray<SceneRenderingBitArrayAllocator>& Raster = TableDemands[LODTable.Handle].Raster;
						Raster.SetRange(0, Raster.Num(), false);
					}
				};

				if (!Primitive.UsesRaster() || !PrimitiveDemand.bHasInstances)
				{
					DecideDrawMode(Primitive, PrimitiveDemand, Primitive.bRequired ? EDrawMode::Cache : EDrawMode::Inline);
					ClearRasterDemand();
					continue;
				}

				++RasterStats.CandidatePrimitives;

				uint64 DemandedBytes = 0;
				for (FLODTable& LODTable : EnumerateLODTables(Primitive))
				{
					const uint64 NumDemandedSlots = uint64(TableDemands[LODTable.Handle].Raster.CountSetBits());
					DemandedBytes += NumDemandedSlots * LODTable.RasterEntries.GetNumEntryBytes();
				}

				const bool bFits = (RasterBytes + DemandedBytes <= RasterBudgetBytes);

				// Required primitives over budget keep their highest priority entries; the rest draw the reference pose.
				if (Primitive.bRequired && !bFits)
				{
					TArray<Budget::FRasterEntryCandidate, SceneRenderingAllocator> Candidates;

					for (FLODTable& LODTable : EnumerateLODTables(Primitive))
					{
						const FTableDemand& Demand = TableDemands[LODTable.Handle];
						const uint32 NumEntryBytes = LODTable.RasterEntries.GetNumEntryBytes();

						for (const uint32 Slot : EnumerateSetBits(Demand.Raster))
						{
							Candidates.Add(
							{
								  .Priority = Demand.Priorities[Slot]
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

						TableDemands[Primitive.LODTablesByLOD[Candidate.LODIndex]].Raster[Candidate.Slot] = bAdmitted;
						DemandedBytes += bAdmitted ? Candidate.Size : 0;
					}

					RasterStats.ReferencePoseEntries += (Candidates.Num() - NumAdmitted);
				}

				// Single meshes opt in through their own eligibility (r.Skinning.Cache.SkeletalMeshes), not the instanced switches.
				const bool bRasterEnabled = (Primitive.MeshKind == EMeshKind::Single) || bInstancedRasterEnabled;
				const bool bCanCache = bRasterEnabled && PrimitiveDemand.bHasValidSlots && PrimitiveDemand.bHasAllTables && !PrimitiveDemand.bHasBlockedEntries;
				const bool bKeepsCache = Primitive.bRequired || (bCanCache && bFits);

				// Blocked allocations are retried while the primitive draws inline: it switches to the cache once its entries exist.
				const bool bProbesEntries = !Primitive.bRequired && bRasterEnabled && PrimitiveDemand.bHasValidSlots && PrimitiveDemand.bHasAllTables
					&& PrimitiveDemand.bHasBlockedEntries && bFits;

				RasterStats.RejectedPrimitives += (!Primitive.bRequired && bCanCache && !bFits) ? 1 : 0;
				DecideDrawMode(Primitive, PrimitiveDemand, bKeepsCache ? EDrawMode::Cache : EDrawMode::Inline);

				if (Primitive.Raster.DrawMode == EDrawMode::Inline && PrimitiveDemand.DrawMode == EDrawMode::Inline && !bProbesEntries)
				{
					ClearRasterDemand();
					continue;
				}

				// Draws reading entries this frame get all of them, also when switching to inline: such a frame may go over budget.
				RasterBytes += (PrimitiveDemand.DrawMode == EDrawMode::Cache || bProbesEntries) ? DemandedBytes : 0;
				RasterStats.CachedPrimitives += (PrimitiveDemand.DrawMode == EDrawMode::Cache) ? 1 : 0;
			}

			RasterStats.EntryBytes = RasterBytes;
		}

#if RHI_RAYTRACING
		// Ray tracing: active slots of relevant primitives, closest first; each slot's cost per LOD is its BLAS plus an entry raster does not
		// keep anyway.
		{
			const uint64 RayTracingBudgetBytes = GetBudgetBytes(GSkinningCacheRayTracingBudgetMB);

			struct FCandidateSlot
			{
				int32 PrimitiveHandle = INDEX_NONE;
				uint32 Slot = 0;
			};

			TArray<Budget::FRayTracingCandidate, SceneRenderingAllocator> Candidates;
			TArray<uint64, SceneRenderingAllocator> CandidateCosts;
			TArray<FCandidateSlot, SceneRenderingAllocator> CandidateSlots;

			for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
			{
				FPrimitive& Primitive = *PrimitivePtr;

				// Admission starts over every plan: slots that are not candidates have no admitted LOD.
				TArray<FRayTracingSlot>& RayTracingSlots = Primitive.RayTracing.Slots;
				const auto ClearAdmittedLODs = [&RayTracingSlots]()
				{
					for (FRayTracingSlot& Slot : RayTracingSlots)
					{
						Slot.AdmittedLOD = INDEX_NONE;
					}
				};

				if (!Primitive.UsesRayTracing() || Primitive.RayTracing.NumPlansSinceRelevant > RelevancePlans)
				{
					ClearAdmittedLODs();
					continue;
				}

				const FRayTracingSlotScratch RayTracingScratch = GetRayTracingSlotScratch(PrimitiveDemands[Primitive.Handle], Primitive.NumSlots);
				const bool bSharesRasterEntries = Primitive.RayTracing.bSharesRasterEntries;
				const int32 NumLODs = Primitive.MaxLOD + 1;

				for (const uint32 Slot : EnumerateSetBits(Primitive.RayTracing.ProviderActiveSlots))
				{
					const int32 FirstCost = CandidateCosts.Num();
					CandidateCosts.AddZeroed(NumLODs);
					const TArrayView<uint64> CostByLOD = MakeArrayView(CandidateCosts).Slice(FirstCost, NumLODs);

					for (FLODTable& LODTable : EnumerateLODTables(Primitive))
					{
						if (!LODTable.RayTracing)
						{
							continue;
						}

						const TBitArray<SceneRenderingBitArrayAllocator>& RasterDemand = TableDemands[LODTable.Handle].Raster;
						const bool bEntryKeptForRaster = bSharesRasterEntries && RasterDemand.IsValidIndex(int32(Slot)) && RasterDemand[Slot];
						const uint32 NumEntryBytes = bSharesRasterEntries
							? LODTable.RasterEntries.GetNumEntryBytes()
							: LODTable.RayTracing->Entries.GetNumEntryBytes();

						CostByLOD[LODTable.LODIndex] = LODTable.RayTracingBLASBytesPerSlot + (bEntryKeptForRaster ? 0 : NumEntryBytes);
					}

					const int32 RasterLOD = Primitive.SelectableLODs.Clamp(RayTracingScratch.MinLODs[Slot]);

					int32 DesiredLOD = LODSelection::SelectRayTracingLOD(
						RasterLOD,
						RayTracingLODBias,
						Primitive.MeshObject->RayTracingMinLOD,
						Primitive.SelectableLODs.Min,
						NumLODs);

					while (DesiredLOD < Primitive.MaxLOD && CostByLOD[DesiredLOD] == 0)
					{
						++DesiredLOD;
					}

					Budget::FRayTracingCandidate& Candidate = Candidates.AddDefaulted_GetRef();
					Candidate.Priority = RayTracingScratch.Priorities[Slot];
					Candidate.DesiredLOD = DesiredLOD;
					Candidate.MaxLOD = Primitive.MaxLOD;

					CandidateSlots.Add({ .PrimitiveHandle = Primitive.Handle, .Slot = Slot });
				}

				ClearAdmittedLODs();
			}

			// The cost arrays are complete: point each candidate at its slice.
			for (int32 CandidateIndex = 0, FirstCost = 0; CandidateIndex < Candidates.Num(); ++CandidateIndex)
			{
				const int32 NumLODs = Candidates[CandidateIndex].MaxLOD + 1;
				Candidates[CandidateIndex].CostByLOD = MakeArrayView(CandidateCosts).Slice(FirstCost, NumLODs);
				FirstCost += NumLODs;
			}

			TArray<int32, SceneRenderingAllocator> AdmittedLODs;
			AdmittedLODs.SetNumUninitialized(Candidates.Num());

			RayTracingStats.AdmittedBytes = Budget::AdmitRayTracingSlots(Candidates, RayTracingBudgetBytes, AdmittedLODs);
			RayTracingStats.BudgetBytes = RayTracingBudgetBytes;
			RayTracingStats.AdmittedSlots = int32(Algo::CountIf(AdmittedLODs, [](int32 LOD) { return LOD != INDEX_NONE; }));
			RayTracingStats.OverBudgetSlots = Candidates.Num() - RayTracingStats.AdmittedSlots;

			for (int32 CandidateIndex = 0; CandidateIndex < CandidateSlots.Num(); ++CandidateIndex)
			{
				const FCandidateSlot& CandidateSlot = CandidateSlots[CandidateIndex];
				Primitives[CandidateSlot.PrimitiveHandle]->RayTracing.Slots[CandidateSlot.Slot].AdmittedLOD = int8(AdmittedLODs[CandidateIndex]);
			}
		}
#endif
	}

	// =========================================================================
	// Phase 5: Allocate
	// =========================================================================
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Allocate);

#if RHI_RAYTRACING
		// Ray tracing entries: each slot's admitted LOD, and its older ray traced LOD until the admitted LOD's BLAS is built. A pass of its own:
		// a slot's requests read the BLAS state of other tables, which the table loop below changes.
		for (const TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			const FPrimitive& Primitive = *PrimitivePtr;
			if (!Primitive.UsesRayTracing())
			{
				continue;
			}

			const auto RequestRayTracing = [this, &Primitive, &GetTableDemand](int32 LODIndex, uint32 Slot)
			{
				const FLODTable* LODTable = FindLODTable(Primitive, LODIndex);
				if (LODTable && LODTable->RayTracing)
				{
					GetTableDemand(*LODTable).RayTracing[Slot] = true;
				}
			};

			for (uint32 Slot = 0; Slot < Primitive.NumSlots; ++Slot)
			{
				const FRayTracingSlot& RayTracingSlot = Primitive.RayTracing.Slots[Slot];
				RequestRayTracing(RayTracingSlot.AdmittedLOD, Slot);

				const EBLASState AdmittedState = GetBLASState(Primitive, RayTracingSlot.AdmittedLOD, Slot);
				if (LODSelection::ShouldKeepOlderLOD(RayTracingSlot.AdmittedLOD, AdmittedState, RayTracingSlot.RayTracedLOD, Primitive.SelectableLODs.Min))
				{
					RequestRayTracing(RayTracingSlot.RayTracedLOD, Slot);
				}
			}
		}
#endif

		bool bAnyMissing = false;

		// Slot tables match the decision; BLASes cover the ray traced entries (an entry that moved gets a new BLAS).
		for (TUniquePtr<FLODTable>& LODTablePtr : LODTables)
		{
			FLODTable& LODTable = *LODTablePtr;
			if (IsIdleTable(LODTable))
			{
				continue;
			}

			FTableDemand& Demand = GetTableDemand(LODTable);

			check(LODTable.PrimitiveHandle != INDEX_NONE);

#if RHI_RAYTRACING
			// Shared raster entries that ray traced slots use are skinned every frame.
			const bool bSharesRasterEntries = Primitives[LODTable.PrimitiveHandle]->RayTracing.bSharesRasterEntries;
			if (bSharesRasterEntries)
			{
				Demand.Raster.CombineWithBitwiseOR(Demand.RayTracing, EBitwiseOperatorFlags::MaintainSize);
				Demand.Skinned.CombineWithBitwiseOR(Demand.RayTracing, EBitwiseOperatorFlags::MaintainSize);
			}
#endif

			LODTable.RasterEntries.Apply(RHICmdList, Demand.Raster, *Storage, Releases);
			bAnyMissing |= LODTable.RasterEntries.HasMissingAllocations();

#if RHI_RAYTRACING
			FRayTracingEntries* RayTracing = LODTable.RayTracing.Get();
			if (!RayTracing)
			{
				continue;
			}

			if (!bSharesRasterEntries)
			{
				RayTracing->Entries.Apply(RHICmdList, Demand.RayTracing, *Storage, Releases);
				bAnyMissing |= RayTracing->Entries.HasMissingAllocations();
			}

			const FSlotTable& Entries = bSharesRasterEntries ? LODTable.RasterEntries : RayTracing->Entries;
			const uint32 NumPoseBytes = Layout::GetNumPoseBytes(LODTable.NumVertices);

			// Raster entries hold two poses; ray tracing entries hold one.
			const bool bEntriesHoldTwoPoses = bSharesRasterEntries;

			for (uint32 Slot = 0; Slot < uint32(RayTracing->Slots.Num()); ++Slot)
			{
				FRayTracingSlotGeometry& SlotGeometry = RayTracing->Slots[Slot];
				const FSlotTable::FEntry& Entry = Entries[Slot];

				// A BLAS follows its entry's current pose (Emit re-points it within the entry); an entry that moved gets a new BLAS, since a skipped
				// refit would leave hit shading reading the freed block.
				const bool bRayTraced = Demand.RayTracing[Slot] && Entry.IsActive();
				const uint32 EntryOffset = Entry.Block.Offset;
				const bool bAtSecondPose = bEntriesHoldTwoPoses && (SlotGeometry.VertexOffset == EntryOffset + NumPoseBytes);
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

		int32 NumRestartedEntries = 0;

		// Each table's slot writes form a range; ranges reading the same source buffers share a dispatch (grouped after every table emitted).
		TArray<Dispatch::FSlotWriteRange, SceneRenderingAllocator> SlotWriteRanges;
		TArray<const FLODSource*, SceneRenderingAllocator> RangeSources;

		const auto AddSlotWrites = [&Packet, &RasterStats, &NumRestartedEntries, &SlotWriteRanges, &RangeSources](
			FSlotTable& Entries,
			const FLODSource& Source,
			uint32 PrimitiveIndex,
			bool bHasPreviousPositions,
			const TBitArray<SceneRenderingBitArrayAllocator>& SkinnedSlots,
			bool bResetsHistory,
			const TBitArray<SceneRenderingBitArrayAllocator>* RasterStatsSlots)
		{
			const uint32 FirstSlotWrite = Layout::GetNumSlotWrites(Packet.SlotWrites);

			for (uint32 Slot = 0; Slot < Entries.GetNumSlots(); ++Slot)
			{
				FSlotTable::FEntry& Entry = Entries[Slot];
				if (!Entry.IsActive())
				{
					continue;
				}

				const Layout::FSlotWriteDecision Decision = Layout::DecideSlotWrite(Entry,
				{
					.bHasPreviousPositions = bHasPreviousPositions,
					.bPoseChanged = SkinnedSlots[Slot],
					.bResetsHistory = bResetsHistory
				});
				const bool bSkins = (Decision.Action == Layout::ESlotWriteAction::Skin);

				if (RasterStatsSlots && (*RasterStatsSlots)[Slot])
				{
					++RasterStats.Entries;
					++(bSkins ? RasterStats.SkinnedEntries : RasterStats.HeldEntries);
				}

				if (Decision.Action != Layout::ESlotWriteAction::None)
				{
					NumRestartedEntries += (Decision.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS) != 0 ? 1 : 0;

					Layout::AppendSlotWrite(Packet.SlotWrites,
					{
						  .Slot = Slot
						, .Flags = Decision.SlotWriteFlags
						, .EntryOffset = Entry.Block.Offset
						, .PrimitiveIndex = PrimitiveIndex
					});
				}

				Entry.CurrentPoseHalf = Decision.CurrentPoseHalf;
				Entry.bWasSkinnedLastPlan = bSkins;
				Entry.bHasPose = true;
			}

			const uint32 NumSlotWrites = Layout::GetNumSlotWrites(Packet.SlotWrites) - FirstSlotWrite;
			if (NumSlotWrites > 0)
			{
				const int32 SourceIndex = RangeSources.Add(&Source);
				SlotWriteRanges.Add(
				{
					  .SourceKey = Source.LODRenderData
					, .SourceIndex = SourceIndex
					, .FirstSlotWrite = FirstSlotWrite
					, .NumSlotWrites = NumSlotWrites
					, .bHasPreviousPositions = bHasPreviousPositions
				});
			}
		};

#if RHI_RAYTRACING
		// BLASes: built ones refit (their entry was skinned this frame), unbuilt ones wait for their initial build, closest first under the
		// triangle cap (uncapped for primitives without built slots yet). Stats count the slots before this frame's selection.
		TArray<Budget::FBuildSelectionInput, SceneRenderingAllocator> BuildInputs;
		TArray<TBitArray<>, SceneRenderingAllocator> UnbuiltSlots;

		BuildInputs.SetNum(LODTables.GetMaxIndex());
		UnbuiltSlots.SetNum(LODTables.GetMaxIndex());
#endif

		// Per table: slot writes (raster entries an instance can see or a ray traced slot uses, and own ray tracing entries) and BLAS state.
		for (TUniquePtr<FLODTable>& LODTablePtr : LODTables)
		{
			FLODTable& LODTable = *LODTablePtr;
			const FTableDemand& Demand = TableDemands[LODTable.Handle];
			if (Demand.Read.IsEmpty())
			{
				continue;
			}

			check(Demand.Read.Num() == int32(LODTable.RasterEntries.GetNumSlots()));

			check(LODTable.PrimitiveHandle != INDEX_NONE);
			const FPrimitive& Primitive = *Primitives[LODTable.PrimitiveHandle];
			const FPrimitiveDemand& PrimitiveDemand = PrimitiveDemands[LODTable.PrimitiveHandle];
			const uint32 PrimitiveIndex = uint32(Primitive.PrimitiveIndex);

			// Raster stats count the entries drawing instances read (entries only ray traced slots use count as ray tracing's).
			const bool bDrawsReadEntries = PrimitiveDemand.bDrawsReadEntries;

			AddSlotWrites(
				LODTable.RasterEntries,
				LODTable.Source,
				PrimitiveIndex,
				true,
				Demand.Skinned,
				Packet.PoseUpdates[Primitive.Handle] == EPoseUpdate::ResetsHistory,
				bDrawsReadEntries ? &Demand.Read : nullptr);

#if RHI_RAYTRACING
			FRayTracingEntries* RayTracing = LODTable.RayTracing.Get();
			if (!RayTracing)
			{
				continue;
			}

			const bool bSharesRasterEntries = Primitive.RayTracing.bSharesRasterEntries;

			// Own ray tracing entries exist only while ray traced, so every active one is skinned; ray tracing stats count them.
			if (!bSharesRasterEntries)
			{
				const bool bHasPreviousPositions = false;
				const bool bResetsHistory = false;
				AddSlotWrites(RayTracing->Entries, LODTable.Source, PrimitiveIndex, bHasPreviousPositions, Demand.RayTracing, bResetsHistory, nullptr);
			}

			TBitArray<>& Unbuilt = UnbuiltSlots[LODTable.Handle];
			Unbuilt.Init(false, RayTracing->Slots.Num());

			const FSlotTable& RayTracedEntries = bSharesRasterEntries ? LODTable.RasterEntries : RayTracing->Entries;
			const uint32 NumPoseBytes = Layout::GetNumPoseBytes(LODTable.NumVertices);

			for (int32 Slot = 0; Slot < RayTracing->Slots.Num(); ++Slot)
			{
				FRayTracingSlotGeometry& SlotGeometry = RayTracing->Slots[Slot];
				const bool bHasGeometry = (SlotGeometry.Geometry != INDEX_NONE);

				if (bHasGeometry)
				{
					FRayTracingGeometry& Geometry = RayTracing->Geometries.Get(SlotGeometry.Geometry);

					// The slot writes above moved the current pose; the next build or refit request carries its offset to the BLAS.
					SlotGeometry.VertexOffset = Layout::GetCurrentPoseOffset(RayTracedEntries[Slot], NumPoseBytes);

					if (SlotGeometry.State == EBLASState::Built)
					{
						const bool bRequiresUpdate = true;
						Geometry.SetRequiresUpdate(bRequiresUpdate);
					}
				}

				Unbuilt[Slot] = (SlotGeometry.State == EBLASState::Unbuilt);

				RayTracingStats.ActiveSlots += bHasGeometry ? 1 : 0;
				RayTracingStats.SharedSlots += (bHasGeometry && bSharesRasterEntries) ? 1 : 0;
				RayTracingStats.BuiltSlots += (SlotGeometry.State == EBLASState::Built) ? 1 : 0;
			}

			RayTracingStats.VertexBytes += uint64(RayTracing->Entries.GetNumActive()) * RayTracing->Entries.GetNumEntryBytes();
			RayTracingStats.BLASBytes += RayTracing->Geometries.GetBytes();

			Budget::FBuildSelectionInput& Input = BuildInputs[LODTable.Handle];
			Input.UnbuiltSlots = &Unbuilt;
			Input.SlotPriorities = GetRayTracingSlotScratch(PrimitiveDemand, Primitive.NumSlots).Priorities;
			Input.NumTrianglesPerSlot = LODTable.RayTracingTrianglesPerSlot;
			Input.bIsUncapped = !Primitive.RayTracing.bHasBuiltSlots;
#endif
		}

		CSV_CUSTOM_STAT(SkinningRasterCache, RestartedEntries, NumRestartedEntries, ECsvCustomStatOp::Set);

		{
			TArray<Dispatch::FSlotWriteRange> SlotWriteGroups;
			Dispatch::GroupSlotWriteRanges(SlotWriteRanges, Packet.SlotWrites, SKINNING_CACHE_NUM_SLOT_WRITE_WORDS, SlotWriteGroups);

			Packet.SlotWriteDispatches.Reserve(SlotWriteGroups.Num());
			for (const Dispatch::FSlotWriteRange& Group : SlotWriteGroups)
			{
				Packet.SlotWriteDispatches.Add(
				{
					  .Source = *RangeSources[Group.SourceIndex]
					, .FirstSlotWrite = Group.FirstSlotWrite
					, .NumSlotWrites = Group.NumSlotWrites
					, .bHasPreviousPositions = Group.bHasPreviousPositions
				});
			}
		}

#if RHI_RAYTRACING
		{
			TArray<FSlotRef> Selected;
			const uint64 MaxInitialBuildTriangles = bCompactsStorage ? 0 : uint64(FMath::Max(GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame, 0));
			Budget::SelectRayTracingInitialBuilds(BuildInputs, MaxInitialBuildTriangles, Selected);

			for (const FSlotRef& Ref : Selected)
			{
				LODTables[Ref.LODTableIndex]->RayTracing->Slots[Ref.Slot].State = EBLASState::Pending;
			}

			RayTracingBuilds.Initial = MoveTemp(Selected);
		}
#endif

		const int32 NumPendingVertexFactoryChanges = VertexFactoryChanges.Num();

		// Per primitive: what views ray trace (each slot's ray traced LOD and geometry, and the instances ray tracing the static fallback), the draw mode
		// switch applied by the next render update before draws are cached, and the instance state words (the instance's LOD and the
		// entry its draws read: its own LOD's table; without one, or while drawing inline, the reference pose).
		for (TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
		{
			FPrimitive& Primitive = *PrimitivePtr;
			const FPrimitiveDemand& PrimitiveDemand = PrimitiveDemands[Primitive.Handle];

#if RHI_RAYTRACING
			if (Primitive.UsesRayTracing())
			{
				PublishRayTracingView(Primitive);
				RayTracingStats.FallbackInstances += Primitive.RayTracing.StaticPoseInstanceIndices.Num();
			}
#endif

			if (PrimitiveDemand.DrawMode != Primitive.Raster.DrawMode)
			{
				VertexFactoryChanges.Add(
				{
					  .MeshObject = Primitive.MeshObject
					, .PrimitiveIndex = Primitive.PrimitiveIndex
					, .bUseRasterSkinningCache = (PrimitiveDemand.DrawMode == EDrawMode::Cache)
				});
			}

			const bool bDrawsReadEntries = PrimitiveDemand.bDrawsReadEntries;
			Primitive.Raster.DrawMode = PrimitiveDemand.DrawMode;

			if (!Primitive.UsesRaster())
			{
				Instances.UnpublishStates(Primitive.PrimitiveIndex);
				continue;
			}

			Primitive.Raster.bDrawsReadEntries = bDrawsReadEntries;

			if (bDrawsReadEntries && PrimitiveDemand.DrawMode == EDrawMode::Cache)
			{
				RasterStats.CachedInstances += Primitive.Instances.NumInstances;
			}

			const TConstArrayView<FSkinningCacheInstances::FInstance> PrimitiveInstances = Instances.GetInstances(Primitive.Instances);
			const TArrayView<uint32> StateWords = Instances.PublishStates(Primitive.PrimitiveIndex, Primitive.Instances);

			for (int32 InstanceIndex = 0; InstanceIndex < PrimitiveInstances.Num(); ++InstanceIndex)
			{
				const FSkinningCacheInstances::FInstance& Instance = PrimitiveInstances[InstanceIndex];
				const int32 LODTableIndex = bDrawsReadEntries ? LODSelection::FindLODTableIndex(Primitive.LODTablesByLOD, Instance.LODIndex) : INDEX_NONE;

				uint32 EntryBits = SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK;
				if (LODTableIndex != INDEX_NONE)
				{
					const uint32 Slot = FMath::Min(Instance.Slot, Primitive.NumSlots - 1);
					EntryBits = Layout::GetInstanceStateEntryBits(LODTables[LODTableIndex]->RasterEntries[Slot]);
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

UE::SkinningCache::Private::FLODTableRange FSkinningCache::EnumerateLODTables(const FPrimitive& Primitive)
{
	return UE::SkinningCache::Private::FLODTableRange(Primitive.LODTablesByLOD, LODTables);
}

const FSkinningCache::FLODTable* FSkinningCache::FindLODTable(const FPrimitive& Primitive, int32 LODIndex) const
{
	const int32 LODTableIndex = UE::SkinningCache::LODSelection::FindLODTableIndex(Primitive.LODTablesByLOD, LODIndex);
	return (LODTableIndex != INDEX_NONE) ? LODTables[LODTableIndex].Get() : nullptr;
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

void FSkinningCache::PublishRayTracingView(FPrimitive& Primitive)
{
	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	for (uint32 Slot = 0; Slot < Primitive.NumSlots; ++Slot)
	{
		FRayTracingSlot& RayTracingSlot = Primitive.RayTracing.Slots[Slot];

		const EBLASState AdmittedState = GetBLASState(Primitive, RayTracingSlot.AdmittedLOD, Slot);
		const EBLASState RayTracedState = GetBLASState(Primitive, RayTracingSlot.RayTracedLOD, Slot);
		RayTracingSlot.RayTracedLOD = int8(LODSelection::SelectRayTracedLOD(
			RayTracingSlot.AdmittedLOD,
			AdmittedState,
			RayTracingSlot.RayTracedLOD,
			RayTracedState,
			Primitive.SelectableLODs.Min));

		FSkinningRayTracingSlot& RayTracedSlot = Primitive.RayTracing.RayTracedSlots[Slot];
		RayTracedSlot = FSkinningRayTracingSlot();

		const FLODTable* RayTraced = FindLODTable(Primitive, RayTracingSlot.RayTracedLOD);
		if (!RayTraced)
		{
			continue;
		}

		RayTracedSlot.Geometry = &RayTraced->RayTracing->Geometries.Get(RayTraced->RayTracing->Slots[Slot].Geometry);
		RayTracedSlot.VertexFactoryUniformBuffer = RayTraced->RayTracingUniformBuffer.GetReference();
		RayTracedSlot.LODIndex = RayTracingSlot.RayTracedLOD;
	}

	Primitive.RayTracing.StaticPoseInstanceIndices.Reset();

	if (!Primitive.RayTracing.HasSlotGroups(Primitive.NumSlots))
	{
		return;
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
}

void FSkinningCache::CancelInitialBuilds()
{
	for (const UE::SkinningCache::FSlotRef& Ref : RayTracingBuilds.Initial)
	{
		UE::SkinningCache::Private::FRayTracingSlotGeometry* SlotGeometry = FindSlotGeometry(Ref);
		if (SlotGeometry && SlotGeometry->State == UE::SkinningCache::EBLASState::Pending)
		{
			SlotGeometry->State = UE::SkinningCache::EBLASState::Unbuilt;
		}
	}

	RayTracingBuilds.Initial.Reset();
}

UE::SkinningCache::Private::FRayTracingSlotGeometry* FSkinningCache::FindSlotGeometry(const UE::SkinningCache::FSlotRef& Ref)
{
	UE::SkinningCache::Private::FRayTracingEntries* RayTracing = LODTables.IsValidIndex(Ref.LODTableIndex) ? LODTables[Ref.LODTableIndex]->RayTracing.Get() : nullptr;
	if (!RayTracing || !RayTracing->Slots.IsValidIndex(int32(Ref.Slot)))
	{
		return nullptr;
	}

	return &RayTracing->Slots[Ref.Slot];
}
#endif

void FSkinningCache::PrepareStorage(FRDGBuilder& GraphBuilder)
{
	Storage->Update(GraphBuilder);
}

void FSkinningCache::CommitPlan(FRDGBuilder& GraphBuilder, FUpdatePacket& Packet)
{
	Storage->Update(GraphBuilder);
	Packet.StateUploadTask = Instances.Upload(GraphBuilder, Packet.StateLayoutBounds, Packet.PlanTask);

#if !UE_BUILD_SHIPPING
	if (UE::SkinningInstanceLOD::IsValidationEnabled())
	{
		// Validation turns the async plan off; the upload task fills the words compared here.
		Packet.StateUploadTask.Wait();

		// Only words of tracked instances are compared; free ranges hold stale words.
		const TConstArrayView<uint32> UploadedWords = Instances.GetUploadedStateWords();
		TBitArray<> Tracked(false, UploadedWords.Num());

		for (const TUniquePtr<FPrimitive>& Primitive : Primitives)
		{
			const UE::SkinningCache::Private::FInstanceRange& Range = Primitive->Instances;
			if (Range.NumInstances > 0)
			{
				Tracked.SetRange(int32(Range.FirstInstance), int32(Range.NumInstances), true);
			}
		}

		StateValidation.Validate(GraphBuilder, UploadedWords, Tracked, Instances.GetStateDataBuffer(), Instances.GetUploadedFirstStateWord());
	}
	else
	{
		StateValidation.Reset(GraphBuilder.RHICmdList);
	}
#endif
}

void FSkinningCache::Dispatch(FRDGBuilder& GraphBuilder, TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer, FUpdatePacket& Packet)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Dispatch);

	if (Packet.bIsSkinPassAdded)
	{
		return;
	}

	Packet.bIsSkinPassAdded = true;

	FRDGBufferRef StorageBuffer = Storage->Register(GraphBuilder);
	if (!StorageBuffer)
	{
		return;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, SkinningRasterCache, "SkinningCache");

	const bool bUsesAsyncCompute = (GSkinningRasterCacheAsyncCompute != 0) && GSupportsEfficientAsyncCompute;
	const ERDGPassFlags PassFlags = bUsesAsyncCompute ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute;

	// The plan may still be filling the slot write dispatches and slot writes: the pass reads them when it executes.
	UE::SkinningCache::AddSkinPass(GraphBuilder, PassFlags, SceneUniformBuffer, Packet.SlotWriteDispatches, Packet.SlotWrites, StorageBuffer);

#if !UE_BUILD_SHIPPING
	ValidateHistory(GraphBuilder, Packet, StorageBuffer);
#endif
}

#if !UE_BUILD_SHIPPING
void FSkinningCache::ValidateHistory(FRDGBuilder& GraphBuilder, const FUpdatePacket& Packet, FRDGBufferRef StorageBuffer)
{
	if (GSkinningCacheValidateHistory == 0)
	{
		HistoryValidation.Reset(GraphBuilder.RHICmdList);
		return;
	}

	// Validation turns the async plan off, so the plan's slot writes are complete.
	TArray<FSkinningCacheHistoryValidation::FSample, TInlineAllocator<FSkinningCacheHistoryValidation::MaxSamplesPerFrame>> Samples;

	for (const UE::SkinningCache::FSlotWriteDispatch& SlotWriteDispatch : Packet.SlotWriteDispatches)
	{
		if (!SlotWriteDispatch.bHasPreviousPositions)
		{
			continue;
		}

		const uint32 NumPoseBytes = UE::SkinningCache::Layout::GetNumPoseBytes(SlotWriteDispatch.Source.NumVertices);
		const uint32 EndSlotWrite = SlotWriteDispatch.FirstSlotWrite + SlotWriteDispatch.NumSlotWrites;

		for (uint32 SlotWriteIndex = SlotWriteDispatch.FirstSlotWrite; SlotWriteIndex < EndSlotWrite; ++SlotWriteIndex)
		{
			if (Samples.Num() == FSkinningCacheHistoryValidation::MaxSamplesPerFrame)
			{
				break;
			}

			const UE::SkinningCache::Layout::FSlotWrite SlotWrite = UE::SkinningCache::Layout::GetSlotWrite(Packet.SlotWrites, SlotWriteIndex);
			Samples.Add(
			{
				  .EntryOffset = SlotWrite.EntryOffset
				, .NumVertices = SlotWriteDispatch.Source.NumVertices
				, .NumPoseBytes = NumPoseBytes
				, .SlotWriteFlags = SlotWrite.Flags
			});
		}
	}

	HistoryValidation.Validate(GraphBuilder, StorageBuffer, Samples);
}
#endif

bool FSkinningCache::HasRasterEntriesForDraws(int32 PrimitiveIndex) const
{
	const FPrimitive* Primitive = FindPrimitive(PrimitiveIndex);
	return Primitive && Primitive->Raster.bDrawsReadEntries;
}

bool FSkinningCache::SupportsRayTracing() const
{
#if RHI_RAYTRACING
	return Storage->HasStableBuffer();
#else
	return false;
#endif
}

#if RHI_RAYTRACING
void FSkinningCache::SetGatheredPrimitives(TConstArrayView<SceneData::FPrimitiveId> GatheredPrimitives)
{
	RayTracingBuilds.GatheredPrimitives.Init(false, Primitives.GetMaxIndex());

	for (SceneData::FPrimitiveId ScenePrimitiveId : GatheredPrimitives)
	{
		const int32 Handle = PrimitiveHandles.IsValidIndex(ScenePrimitiveId.Index) ? PrimitiveHandles[ScenePrimitiveId.Index] : INDEX_NONE;
		if (Handle != INDEX_NONE)
		{
			RayTracingBuilds.GatheredPrimitives[Handle] = true;
		}
	}
}

void FSkinningCache::GetRequests(TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::GetRequests);

	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	const auto AddRequest = [this](const FSlotRef& Ref, TArray<FRayTracingExternalUpdateRequest>& OutRequests)
	{
		check(LODTables.IsValidIndex(Ref.LODTableIndex));
		FRayTracingEntries& RayTracing = *LODTables[Ref.LODTableIndex]->RayTracing;

		// A slot shared across the scene has no view distance.
		const FRayTracingSlotGeometry& SlotGeometry = RayTracing.Slots[Ref.Slot];
		FRayTracingExternalUpdateRequest& Request = OutRequests.AddDefaulted_GetRef();
		Request.Geometry = &RayTracing.Geometries.Get(SlotGeometry.Geometry);
		Request.VertexBufferOffset = SlotGeometry.VertexOffset;
		Request.Priority = 0.5f;
		Request.UserData = Layout::PackSlotRef(Ref);
	};

	// The frame's initial builds go to the first render that ray traces (AddDispatchPasses hands them over).
	for (const FSlotRef& Ref : RayTracingBuilds.Initial)
	{
		AddRequest(Ref, OutBuilds);
	}

	// Refits: built slots of gathered primitives whose BLAS the plan marked (cleared once updated, so later renders of the frame skip them).
	RayTracingBuilds.NumRefitRequests = 0;

	for (const TUniquePtr<FLODTable>& LODTable : LODTables)
	{
		const FRayTracingEntries* RayTracing = LODTable->RayTracing.Get();
		const int32 PrimitiveHandle = LODTable->PrimitiveHandle;
		const bool bIsGathered = RayTracingBuilds.GatheredPrimitives.IsValidIndex(PrimitiveHandle) && RayTracingBuilds.GatheredPrimitives[PrimitiveHandle];

		if (!RayTracing || !bIsGathered)
		{
			continue;
		}

		for (int32 Slot = 0; Slot < RayTracing->Slots.Num(); ++Slot)
		{
			const FRayTracingSlotGeometry& SlotGeometry = RayTracing->Slots[Slot];
			if (SlotGeometry.State != EBLASState::Built || !RayTracing->Geometries.Get(SlotGeometry.Geometry).GetRequiresUpdate())
			{
				continue;
			}

			AddRequest({ .LODTableIndex = LODTable->Handle, .Slot = uint32(Slot) }, OutRefits);
			++RayTracingBuilds.NumRefitRequests;
		}
	}

	INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_RefitCandidates, RayTracingBuilds.NumRefitRequests);
	CSV_CUSTOM_STAT(SkinningCache, RefitCandidates, int32(RayTracingBuilds.NumRefitRequests), ECsvCustomStatOp::Accumulate);
}

void FSkinningCache::AddDispatchPasses(
	FRDGBuilder& GraphBuilder,
	ERDGPassFlags ComputePassFlags,
	const TRDGUniformBufferRef<FSceneUniformParameters>& SceneUniformBuffer,
	TConstArrayView<FRayTracingExternalUpdateRequest> BuildRequests,
	TConstArrayView<FRayTracingExternalUpdateRequest> GrantedRefitRequests,
	TArray<FRDGBufferRef, SceneRenderingAllocator>& OutBuildInputs)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::AddDispatchPasses);

	checkf(BuildRequests.Num() == RayTracingBuilds.Initial.Num(), TEXT("The dynamic geometry manager builds every requested initial build."));

	// The frame's skin pass wrote the entries (the first renderer's graph); the builds read the storage.
	if (!BuildRequests.IsEmpty() || !GrantedRefitRequests.IsEmpty())
	{
		OutBuildInputs.Add(Storage->Register(GraphBuilder));
	}

	for (const FRayTracingExternalUpdateRequest& Request : GrantedRefitRequests)
	{
		Request.Geometry->SetRequiresUpdate(false);
	}

	// Built from this frame; the next plan marks them built.
	uint64 NumInitialBuildTriangles = 0;
	for (const UE::SkinningCache::FSlotRef& Ref : RayTracingBuilds.Initial)
	{
		check(LODTables.IsValidIndex(Ref.LODTableIndex));
		NumInitialBuildTriangles += LODTables[Ref.LODTableIndex]->RayTracingTrianglesPerSlot;
	}

	RayTracingBuilds.Scheduled.Append(RayTracingBuilds.Initial);
	RayTracingBuilds.Initial.Reset();

	const int32 NumSkippedRefits = int32(RayTracingBuilds.NumRefitRequests) - GrantedRefitRequests.Num();

	INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_InitialBuildTriangles, NumInitialBuildTriangles);
	INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_RefitsGranted, GrantedRefitRequests.Num());
	INC_DWORD_STAT_BY(STAT_SkinningCacheRayTracing_RefitsSkipped, NumSkippedRefits);
	CSV_CUSTOM_STAT(SkinningCache, InitialBuildTriangles, int32(NumInitialBuildTriangles), ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT(SkinningCache, RefitsGranted, GrantedRefitRequests.Num(), ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT(SkinningCache, RefitsSkipped, NumSkippedRefits, ECsvCustomStatOp::Accumulate);
}

FSkinningRayTracingView FSkinningCache::GetRayTracingView(int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject) const
{
	const FPrimitive* Primitive = FindPrimitive(PrimitiveIndex);
	if (!Primitive || Primitive->MeshObject != MeshObject || !Primitive->UsesRayTracing())
	{
		return {};
	}

	// The slot grouping exists once the primitive's instances were grouped (SelectInstanceLODs).
	const UE::SkinningCache::Private::FRayTracingState& RayTracing = Primitive->RayTracing;
	if (!RayTracing.HasSlotGroups(Primitive->NumSlots))
	{
		return {};
	}

	FSkinningRayTracingView View;
	View.Slots = RayTracing.RayTracedSlots;
	View.InstanceIndices = RayTracing.InstanceIndices;
	View.SlotOffsets = RayTracing.SlotOffsets;
	View.StaticPoseInstanceIndices = RayTracing.StaticPoseInstanceIndices;
	View.VertexBuffers = Storage->GetPooledBuffers();
	View.StaticPoseLODIndex = Primitive->MaxLOD;
	return View;
}
#endif // RHI_RAYTRACING

TUniquePtr<FSkinningCache::FLODTable> FSkinningCache::CreateLODTable(FRHICommandListBase& RHICmdList, const FSkeletalMeshObject& MeshObject, int32 LODIndex) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::CreateLODTable);

	// Transforms are laid out by the unified bone map, which is the only layout valid for a LOD other than the rendered one.
	const FSkeletalMeshRenderData& RenderData = MeshObject.GetSkeletalMeshRenderData();
	const bool bHasVertices = RenderData.LODRenderData.IsValidIndex(LODIndex) && RenderData.LODRenderData[LODIndex].GetNumVertices() > 0;

	if (!bHasVertices || !RenderData.HasUnifiedBoneMap())
	{
		return nullptr;
	}

	const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
	const uint64 MaxDispatchVertices = uint64(GRHIMaxDispatchThreadGroupsPerDimension.X) * UE::SkinningCache::SkinThreadGroupSize;

	if (uint64(LODData.GetNumVertices()) > MaxDispatchVertices)
	{
		return nullptr;
	}

	// Not ready yet (here and below): UpdateResidency tries again next plan.
	TUniquePtr<FLODTable> LODTable = MakeUnique<FLODTable>(LODData.GetNumVertices());
	if (!LODTable->Source.Init(RHICmdList, LODData))
	{
		return nullptr;
	}

	LODTable->LODIndex = LODIndex;

#if RHI_RAYTRACING
	LODTable->bRayTracingPending = IsRayTracingEnabled() && RenderData.bSupportRayTracing;
#endif

	return LODTable;
}

#if RHI_RAYTRACING
bool FSkinningCache::InitLODTableRayTracing(FLODTable& LODTable, const FSkeletalMeshObject& MeshObject, int32 LODIndex) const
{
	const FSkeletalMeshRenderData& RenderData = MeshObject.GetSkeletalMeshRenderData();
	const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
	const FVertexFactory* VertexFactory = MeshObject.GetStaticSkinVertexFactory(LODIndex, 0, ESkinVertexFactoryMode::RayTracing);
	const FRawStaticIndexBuffer16or32Interface* IndexBuffer = LODData.MultiSizeIndexContainer.GetIndexBuffer();

	if (!VertexFactory || VertexFactory->GetType() != &FLocalVertexFactory::StaticType || !IndexBuffer)
	{
		return true;
	}

	// Not ready yet: UpdateResidency tries again next plan; the raster part of the table is unaffected.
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
	const uint32 NumPoseBytes = UE::SkinningCache::Layout::GetNumPoseBytes(LODData.GetNumVertices());
	const uint32 NumPoseViewVertices = FMath::DivideAndRoundUp(NumPoseBytes, uint32(SKINNING_CACHE_NUM_POSITION_BYTES));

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
	// The pose size locates the tangents.
	UniformParameters.Flags |= UE::HLSL::PackSkinningCacheVertexFactoryFlags(NumPoseBytes);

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
		const uint32 NumPoseBytes = Layout::GetNumPoseBytes(LODTable.NumVertices);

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
