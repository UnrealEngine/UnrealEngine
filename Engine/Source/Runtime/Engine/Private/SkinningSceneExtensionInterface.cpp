// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkinningSceneExtensionInterface.h"
#include "HAL/IConsoleManager.h"
#include "RenderUtils.h"
#include "SceneInterface.h"
#include "SkinningCacheEligibility.h"

bool UE::SkinningCache::IsRayTracingCacheActive()
{
#if RHI_RAYTRACING
	// Instanced skinned meshes are excluded from ray tracing entirely when this is off, so the cache would never be used.
	static const TConsoleVariableData<int32>* CVarInstancedSkeletalMeshes = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.RayTracing.Geometry.InstancedSkeletalMeshes"));

	return UE::SkinningCache::IsRayTracingCacheEnabled()
		&& (!CVarInstancedSkeletalMeshes || CVarInstancedSkeletalMeshes->GetValueOnAnyThread() > 0)
		&& IsRayTracingAllowed();
#else
	return false;
#endif
}

FSkinnedGeometry UE::SkinnedGeometry::GetSkinnedGeometry(FRDGBuilder& GraphBuilder, FSceneInterface* Scene, const FSkeletalMeshObject* MeshObject)
{
	ISkinningSceneExtension* SkinningSceneExtension = Scene ? Scene->GetSkinningSceneExtension() : nullptr;
	if (!SkinningSceneExtension || !MeshObject)
	{
		return {};
	}

	return SkinningSceneExtension->GetSkinnedGeometry(GraphBuilder, *MeshObject);
}
