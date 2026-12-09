// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SkeletalMeshSceneProxy.h"

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

namespace UE::Chaos::Deformable
{
	/**
	 * Skeletal mesh scene proxy for the deformable-family components.
	 * A simulation-only LOD has no render vertices; this proxy skips its draw instead of tripping the base vertex-count check.
	 */
	class FDeformableSkeletalMeshSceneProxy : public FSkeletalMeshSceneProxy
	{
	public:
		UE_API FDeformableSkeletalMeshSceneProxy(const USkinnedMeshComponent* Component, FSkeletalMeshRenderData* InRenderData);

		UE_API virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override;
#if RHI_RAYTRACING
		UE_API virtual void GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector) override;
#endif
	};
}

#undef UE_API
