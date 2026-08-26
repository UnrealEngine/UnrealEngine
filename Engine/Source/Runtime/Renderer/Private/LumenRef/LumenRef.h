// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class FSceneViewFamily;
class FViewFamilyInfo;
class FViewInfo;
class FRHIRayTracingShader;
class FLumenRefFrameTemporaries;
class FRDGBuilder;
struct FSceneTextures;
enum EShaderPlatform : uint16;

namespace LumenRef
{
	bool IsEnabled(const FSceneViewFamily& ViewFamily);
	bool IsEnabledInProject(EShaderPlatform ShaderPlatform);

	bool IsEnabledForDirectLighting(const FSceneViewFamily& ViewFamily);
	bool IsEnabledForIndirectLighting(const FSceneViewFamily& ViewFamily);

	bool UseAsyncCompute(const FViewFamilyInfo& ViewFamily);
	bool IsUsingRayTracingLightingGrid(const FViewInfo& View);
	bool IsUsingClosestHZB(const FSceneViewFamily& ViewFamily);

	void PrepareHardwareRayTracing(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);
	void PrepareHardwareRayTracingLumenMaterial(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);

	TSharedPtr<FLumenRefFrameTemporaries> InitFrameTemporaries(FRDGBuilder& GraphBuilder, TArrayView<FViewInfo> Views, const FSceneTextures& SceneTextures);
}
