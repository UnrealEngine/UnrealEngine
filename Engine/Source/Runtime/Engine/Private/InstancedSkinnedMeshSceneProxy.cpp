// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstancedSkinnedMeshSceneProxy.h"
#include "InstancedSkeletalMeshObject.h"
#include "ComponentRecreateRenderStateContext.h"
#include "Elements/SMInstance/SMInstanceElementData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkinningSceneExtensionInterface.h"

#if RHI_RAYTRACING
#include "RayTracingInstance.h"
#include "RayTracingGeometry.h"
#endif

#if ENABLE_MESH_COMPONENT_DEBUG_RENDERING
#include "MeshComponentDebugRendering.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "SceneView.h"
#endif // ENABLE_MESH_COMPONENT_DEBUG_RENDERING

FInstancedSkinnedMeshData::FInstancedSkinnedMeshData(const FInstancedSkinnedMeshSceneProxyDesc& InMeshDesc)
{
	InstanceMinDrawDistance     = InMeshDesc.InstanceMinDrawDistance;
	InstanceStartCullDistance   = InMeshDesc.InstanceStartCullDistance;
	InstanceEndCullDistance     = InMeshDesc.InstanceEndCullDistance;
	InstanceDataSceneProxy      = InMeshDesc.InstanceDataSceneProxy;
	AnimationMinScreenSize      = InMeshDesc.AnimationMinScreenSize;

#if ENABLE_MESH_COMPONENT_DEBUG_RENDERING
	DebugDrawCollisionGeometry	= InMeshDesc.DebugDrawCollisionGeometry;
	CollisionTraceFlag			= InMeshDesc.CollisionTraceFlag;
	CollisionResponseToChannels	= InMeshDesc.CollisionResponseToChannels;
#endif
}

bool FInstancedSkinnedMeshData::GetInstanceDrawDistanceMinMax(FVector2f& OutCullRange) const
{
	if (InstanceEndCullDistance > 0)
	{
		OutCullRange = FVector2f(float(InstanceMinDrawDistance), float(InstanceEndCullDistance));
		return true;
	}
	else
	{
		OutCullRange = FVector2f(0.0f);
		return false;
	}
}

void FInstancedSkinnedMeshData::SetInstanceCullDistance_RenderThread(float StartCullDistance, float EndCullDistance)
{
	InstanceStartCullDistance = StartCullDistance;
	InstanceEndCullDistance = EndCullDistance;
}

FNaniteInstancedSkinnedMeshSceneProxy::FNaniteInstancedSkinnedMeshSceneProxy(const Nanite::FMaterialAudit& MaterialAudit, const FInstancedSkinnedMeshSceneProxyDesc& InMeshDesc, FSkeletalMeshRenderData* InRenderData)
	: Super(MaterialAudit, InMeshDesc, InRenderData, false /* bAllowScale */)
	, Data(InMeshDesc)
{
#if WITH_EDITOR
	const bool bSupportInstancePicking = HasPerInstanceHitProxies() && SMInstanceElementDataUtil::SMInstanceElementsEnabled();
	HitProxyMode = bSupportInstancePicking ? EHitProxyMode::PerInstance : EHitProxyMode::MaterialSection;

	if (HitProxyMode == EHitProxyMode::PerInstance)
	{
		if (InMeshDesc.SelectedInstances.Find(true) != INDEX_NONE)
		{
			bHasSelectedInstances = true;
			SetSelection_GameThread(true);
		}
	}
#endif

	bAlwaysHasVelocity = true;
	bInstancedSkinnedMesh = true;
	bDynamicRayTracingGeometry = false;

	SetupInstanceSceneDataBuffers(Data.InstanceDataSceneProxy.Get());
}

