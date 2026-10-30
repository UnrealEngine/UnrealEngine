// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCache.h"

#include "GPUSkinCache.h"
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

UE::SkinningCache::FLODSourceKey UE::SkinningCache::MakeLODSourceKey(const FSkeletalMeshLODRenderData& LODData, const FSkinWeightVertexBufferInfo& SkinWeights)
{
	const FRHIShaderResourceView* WeightView = SkinWeights.InputWeightStreamSRV.GetReference();

	return
	{
		  .LODRenderData = &LODData
		, .SkinWeights = WeightView ? WeightView->GetBuffer() : nullptr
	};
}

bool UE::SkinningCache::Private::FPrimitive::IsBoneMapGatherRequired(int32 LODIndex) const
{
	return UE::SkinningCache::IsBoneMapGatherRequired(MeshKind, MeshObject->GetBoneTransformStorageMode(), LODIndex, PoseLODIndex);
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

int32 UE::SkinningCache::FLODSources::Add(const FLODSourceKey& Key, FLODSource&& Source, FBoneLayout&& BoneLayout, RecomputeTangents::FSource&& RecomputeTangents)
{
	check(!Handles.Contains(Key));

	const int32 Handle = Entries.Add(
	{
		  .Source = MoveTemp(Source)
		, .BoneLayout = MoveTemp(BoneLayout)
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

FSkinningCache::FSkinningCache(TSharedRef<FStorage> InStorage, TSharedRef<FSkinningDynamicMeshBounds> InDynamicMeshBounds, bool bUsesVertexStreams)
	: Storage(MoveTemp(InStorage))
	, DynamicMeshBounds(MoveTemp(InDynamicMeshBounds))
	, VertexStreams(bUsesVertexStreams ? MakeUnique<UE::SkinningCache::FVertexStreamBinder>() : nullptr)
{
	UE::SkinningCache::Private::AddCacheOnScreenMessage();
}

FSkinningCache::~FSkinningCache()
{
	ReportStats(FStats());
	UE::SkinningCache::Private::RemoveCacheOnScreenMessage();
}

void FSkinningCache::UpdatePrimitive(int32 PrimitiveIndex, const FPrimitiveDesc& Desc, FSkinningDynamicMeshBounds::FAllocator& DynamicMeshBoundsAllocator)
{
	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	const bool bHasSkinning = (Desc.NumSlots > 0) && (Desc.MeshObject != nullptr);
	const EUse Use = bHasSkinning ? Desc.Use : EUse::None;

	// Hand-off keys apply to a primitive's first registration since it entered the scene.
	const bool bFirstRegistration = !RegisteredPrimitives.IsValidIndex(PrimitiveIndex) || !RegisteredPrimitives[PrimitiveIndex];

	// The mesh object keeps its bounds index until a raster mode change, so a record replaced for the same mesh object passes its slots on.
	UE::SkinningDynamicMeshBounds::FRange KeptDynamicMeshBounds;

	if (FPrimitive* Primitive = FindPrimitive(PrimitiveIndex))
	{
		const bool bSameRegistration = (Primitive->Use == Use)
			&& (Primitive->MeshObject == Desc.MeshObject)
			&& (Primitive->bHasActiveSlotProvider == Desc.bHasActiveSlotProvider)
			&& (Primitive->MeshKind == Desc.MeshKind)
			&& (Primitive->bIsRequired == Desc.bIsRequired)
			&& (Primitive->Raster.LODMask == Desc.RasterLODMask);

		if (bSameRegistration)
		{
			if (Primitive->NumSlots != Desc.NumSlots)
			{
				ResizePrimitive(*Primitive, Desc.NumSlots);
			}

			return;
		}

		if (Primitive->MeshObject == Desc.MeshObject)
		{
			KeptDynamicMeshBounds = Primitive->Raster.DynamicMeshBounds;
			Primitive->Raster.DynamicMeshBounds = {};
		}

		HandOffPrimitive(PrimitiveIndex);
	}

	const bool bHasDynamicMeshBounds = FSkinningDynamicMeshBounds::IsSupported() && (Desc.MeshKind == EMeshKind::Single) && EnumHasAnyFlags(Use, EUse::Raster);
	if (!bHasDynamicMeshBounds)
	{
		DynamicMeshBounds->Free(KeptDynamicMeshBounds);
	}

	if (!Desc.MeshObject || (Use == EUse::None && Desc.RasterMode == ERasterMode::Inline))
	{
		return;
	}

	RegisteredPrimitives.PadToNum(PrimitiveIndex + 1, false);
	RegisteredPrimitives[PrimitiveIndex] = true;

	// A recreated render state takes over the removed record of the mesh object it replaces (its LODs, entries and BLASes).
	const FHandOffKey RegisteredKey
	{
		  .MeshObject = bFirstRegistration ? Desc.PreviousMeshObject : nullptr
		, .RenderData = &Desc.MeshObject->GetSkeletalMeshRenderData()
		, .NumSlots = Desc.NumSlots
		, .Use = uint8(Use)
		, .bIsRequired = Desc.bIsRequired
		, .bHasActiveSlotProvider = Desc.bHasActiveSlotProvider
	};

	TArray<FSkinnedGeometryVertexFactory::FStreamSlots, TInlineAllocator<MAX_MESH_LOD_COUNT>> HandOffStreamSlots;

	const auto MatchesRegisteredKey = [&](const TUniquePtr<FPrimitive>& Candidate)
	{
		if (!CanHandOff(Candidate->GetHandOffKey(), RegisteredKey))
		{
			return false;
		}

		HandOffStreamSlots.Reset();

		const bool bHasVertexStreams = HasVertexStreams(*Candidate);
		for (const FPrimitiveLOD& LOD : EnumerateLODs(*Candidate))
		{
			const FSkeletalMeshLODRenderData& LODData = Candidate->RenderData->LODRenderData[LOD.LODIndex];
			const FLODSourceKey SourceKey = MakeLODSourceKey(LODData, Desc.MeshObject->GetSkinWeightVertexBuffer_RenderThread(LOD.LODIndex));

			if (LODSources.GetKey(LOD.SourceHandle) != SourceKey)
			{
				return false;
			}

			if (!bHasVertexStreams)
			{
				continue;
			}

			TOptional<FSkinnedGeometryVertexFactory::FStreamSlots> StreamSlots = Desc.MeshObject->GetSkinningCacheStreamSlots(LOD.LODIndex);
			if (!StreamSlots.IsSet())
			{
				return false;
			}

			HandOffStreamSlots.Add(MoveTemp(StreamSlots.GetValue()));
		}

		return true;
	};

	const int32 HandOffIndex = (Use != EUse::None) ? HandOffPrimitives.IndexOfByPredicate(MatchesRegisteredKey) : INDEX_NONE;

	if (HandOffIndex != INDEX_NONE)
	{
		check(!KeptDynamicMeshBounds.IsSet());
		TUniquePtr<FPrimitive> AdoptedPrimitive = MoveTemp(HandOffPrimitives[HandOffIndex]);
		HandOffPrimitives.RemoveAtSwap(HandOffIndex, EAllowShrinking::No);
		++NumHandOffs;

		AdoptedPrimitive->MeshObject = Desc.MeshObject;
		FSkinningCacheInstances::InitLODRules(AdoptedPrimitive->Instances, *Desc.MeshObject);
		AdoptedPrimitive->Raster.PendingMode = Desc.RasterMode;
		AdoptedPrimitive->Raster.CurrentMode = Desc.RasterMode;
		AdoptedPrimitive->Raster.LODMask = Desc.RasterLODMask;
		AdoptedPrimitive->bAreInstancesDirty = true;
		AdoptedPrimitive->LastPoseRevision.Reset();

		int32 StreamSlotsIndex = 0;
		for (const FPrimitiveLOD& LOD : EnumerateLODs(*AdoptedPrimitive))
		{
			if (!HandOffStreamSlots.IsValidIndex(StreamSlotsIndex))
			{
				break;
			}

			FSkinnedGeometryVertexFactory::FStreamSlots& StreamSlots = HandOffStreamSlots[StreamSlotsIndex];
			++StreamSlotsIndex;

			if (!StreamSlots.Positions)
			{
				VertexStreams->RemoveLOD(LOD.Handle);
				continue;
			}

			const FSkeletalMeshLODRenderData& LODData = AdoptedPrimitive->RenderData->LODRenderData[LOD.LODIndex];
			AddVertexStreams(LOD.Handle, MoveTemp(StreamSlots), LODData);
		}

		AttachPrimitive(PrimitiveIndex, MoveTemp(AdoptedPrimitive));
		return;
	}

	TUniquePtr<FPrimitive> NewPrimitive = MakeUnique<FPrimitive>();
	NewPrimitive->RenderData = &Desc.MeshObject->GetSkeletalMeshRenderData();
	NewPrimitive->MeshObject = Desc.MeshObject;
	NewPrimitive->Use = Use;
	NewPrimitive->bIsRequired = Desc.bIsRequired;
	NewPrimitive->bHasActiveSlotProvider = Desc.bHasActiveSlotProvider;
	NewPrimitive->MeshKind = Desc.MeshKind;
	NewPrimitive->MaxLOD = NewPrimitive->RenderData->GetLastValidLODIdx();
	NewPrimitive->LODHandles.Init(INDEX_NONE, NewPrimitive->MaxLOD + 1);
	NewPrimitive->Raster.PendingMode = Desc.RasterMode;
	NewPrimitive->Raster.CurrentMode = Desc.RasterMode;
	NewPrimitive->Raster.LODMask = Desc.RasterLODMask;
	FSkinningCacheInstances::InitLODRules(NewPrimitive->Instances, *Desc.MeshObject);

	if (KeptDynamicMeshBounds.IsSet())
	{
		NewPrimitive->Raster.DynamicMeshBounds = KeptDynamicMeshBounds;
	}
	else if (bHasDynamicMeshBounds && NewPrimitive->MaxLOD != INDEX_NONE)
	{
		NewPrimitive->Raster.DynamicMeshBounds = DynamicMeshBoundsAllocator.Allocate(NewPrimitive->MaxLOD + 1);
	}

	FPrimitive& Primitive = *Primitives[AttachPrimitive(PrimitiveIndex, MoveTemp(NewPrimitive))];
	ResizePrimitive(Primitive, (Use != EUse::None) ? Desc.NumSlots : 0);
}

void FSkinningCache::RemovePrimitive(int32 PrimitiveIndex)
{
	// Its next registration is a first registration (a recreated render state that may take over a removed record).
	if (RegisteredPrimitives.IsValidIndex(PrimitiveIndex))
	{
		RegisteredPrimitives[PrimitiveIndex] = false;
	}

	HandOffPrimitive(PrimitiveIndex);
}

void FSkinningCache::HandOffPrimitive(int32 PrimitiveIndex)
{
	const int32 Handle = PrimitiveHandles.IsValidIndex(PrimitiveIndex) ? PrimitiveHandles[PrimitiveIndex] : INDEX_NONE;
	if (Handle == INDEX_NONE)
	{
		return;
	}

	PrimitiveHandles[PrimitiveIndex] = INDEX_NONE;
	Instances.UnpublishStates(PrimitiveIndex);

	for (FPrimitiveLOD& LOD : EnumerateLODs(*Primitives[Handle]))
	{
		LOD.PrimitiveHandle = INDEX_NONE;
	}

	HandOffPrimitives.Add(MoveTemp(Primitives[Handle]));
	Primitives.RemoveAt(Handle);
}

TArray<FSkinningCache::FVertexFactoryChange> FSkinningCache::TakeVertexFactoryChanges()
{
	// A primitive removed, or registered again with another mesh object, since the plan decided keeps its raster mode.
	TArray<FVertexFactoryChange> Changes;
	Changes.Reserve(VertexFactoryChanges.Num());

	for (const FVertexFactoryChange& Change : VertexFactoryChanges)
	{
		FPrimitive* Primitive = FindPrimitive(Change.PrimitiveIndex);
		if (!Primitive || Primitive->MeshObject != Change.MeshObject)
		{
			continue;
		}

		Primitive->Raster.CurrentMode = Change.RasterMode;
		Changes.Add(Change);
	}

	VertexFactoryChanges.Reset();
	return Changes;
}

void FSkinningCache::ReleaseHandOffPrimitives()
{
#if RHI_RAYTRACING
	RayTracingUpdates.CancelInitialBuilds(LODs);
#endif

	for (const TUniquePtr<FPrimitive>& Primitive : HandOffPrimitives)
	{
		Instances.FreeRange(Primitive->Instances);
		DynamicMeshBounds->Free(Primitive->Raster.DynamicMeshBounds);

		for (FPrimitiveLOD& LOD : EnumerateLODs(*Primitive))
		{
			RemoveLOD(LOD.Handle);
		}
	}

	HandOffPrimitives.Reset();
}

int32 FSkinningCache::AttachPrimitive(int32 PrimitiveIndex, TUniquePtr<FPrimitive> InPrimitive)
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

	// An adopted record brings its LODs, which point back at it.
	for (FPrimitiveLOD& LOD : EnumerateLODs(Primitive))
	{
		LOD.PrimitiveHandle = Handle;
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

	for (FPrimitiveLOD& LOD : EnumerateLODs(Primitive))
	{
		LOD.Entries.SetNumSlots(NumSlots, *Storage, DeferredReleases);

#if RHI_RAYTRACING
		RayTracingUpdates.ResizeLOD(LOD, NumSlots);
#endif
	}

#if RHI_RAYTRACING
	UE::SkinningCache::RayTracing::ResizePrimitive(Primitive, NumSlots);
#endif
}

void FSkinningCache::RemoveLOD(int32 LODHandle)
{
	FPrimitiveLOD& LOD = *LODs[LODHandle];
	LOD.Entries.SetNumSlots(0, *Storage, DeferredReleases);
	LODSources.Release(LOD.SourceHandle);

	if (VertexStreams)
	{
		VertexStreams->RemoveLOD(LODHandle);
	}

#if RHI_RAYTRACING
	if (UE::SkinningCache::Private::FLODRayTracingState* RayTracing = LOD.RayTracing.Get())
	{
		RayTracingUpdates.ReleaseGeometries(*RayTracing);
	}
#endif

	// Released by the next plan: renders of this frame may still read the LOD's resources.
	RemovedLODs.Add(MoveTemp(LODs[LODHandle]));
	LODs.RemoveAt(LODHandle);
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

UE::SkinningCache::Private::FPrimitiveLODs FSkinningCache::EnumerateLODs(const FPrimitive& Primitive)
{
	return UE::SkinningCache::Private::FPrimitiveLODs(Primitive.LODHandles, LODs);
}

const FSkinningCache::FPrimitiveLOD* FSkinningCache::FindLOD(const FPrimitive& Primitive, int32 LODIndex) const
{
	const int32 LODHandle = UE::SkinningCache::LODSelection::FindLODHandle(Primitive.LODHandles, LODIndex);
	return (LODHandle != INDEX_NONE) ? LODs[LODHandle].Get() : nullptr;
}

void FSkinningCache::PrepareStorage(FRDGBuilder& GraphBuilder)
{
	Storage->Update(GraphBuilder);
}

bool FSkinningCache::IsRasterFromCache(int32 PrimitiveIndex) const
{
	const FPrimitive* Primitive = FindPrimitive(PrimitiveIndex);
	return Primitive && Primitive->IsRasterFromCache();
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
	RayTracingUpdates.SetGatheredPrimitives(PrimitiveHandles, Primitives.GetMaxIndex(), GatheredPrimitives);
}

void FSkinningCache::GetRequests(TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::GetRequests);

	RayTracingUpdates.GetRequests(LODs, OutBuilds, OutRefits);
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

	RayTracingUpdates.AddDispatchPasses(GraphBuilder, *Storage, LODs, BuildRequests, GrantedRefitRequests, OutBuildInputs);
}

FSkinningRayTracingView FSkinningCache::GetRayTracingView(int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject) const
{
	const FPrimitive* Primitive = FindPrimitive(PrimitiveIndex);
	if (!Primitive || Primitive->MeshObject != MeshObject || !Primitive->IsSkinnedForRayTracing())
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
	View.SlotGroupInstances = RayTracing.SlotGroupInstances;
	View.SlotGroupOffsets = RayTracing.SlotGroupOffsets;
	View.StaticPoseInstanceIndices = RayTracing.StaticPoseInstanceIndices;
	View.VertexBuffers = Storage->GetPooledBuffers();
	View.StaticPoseLODIndex = Primitive->MaxLOD;
	return View;
}
#endif // RHI_RAYTRACING
