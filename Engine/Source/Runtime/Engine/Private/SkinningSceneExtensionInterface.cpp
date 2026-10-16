// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkinningSceneExtensionInterface.h"
#include "HAL/IConsoleManager.h"
#include "RenderUtils.h"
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