FInstancedSkinnedMeshSceneProxy::FInstancedSkinnedMeshSceneProxy(const FInstancedSkinnedMeshSceneProxyDesc& InMeshDesc, FSkeletalMeshRenderData* InRenderData)
	: Super(InMeshDesc, InRenderData)
	, Data(InMeshDesc)
{
#if WITH_EDITOR
	if (InMeshDesc.SelectedInstances.Find(true) != INDEX_NONE)
	{
		bHasSelectedInstances = true;
		SetSelection_GameThread(true);
	}
#endif

	bAlwaysHasVelocity = true;
	bInstancedSkinnedMesh = true;
	bDrawsAllDynamicLODs = MeshObject && static_cast<const FInstancedSkeletalMeshObject*>(MeshObject)->GetSkinningCacheState().bUsesInstanceLODs;
	bUseGpuLodSelection = NumLODs > 1 && InMeshDesc.bUseGpuLodSelection && (InMeshDesc.bRenderStatic || InRenderData->HasUnifiedBoneMap());

#if RHI_RAYTRACING
	// The cache skins with the scene extension's transforms, which only address every LOD's vertices under a unified bone map.
	bUseRayTracingCache = bHasRayTracingRepresentation && bInstancedSkinnedMesh && !bRenderStatic && InRenderData->HasUnifiedBoneMap() && IsSkinningRayTracingCacheEnabled();
	if (bUseRayTracingCache)
	{
		bRayTraceStatic = false;
	}
#endif

	SetupInstanceSceneDataBuffers(Data.InstanceDataSceneProxy.Get());
}

#if RHI_RAYTRACING

