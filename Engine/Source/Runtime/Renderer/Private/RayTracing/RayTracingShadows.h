// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "RHIDefinitions.h"

class FRHIRayTracingShader;
class FViewInfo;

namespace RayTracing
{
	struct FSceneOptions;
};

namespace RayTracingShadows
{
	void SetRayTracingSceneOptions(bool bSceneHasLightsWithRayTracedShadows, RayTracing::FSceneOptions& SceneOptions);

#if RHI_RAYTRACING
	/** Add the ray generation shaders ray traced shadows may dispatch for the view. */
	void PrepareRayTracing(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);
#endif
};