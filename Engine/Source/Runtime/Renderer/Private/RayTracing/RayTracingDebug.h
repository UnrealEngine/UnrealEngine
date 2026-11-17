// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "RHIDefinitions.h"

class FRHIRayTracingShader;
class FScene;
class FSceneViewFamily;
struct FRayTracingPickingFeedback;
struct FScreenMessageWriter;

namespace RayTracingDebug
{
	bool UseInlineHardwareRayTracing(const FSceneViewFamily& ViewFamily);

#if RHI_RAYTRACING
	/** Add the ray generation shaders the ray tracing debug view modes may dispatch. */
	void PrepareRayTracing(const FSceneViewFamily& ViewFamily, TArray<FRHIRayTracingShader*>& OutRayGenShaders);

	/** Print the picked instance and its geometry. */
	void DisplayPicking(const FScene& Scene, const FRayTracingPickingFeedback& PickingFeedback, FScreenMessageWriter& Writer);
#endif
}
