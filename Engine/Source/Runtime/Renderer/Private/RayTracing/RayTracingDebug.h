// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "RHIDefinitions.h"

class FRHIRayTracingShader;
class FScene;
class FSceneViewFamily;
struct FRayTracingFeedbackStatus;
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

	/** Print the legend of the tracing feedback view mode and the scene's feedback status captured when it was rendered. */
	void DisplayTracingFeedback(const FRayTracingFeedbackStatus& FeedbackStatus, FScreenMessageWriter& Writer);
#endif
}