void FInstancedSkinnedMeshSceneProxy::GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector)
{
	if (!bUseRayTracingCache)
	{
		return;
	}

	const ISkinningSceneExtension* SkinningExtension = GetScene().GetSkinningSceneExtension();
	const FSkinningRayTracingView CacheView = SkinningExtension ? SkinningExtension->GetRayTracingView(MeshObject) : FSkinningRayTracingView();
	const int32 FirstResidentLOD = FMath::Max<int32>(MinLODLevel, RenderData->CurrentFirstLODIdx);
	const int32 LODIndex = CacheView.IsValid() ? CacheView.StaticPoseLODIndex : FMath::Max(MeshObject->GetRayTracingLOD(), FirstResidentLOD);

	TArray<FMeshBatch>& MeshBatches = Collector.AllocateMeshBatchArray();
	GetRayTracingMeshBatches(LODIndex, false, MeshBatches);

	// Cached slots trace their own LODs, which can have ray tracing sections when the static pose LOD has none.
	if (MeshBatches.IsEmpty() && !CacheView.IsValid())
	{
		return;
	}

	const TConstArrayView<const FSceneView*> Views = Collector.GetViews();
	const uint32 VisibilityMap = Collector.GetVisibilityMap();

	const auto AddInstance = [&Collector, &Views, VisibilityMap](FRayTracingInstance&& RayTracingInstance)
	{
		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
		{
			if (VisibilityMap & (1u << ViewIndex))
			{
				Collector.AddRayTracingInstance(ViewIndex, RayTracingInstance);
			}
		}
	};

	const auto GetSlotInstances = [&CacheView](int32 FirstSlot, int32 EndSlot)
	{
		const uint32 First = CacheView.SlotOffsets[FirstSlot];
		return CacheView.InstanceIndices.Slice(First, CacheView.SlotOffsets[EndSlot] - First);
	};

	const int32 NumSlots = CacheView.Slots.Num();

	// Slots of one LOD share batches; the fallback keeps the unmodified ones.
	TArray<TArray<FMeshBatch>*, TInlineAllocator<8>> SlotMeshBatchesByLOD;
	SlotMeshBatchesByLOD.SetNumZeroed(RenderData->LODRenderData.Num());

	for (int32 Slot = 0; Slot < NumSlots; ++Slot)
	{
		const TConstArrayView<uint32> SlotInstances = GetSlotInstances(Slot, Slot + 1);

		if (SlotInstances.IsEmpty())
		{
			continue;
		}

		// Instances of slots without geometry are in StaticPoseInstanceIndices.
		const FSkinningRayTracingSlot& CacheSlot = CacheView.Slots[Slot];

		if (!CacheSlot.Geometry || !SlotMeshBatchesByLOD.IsValidIndex(CacheSlot.LODIndex))
		{
			continue;
		}

		TArray<FMeshBatch>*& SlotMeshBatches = SlotMeshBatchesByLOD[CacheSlot.LODIndex];

		if (!SlotMeshBatches)
		{
			SlotMeshBatches = &Collector.AllocateMeshBatchArray();

			if (CacheSlot.LODIndex == LODIndex)
			{
				*SlotMeshBatches = MeshBatches;
			}
			else
			{
				GetRayTracingMeshBatches(CacheSlot.LODIndex, false, *SlotMeshBatches);
			}

			for (FMeshBatch& MeshBatch : *SlotMeshBatches)
			{
				for (FMeshBatchElement& Element : MeshBatch.Elements)
				{
					Element.VertexFactoryUserData = CacheSlot.VertexFactoryUniformBuffer;
				}
			}
		}

		// No ray tracing sections at this LOD: its instances trace nothing, as they render nothing in ray tracing at this LOD.
		if (SlotMeshBatches->IsEmpty())
		{
			continue;
		}

		FRayTracingInstance RayTracingInstance;
		RayTracingInstance.Geometry = CacheSlot.Geometry;
		// Batches bind to segments through FMeshBatch::SegmentIndex (not their array position), so sections skipped by
		// GetRayTracingMeshBatches do not shift the others; this matches the static ray tracing path.
		RayTracingInstance.MaterialsView = *SlotMeshBatches;
		RayTracingInstance.PrimitiveInstanceIndicesView = SlotInstances;
		AddInstance(MoveTemp(RayTracingInstance));
	}

	const FRayTracingGeometry& StaticGeometry = RenderData->LODRenderData[LODIndex].StaticRayTracingGeometry;

	if (StaticGeometry.IsEvicted())
	{
		// Keeps the fallback referenced so reference based residency streams it back in.
		Collector.AddReferencedGeometry(StaticGeometry.GetGeometryHandle());
	}
	else if (StaticGeometry.IsValid() && !StaticGeometry.HasPendingBuildRequest() && !MeshBatches.IsEmpty())
	{
		FRayTracingInstance RayTracingInstance;
		RayTracingInstance.Geometry = &StaticGeometry;
		RayTracingInstance.MaterialsView = MeshBatches;

		if (CacheView.IsValid())
		{
			RayTracingInstance.PrimitiveInstanceIndicesView = CacheView.StaticPoseInstanceIndices;
		}
		else
		{
			const FInstanceSceneDataBuffers* InstanceSceneDataBuffers = GetInstanceSceneDataBuffers();
			RayTracingInstance.NumTransforms = InstanceSceneDataBuffers ? InstanceSceneDataBuffers->GetNumInstances() : 0;
		}

		if (RayTracingInstance.NumTransforms > 0 || !RayTracingInstance.PrimitiveInstanceIndicesView.IsEmpty())
		{
			AddInstance(MoveTemp(RayTracingInstance));
		}
	}

	if (CacheView.IsValid())
	{
		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
		{
			if (VisibilityMap & (1u << ViewIndex))
			{
				for (FRDGPooledBuffer* VertexBuffer : CacheView.VertexBuffers)
				{
					Collector.AddRDGPooledBuffer(ViewIndex, VertexBuffer);
				}
			}
		}
	}
}

#endif // RHI_RAYTRACING

#if ENABLE_MESH_COMPONENT_DEBUG_RENDERING

namespace UE::InstancedSkinnedMesh::Private
{
	// True if a collision draw will fire for this proxy in the given view.
	static bool ShouldShowCollision(
		const FPrimitiveSceneProxy& Proxy,
		const FInstancedSkinnedMeshData& Data,
		const FEngineShowFlags& EngineShowFlags)
	{
		if (!Data.DebugDrawCollisionGeometry.IsValid())
		{
			return false;
		}

		bool bDrawSimple = false;
		bool bDrawComplex = false;
		const bool bInCollisionView = UE::MeshComponentDebugRender::IsCollisionView(
			Proxy, EngineShowFlags, Data.CollisionTraceFlag, Data.CollisionResponseToChannels,
			bDrawSimple, bDrawComplex);

		const bool bDrawSimpleWireframeCollision = EngineShowFlags.Collision && Proxy.IsCollisionEnabled()
			&& Data.CollisionTraceFlag != CTF_UseComplexAsSimple;

		return (bInCollisionView && bDrawSimple) || bDrawSimpleWireframeCollision;
	}

