// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkinningCacheRayTracingInstances.h"

#if RHI_RAYTRACING

#include "LocalVertexFactory.h"
#include "MeshBatch.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RayTracingInstance.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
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
	const int32 FirstActiveView = FMath::CountTrailingZeros(VisibilityMap);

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

		const bool bIsEvaluated = CacheSlot.IsEvaluated();
		TArray<FMeshBatch>*& SlotMeshBatches = SlotMeshBatchesByLOD[CacheSlot.LODIndex];

		if (!SlotMeshBatches)
		{
			SlotMeshBatches = &Collector.AllocateMeshBatchArray();
			GetRayTracingMeshBatches(CacheSlot.LODIndex, *SlotMeshBatches);

			const TConstArrayView<FSkelMeshRenderSection> Sections = RenderData.LODRenderData[CacheSlot.LODIndex].RenderSections;

			for (FMeshBatch& MeshBatch : *SlotMeshBatches)
			{
				FRHIUniformBuffer* VertexFactoryUniformBuffer = bIsEvaluated ? static_cast<const FLocalVertexFactory*>(MeshBatch.VertexFactory)->GetUniformBuffer() : CacheSlot.VertexFactoryUniformBuffer;
				const FSkelMeshRenderSection& Section = Sections[MeshBatch.SegmentIndex];

				for (FMeshBatchElement& Element : MeshBatch.Elements)
				{
					Element.VertexFactoryUserData = VertexFactoryUniformBuffer;
					Element.MinVertexIndex = Section.GetVertexBufferIndex();
					Element.MaxVertexIndex = Section.GetVertexBufferIndex() + Section.GetNumVertices() - 1;
				}
			}
		}

		if (SlotMeshBatches->IsEmpty())
		{
			continue;
		}

		if (bIsEvaluated)
		{
			const uint32 NumVertices = RenderData.LODRenderData[CacheSlot.LODIndex].GetNumVertices();

			FRayTracingDynamicGeometryUpdateParams UpdateParams;
			UpdateParams.MeshBatchesView = *SlotMeshBatches;
			UpdateParams.bUsingIndirectDraw = false;
			UpdateParams.NumVertices = NumVertices;
			UpdateParams.VertexBufferSize = NumVertices * uint32(sizeof(FVector3f));
			UpdateParams.NumTriangles = CacheSlot.Geometry->GetInitializer().TotalPrimitiveCount;
			UpdateParams.Geometry = CacheSlot.Geometry;
			UpdateParams.Buffer = CacheSlot.EvaluatedVertexBuffer;
			UpdateParams.bApplyWorldPositionOffset = true;
			Collector.AddRayTracingGeometryUpdate(FirstActiveView, MoveTemp(UpdateParams));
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
