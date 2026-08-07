// Copyright Epic Games, Inc. All Rights Reserved.

#include "RayTracing/RayTracingSceneExtension.h"

#if RHI_RAYTRACING

#include "ScenePrivate.h"
#include "RayTracingDynamicGeometryUpdateManager.h"
#include "RenderUtils.h"

IMPLEMENT_SCENE_EXTENSION(FRayTracingSceneExtension);

FRayTracingSceneExtension::FRayTracingSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, CachedRayTracingData(InScene.PrimitiveData)
{
	DynamicGeometryUpdateManager = MakePimpl<FRayTracingDynamicGeometryUpdateManager>();
}

bool FRayTracingSceneExtension::ShouldCreateExtension(FScene& Scene)
{
	return IsRayTracingAllowed();
}

#endif // RHI_RAYTRACING
