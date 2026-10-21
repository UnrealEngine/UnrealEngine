// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheAdjacencyRegistry.h"
#include "Skinning/SkinningCacheTypes.h"
#include "Skinning/SkinningDeformationInputs.h"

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

static int32 GSkinningRasterCacheAsyncCompute = 0;
static FAutoConsoleVariableRef CVarSkinningRasterCacheAsyncCompute(
	TEXT("r.Skinning.Cache.Raster.AsyncCompute"),
	GSkinningRasterCacheAsyncCompute,
	TEXT("Skins cache entries on the async compute queue when the platform supports efficient async compute."),
	ECVF_RenderThreadSafe);

#if !UE_BUILD_SHIPPING
static int32 GSkinningCacheValidateHistory = 0;
static FAutoConsoleVariableRef CVarSkinningCacheValidateHistory(
	TEXT("r.Skinning.Cache.ValidateHistory"),
	GSkinningCacheValidateHistory,
	TEXT("Reads back both poses of a few raster entries every frame and logs an error when the alternating history is wrong (a skin must keep the last frame's pose as the previous one, a hold must leave no motion)."),
	ECVF_RenderThreadSafe);
#endif

UE::SkinningCache::FLODSourceKey UE::SkinningCache::MakeLODSourceKey(const FSkeletalMeshLODRenderData& LODData, const FSkinWeightVertexBufferInfo& SkinWeights)
{
	const FRHIShaderResourceView* WeightView = SkinWeights.InputWeightStreamSRV.GetReference();

	return
	{
		  .LODRenderData = &LODData
		, .SkinWeights = WeightView ? WeightView->GetBuffer() : nullptr
	};
}

int32 UE::SkinningCache::FLODSources::AddReference(const FLODSourceKey& Key)
{
	const int32* Handle = Handles.Find(Key);
	if (!Handle)
	{
		return INDEX_NONE;
	}

	++Entries[*Handle].NumReferences;
	return *Handle;
}

int32 UE::SkinningCache::FLODSources::Add(const FLODSourceKey& Key, FLODSource&& Source, RecomputeTangents::FSource&& RecomputeTangents)
{
	check(!Handles.Contains(Key));

	const int32 Handle = Entries.Add(
	{
		  .Source = MoveTemp(Source)
		, .RecomputeTangents = MoveTemp(RecomputeTangents)
		, .Key = Key
		, .NumReferences = 1
	});
	Handles.Add(Key, Handle);
	return Handle;
}

void UE::SkinningCache::FLODSources::Release(int32 Handle)
{
	FEntry& Entry = Entries[Handle];
	check(Entry.NumReferences > 0);

	--Entry.NumReferences;
	if (Entry.NumReferences > 0)
	{
		return;
	}

	Handles.Remove(Entry.Key);
	Entries.RemoveAt(Handle);
}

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
			&& (Primitive->bRequired == Desc.bRequired)
			&& (Primitive->Raster.LODMask == Desc.RasterLODMask);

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

	const auto MatchesRegisteredKey = [this, &RegisteredKey, &Desc](const TUniquePtr<FPrimitive>& HandOffPrimitive)
	{
		if (!CanHandOff(HandOffPrimitive->GetHandOffKey(), RegisteredKey))
		{
			return false;
		}

		for (const FLODTable& LODTable : EnumerateLODTables(*HandOffPrimitive))
		{
			const FSkeletalMeshLODRenderData& LODData = HandOffPrimitive->RenderData->LODRenderData[LODTable.LODIndex];
			const FLODSourceKey SourceKey = MakeLODSourceKey(LODData, Desc.MeshObject->GetSkinWeightVertexBuffer_RenderThread(LODTable.LODIndex));

			if (LODSources.GetKey(LODTable.SourceHandle) != SourceKey)
			{
				return false;
			}
		}

		return true;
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
		AdoptedPrimitive->Raster.LODMask = Desc.RasterLODMask;
		AdoptedPrimitive->bAreInstancesDirty = true;
		AdoptedPrimitive->SelectedPoseRevision.Reset();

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
	NewPrimitive->MaxLOD = NewPrimitive->RenderData->GetLastValidLODIdx();
	NewPrimitive->LODTablesByLOD.Init(INDEX_NONE, NewPrimitive->MaxLOD + 1);
	NewPrimitive->Raster.DrawMode = DrawMode;
	NewPrimitive->Raster.LODMask = Desc.RasterLODMask;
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
	LODSources.Release(LODTable.SourceHandle);

#if RHI_RAYTRACING
	if (UE::SkinningCache::Private::FRayTracingEntries* RayTracing = LODTable.RayTracing.Get())
	{
		ReleaseRayTracingEntries(*RayTracing);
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

void FSkinningCache::ReleaseRayTracingEntries(UE::SkinningCache::Private::FRayTracingEntries& RayTracing)
{
	for (uint32 Slot = 0; Slot < uint32(RayTracing.Slots.Num()); ++Slot)
	{
		ReleaseGeometry(RayTracing, Slot);
	}

	RayTracing.Entries.SetNumSlots(0, *Storage, Releases);
}
#endif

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

void FSkinningCache::Dispatch(FRDGBuilder& GraphBuilder, const UE::SkinningCache::FSceneInputs& SceneInputs, FUpdatePacket& Packet)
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
	FRDGBufferRef DeformationInputs = Packet.DeformationInputs ? Packet.DeformationInputs->RegisterStorage(GraphBuilder) : nullptr;
	FRDGBufferRef SlotWriteBuffer = UE::SkinningCache::AddSkinPass(GraphBuilder, PassFlags, SceneInputs, Packet.SlotWriteDispatches, Packet.SlotWrites, Packet.ClothSections, Packet.RayTracingTransforms, DeformationInputs, StorageBuffer);

	if (Packet.Adjacencies)
	{
		UE::SkinningCache::RecomputeTangents::AddGatherPass(GraphBuilder, PassFlags, Packet.GatherDispatches, Packet.BuiltAdjacencies, SlotWriteBuffer, StorageBuffer);
	}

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

		const uint32 NumPoseBytes = SlotWriteDispatch.Source.NumPoseBytes;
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

	// Refits: the plan's marked slots of gathered primitives, while still built and marked (an update clears the mark, so later renders
	// of the frame skip them; a scene update can remove tables, and a reused table has no built slots before the next plan).
	RayTracingBuilds.NumRefitRequests = 0;

	for (const FSlotRef& Ref : RayTracingBuilds.Refits)
	{
		if (!LODTables.IsValidIndex(Ref.LODTableIndex))
		{
			continue;
		}

		const FLODTable& LODTable = *LODTables[Ref.LODTableIndex];
		const FRayTracingEntries* RayTracing = LODTable.RayTracing.Get();
		const int32 PrimitiveHandle = LODTable.PrimitiveHandle;
		const bool bIsGathered = RayTracingBuilds.GatheredPrimitives.IsValidIndex(PrimitiveHandle) && RayTracingBuilds.GatheredPrimitives[PrimitiveHandle];

		if (!RayTracing || !bIsGathered || !RayTracing->Slots.IsValidIndex(int32(Ref.Slot)))
		{
			continue;
		}

		const FRayTracingSlotGeometry& SlotGeometry = RayTracing->Slots[Ref.Slot];
		if (SlotGeometry.State != EBLASState::Built || !RayTracing->Geometries.Get(SlotGeometry.Geometry).GetRequiresUpdate())
		{
			continue;
		}

		AddRequest(Ref, OutRefits);
		++RayTracingBuilds.NumRefitRequests;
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
