// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkinningCacheRayTracingInstances.h"

#if RHI_RAYTRACING

#include "LocalVertexFactory.h"
#include "MeshBatch.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RayTracingInstance.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SceneInterface.h"
#include "SkeletalRenderPublic.h"
#include "SkinningSceneExtensionInterface.h"

CSV_DEFINE_CATEGORY(SkinningCacheRayTracing, true);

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
			GetRayTracingMeshBatches(CacheSlot.LODIndex, *SlotMeshBatches);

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

	const int32 StaticPoseLODIndex = CacheView.StaticPoseLODIndex;
	const FRayTracingGeometry* CacheReferencePoseGeometry = CacheView.ReferencePoseGeometry;
	const FRayTracingGeometry& StaticGeometry = CacheReferencePoseGeometry ? *CacheReferencePoseGeometry : RenderData.LODRenderData[StaticPoseLODIndex].StaticRayTracingGeometry;
	const FLocalVertexFactory* StaticPoseVertexFactory = MeshObject.GetReferencePoseVertexFactory(StaticPoseLODIndex);
	const bool bIsStaticGeometryReady = CacheReferencePoseGeometry || (StaticGeometry.IsValid() && !StaticGeometry.HasPendingBuildRequest());
	const bool bHasStaticPoseInstances = !CacheView.StaticPoseInstanceIndices.IsEmpty();
	bool bTracesStaticPose = false;
	bool bHasEmptyStaticPoseBatches = false;

	if (StaticGeometry.IsEvicted())
	{
		// Referencing an evicted geometry makes it resident again; the static pose is traced once it is ready.
		if (bHasStaticPoseInstances)
		{
			Collector.AddReferencedGeometry(StaticGeometry.GetGeometryHandle());
		}
	}
	else if (bHasStaticPoseInstances && bIsStaticGeometryReady && StaticPoseVertexFactory)
	{
		// The batches can use the skinning cache vertex factory; the static geometry is the reference pose, drawn by the static vertex factory.
		TArray<FMeshBatch>& StaticPoseMeshBatches = Collector.AllocateMeshBatchArray();
		GetRayTracingMeshBatches(StaticPoseLODIndex, StaticPoseMeshBatches);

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

		bHasEmptyStaticPoseBatches = StaticPoseMeshBatches.IsEmpty();
		if (!bHasEmptyStaticPoseBatches)
		{
			AddInstance(MoveTemp(RayTracingInstance));
			bTracesStaticPose = true;
		}
	}

	// Without a reference-pose vertex factory or visible sections the static pose instances are untraced by design, not dropped.
	if (!bTracesStaticPose && !bHasEmptyStaticPoseBatches && StaticPoseVertexFactory && bHasStaticPoseInstances)
	{
		CSV_CUSTOM_STAT(SkinningCacheRayTracing, DroppedRayTracingInstances, CacheView.StaticPoseInstanceIndices.Num(), ECsvCustomStatOp::Accumulate);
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
