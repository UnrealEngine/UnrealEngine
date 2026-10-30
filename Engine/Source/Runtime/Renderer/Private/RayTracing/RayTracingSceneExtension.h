// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"
#include "Templates/PimplPtr.h"

#if RHI_RAYTRACING

#include "SceneExtensions.h"
#include "RayTracing/RayTracingScene.h"

class FRayTracingDynamicGeometryUpdateManager;

class FRayTracingSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FRayTracingSceneExtension);

public:
	explicit FRayTracingSceneExtension(FScene& InScene);

	static bool ShouldCreateExtension(FScene& Scene);

	FRayTracingScene& GetHeterogeneousVolumesRayTracingScene()
	{
		return HeterogeneousVolumesRayTracingScene;
	}

	FRayTracingDynamicGeometryUpdateManager* GetDynamicGeometryUpdateManager()
	{
		return DynamicGeometryUpdateManager.Get();
	}

private:
	FRayTracingScene HeterogeneousVolumesRayTracingScene;

	TPimplPtr<FRayTracingDynamicGeometryUpdateManager> DynamicGeometryUpdateManager;
};

#endif // RHI_RAYTRACING
