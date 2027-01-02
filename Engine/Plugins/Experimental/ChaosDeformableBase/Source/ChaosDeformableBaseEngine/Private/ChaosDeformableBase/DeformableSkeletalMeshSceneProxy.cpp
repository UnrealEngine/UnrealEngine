// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBase/DeformableSkeletalMeshSceneProxy.h"
#include "MeshElementCollector.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "SkeletalRenderPublic.h"

namespace UE::Chaos::Deformable
{
	FDeformableSkeletalMeshSceneProxy::FDeformableSkeletalMeshSceneProxy(const USkinnedMeshComponent* Component, FSkeletalMeshRenderData* InRenderData)
		: FSkeletalMeshSceneProxy(Component, InRenderData)
	{
	}

	void FDeformableSkeletalMeshSceneProxy::GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const
	{
		if (MeshObject && RenderData)
		{
			// A simulation-only LOD has no render vertices and draws nothing
			const int32 LODIndex = MeshObject->GetLOD();
			if (RenderData->LODRenderData.IsValidIndex(LODIndex) &&
				RenderData->LODRenderData[LODIndex].GetNumVertices() == 0)
			{
				return;
			}
		}
		FSkeletalMeshSceneProxy::GetDynamicMeshElements(Views, ViewFamily, VisibilityMap, Collector);
	}

#if RHI_RAYTRACING
	void FDeformableSkeletalMeshSceneProxy::GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector)
	{
		if (MeshObject && RenderData)
		{
			// A simulation-only LOD has no render vertices and has no ray tracing geometry either
			const int32 LODIndex = MeshObject->GetRayTracingLOD();
			if (RenderData->LODRenderData.IsValidIndex(LODIndex) &&
				RenderData->LODRenderData[LODIndex].GetNumVertices() == 0)
			{
				return;
			}
		}
		FSkeletalMeshSceneProxy::GetDynamicRayTracingInstances(Collector);
	}
#endif
}
