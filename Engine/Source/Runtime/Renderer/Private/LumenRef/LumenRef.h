// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class FViewFamilyInfo;
class FViewInfo;
class FRHIRayTracingShader;
class FLumenRefFrameTemporaries;
class FRDGBuilder;
struct FSceneTextures;

namespace LumenRef
{
	bool IsEnabled(const FViewInfo& View);
	bool IsEnabledForDirectLighting(const FViewInfo& View);
	bool IsEnabledForIndirectLighting(const FViewInfo& View);

	bool UseAsyncCompute(const FViewFamilyInfo& ViewFamily);
	bool IsUsingRayTracingLightingGrid(const FViewInfo& View);
	bool IsUsingClosestHZB(const FViewInfo& View);

	void PrepareHardwareRayTracing(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);

	TSharedPtr<FLumenRefFrameTemporaries> InitFrameTemporaries(FRDGBuilder& GraphBuilder, TArrayView<FViewInfo> Views, const FSceneTextures& SceneTextures);
}