	static void DrawCollision(
		const FPrimitiveSceneProxy& Proxy,
		const FInstancedSkinnedMeshData& Data,
		const TArray<const FSceneView*>& Views,
		const FSceneViewFamily& ViewFamily,
		uint32 VisibilityMap,
		FMeshElementCollector& Collector)
	{
		if (!Data.DebugDrawCollisionGeometry.IsValid() || !Data.InstanceDataSceneProxy.IsValid())
		{
			return;
		}

		UE::MeshComponentDebugRender::DrawInstancedSkinnedMeshCollision(
			Proxy, Views, ViewFamily, VisibilityMap, Collector,
			*Data.DebugDrawCollisionGeometry,
			Data.CollisionTraceFlag,
			Data.CollisionResponseToChannels);
	}
}

void FNaniteInstancedSkinnedMeshSceneProxy::GetDynamicMeshElements(
	const TArray<const FSceneView*>& Views,
	const FSceneViewFamily& ViewFamily,
	uint32 VisibilityMap,
	FMeshElementCollector& Collector) const
{
	const FEngineShowFlags& EngineShowFlags = ViewFamily.EngineShowFlags;

	bool bDrawSimpleCollision = false;
	bool bDrawComplexCollision = false;
	const bool bInCollisionView = UE::MeshComponentDebugRender::IsCollisionView(
		*this, EngineShowFlags, Data.CollisionTraceFlag, Data.CollisionResponseToChannels,
		bDrawSimpleCollision, bDrawComplexCollision);

	// Collision view modes show collision instead of the mesh; the wireframe overlay is additive.
	if (!bInCollisionView)
	{
		Super::GetDynamicMeshElements(Views, ViewFamily, VisibilityMap, Collector);
	}

	UE::InstancedSkinnedMesh::Private::DrawCollision(*this, Data, Views, ViewFamily, VisibilityMap, Collector);
}

FPrimitiveViewRelevance FNaniteInstancedSkinnedMeshSceneProxy::GetViewRelevance(const FSceneView* View) const
{
	FPrimitiveViewRelevance Result = Super::GetViewRelevance(View);

	// Force dynamic relevance so GetDynamicMeshElements is invoked when collision will draw.
	if (View && View->Family && UE::InstancedSkinnedMesh::Private::ShouldShowCollision(*this, Data, View->Family->EngineShowFlags))
	{
		Result.bDrawRelevance = true;
		Result.bDynamicRelevance = true;
	}

	return Result;
}

void FInstancedSkinnedMeshSceneProxy::GetDynamicMeshElements(
	const TArray<const FSceneView*>& Views,
	const FSceneViewFamily& ViewFamily,
	uint32 VisibilityMap,
	FMeshElementCollector& Collector) const
{
	const FEngineShowFlags& EngineShowFlags = ViewFamily.EngineShowFlags;

	bool bDrawSimpleCollision = false;
	bool bDrawComplexCollision = false;
	const bool bInCollisionView = UE::MeshComponentDebugRender::IsCollisionView(
		*this, EngineShowFlags, Data.CollisionTraceFlag, Data.CollisionResponseToChannels,
		bDrawSimpleCollision, bDrawComplexCollision);

	if (!bInCollisionView)
	{
		Super::GetDynamicMeshElements(Views, ViewFamily, VisibilityMap, Collector);
	}

	UE::InstancedSkinnedMesh::Private::DrawCollision(*this, Data, Views, ViewFamily, VisibilityMap, Collector);
}

FPrimitiveViewRelevance FInstancedSkinnedMeshSceneProxy::GetViewRelevance(const FSceneView* View) const
{
	FPrimitiveViewRelevance Result = Super::GetViewRelevance(View);

	if (View && View->Family && UE::InstancedSkinnedMesh::Private::ShouldShowCollision(*this, Data, View->Family->EngineShowFlags))
	{
		Result.bDrawRelevance = true;
		Result.bDynamicRelevance = true;
	}

	return Result;
}

#endif // ENABLE_MESH_COMPONENT_DEBUG_RENDERING
