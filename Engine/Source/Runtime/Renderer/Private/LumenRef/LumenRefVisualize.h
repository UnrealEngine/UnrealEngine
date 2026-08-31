// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "RenderGraphFwd.h"
#include "ScreenPass.h"

class FViewInfo;
class FRHIRayTracingShader;
class FLumenRefFrameTemporaries;

namespace LumenRefVisualize
{
	void PrepareHardwareRayTracing(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);
}

namespace LumenRef
{
	int32 GetVisualizeMode();
	bool ShouldAddVisualizePass(const FSceneViewFamily& ViewFamily);
	bool ShouldAddVisualizePostProcessingPass(const FViewInfo& View, int32 ViewIndex, const TSharedPtr<FLumenRefFrameTemporaries>& FrameTemporaries, bool bOverview);

	FScreenPassTexture AddVisualizePass(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		int32 ViewIndex,
		FScreenPassTexture SceneColor,
		FScreenPassTexture SceneDepth,
		FScreenPassRenderTarget OverrideOutput,
		const TSharedPtr<FLumenRefFrameTemporaries>& LumenRefFrameTemporaries);
}
