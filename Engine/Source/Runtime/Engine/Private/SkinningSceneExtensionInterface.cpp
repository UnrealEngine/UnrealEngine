// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkinningSceneExtensionInterface.h"
#include "ComponentRecreateRenderStateContext.h"
#include "HAL/IConsoleManager.h"
#include "RenderUtils.h"

#if RHI_RAYTRACING
static TAutoConsoleVariable<int32> CVarSkinningRayTracingCache(
	TEXT("r.Skinning.RayTracingCache"),
	1,
	TEXT("Ray trace instanced skinned meshes with animated geometry from the skinning extension's ray tracing cache\n")
	TEXT("(coarsest LOD, throttled by r.Skinning.RayTracingCache.MaxTrianglesPerFrame) instead of the static reference pose."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
	{
		FGlobalComponentRecreateRenderStateContext Context;
	}),
	ECVF_RenderThreadSafe);
#endif

bool IsSkinningRayTracingCacheEnabled()
{
#if RHI_RAYTRACING
	// Instanced skinned meshes are excluded from ray tracing entirely when this is off, so the cache would never be used.
	static const TConsoleVariableData<int32>* CVarInstancedSkeletalMeshes = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.RayTracing.Geometry.InstancedSkeletalMeshes"));

	return CVarSkinningRayTracingCache.GetValueOnAnyThread() != 0
		&& (!CVarInstancedSkeletalMeshes || CVarInstancedSkeletalMeshes->GetValueOnAnyThread() > 0)
		&& IsRayTracingAllowed();
#else
	return false;
#endif
}
