// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"
#include "Templates/FunctionFwd.h"

#if RHI_RAYTRACING

class FRayTracingInstanceCollector;
class FSceneInterface;
class FSkeletalMeshObject;
class FSkeletalMeshRenderData;
struct FMeshBatch;

namespace UE::SkinningCache
{
	/**
	 * Adds a primitive's ray tracing instances from the skinning cache: one per skinned slot, and the static reference pose for the
	 * instances without one. Adds nothing without a cache view. GetRayTracingMeshBatches returns one batch per traced section of a LOD.
	 */
	void GatherRayTracingInstances(
		FRayTracingInstanceCollector& Collector,
		FSceneInterface& Scene,
		const FSkeletalMeshObject& MeshObject,
		const FSkeletalMeshRenderData& RenderData,
		TFunctionRef<void(int32 LODIndex, TArray<FMeshBatch>& OutMeshBatches)> GetRayTracingMeshBatches);
}

#endif
