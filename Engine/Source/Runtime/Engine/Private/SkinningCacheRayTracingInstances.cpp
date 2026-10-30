// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkinningCacheRayTracingInstances.h"

#if RHI_RAYTRACING

#include "LocalVertexFactory.h"
#include "MeshBatch.h"
#include "RayTracingInstance.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SceneInterface.h"
#include "SkeletalRenderPublic.h"
#include "SkinningSceneExtensionInterface.h"

void UE::SkinningCache::GatherRayTracingInstances(
	FRayTracingInstanceCollector& Collector,
	FSceneInterface& Scene,
	const FSkeletalMeshObject& MeshObject,
	const FSkeletalMeshRenderData& RenderData,
	TFunctionRef<void(int32 LODIndex, TArray<FMeshBatch>& OutMeshBatches)> GetRayTracingMeshBatches)
{
	const ISkinningSceneExtension* SkinningExtension = Scene.GetSkinningSceneExtension();
	const FSkinningRayTracingView CacheView = SkinningExtension ? SkinningExtension->GetRayTracingView(&MeshObject) : FSkinningRayTracingView();
	if (!CacheView.IsValid())
	{
		return;
	}

	const int32 LODIndex = CacheView.StaticPoseLODIndex;

	TArray<FMeshBatch>& MeshBatches = Collector.AllocateMeshBatchArray();
	GetRayTracingMeshBatches(LODIndex, MeshBatches);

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
		const uint32 First = CacheView.SlotGroupOffsets[FirstSlot];
		return CacheView.SlotGroupInstances.Slice(First, CacheView.SlotGroupOffsets[EndSlot] - First);
	};

	const int32 NumSlots = CacheView.Slots.Num();

	TArray<TArray<FMeshBatch>*, TInlineAllocator<8>> SlotMeshBatchesByLOD;
	SlotMeshBatchesByLOD.SetNumZeroed(RenderData.LODRenderData.Num());

	for (int32 Slot = 0; Slot < NumSlots; ++Slot)
	{
		const TConstArrayView<uint32> SlotInstances = GetSlotInstances(Slot, Slot + 1);

		if (SlotInstances.IsEmpty())
		{
			continue;
		}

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
				GetRayTracingMeshBatches(CacheSlot.LODIndex, *SlotMeshBatches);
			}

			for (FMeshBatch& MeshBatch : *SlotMeshBatches)
			{
				for (FMeshBatchElement& Element : MeshBatch.Elements)
				{
					Element.VertexFactoryUserData = CacheSlot.VertexFactoryUniformBuffer;
				}
			}
		}

		if (SlotMeshBatches->IsEmpty())
		{
			continue;
		}

		FRayTracingInstance RayTracingInstance;
		RayTracingInstance.Geometry = CacheSlot.Geometry;
		// Batches bind to segments through FMeshBatch::SegmentIndex, not their array position, so skipped sections do not shift the others.
		RayTracingInstance.MaterialsView = *SlotMeshBatches;
		RayTracingInstance.PrimitiveInstanceIndicesView = SlotInstances;
		AddInstance(MoveTemp(RayTracingInstance));
	}

	const FRayTracingGeometry& StaticGeometry = RenderData.LODRenderData[LODIndex].StaticRayTracingGeometry;
	const FLocalVertexFactory* StaticPoseVertexFactory = MeshObject.GetReferencePoseVertexFactory(LODIndex);

	if (StaticGeometry.IsEvicted())
	{
		// Keeps the fallback referenced so reference based residency streams it back in.
		Collector.AddReferencedGeometry(StaticGeometry.GetGeometryHandle());
	}
	else if (StaticGeometry.IsValid() && !StaticGeometry.HasPendingBuildRequest() && !MeshBatches.IsEmpty() && StaticPoseVertexFactory)
	{
		// The batches can use the skinning cache vertex factory; the static geometry is the reference pose, drawn by the static vertex factory.
		TArray<FMeshBatch>& StaticPoseMeshBatches = Collector.AllocateMeshBatchArray();
		StaticPoseMeshBatches = MeshBatches;

		for (FMeshBatch& MeshBatch : StaticPoseMeshBatches)
		{
			if (MeshBatch.VertexFactory == StaticPoseVertexFactory)
			{
				continue;
			}

			MeshBatch.VertexFactory = StaticPoseVertexFactory;
			for (FMeshBatchElement& Element : MeshBatch.Elements)
			{
				Element.VertexFactoryUserData = StaticPoseVertexFactory->GetUniformBuffer();
			}
		}

		FRayTracingInstance RayTracingInstance;
		RayTracingInstance.Geometry = &StaticGeometry;
		RayTracingInstance.MaterialsView = StaticPoseMeshBatches;
		RayTracingInstance.PrimitiveInstanceIndicesView = CacheView.StaticPoseInstanceIndices;

		if (!RayTracingInstance.PrimitiveInstanceIndicesView.IsEmpty())
		{
			AddInstance(MoveTemp(RayTracingInstance));
		}
	}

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

#endif
