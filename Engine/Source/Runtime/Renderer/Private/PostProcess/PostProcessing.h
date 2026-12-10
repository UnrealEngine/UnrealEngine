// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "RenderGraphFwd.h"
#include "RHIFeatureLevel.h"
#include "ScreenPass.h"

enum class EReflectionsMethod;
enum class EDiffuseIndirectMethod;

class FScreenPassVS;
class FViewFamilyInfo;
class FViewInfo;
class FVirtualShadowMapArray;
struct FLumenSceneFrameTemporaries;
struct FMegaLightsFrameTemporaries;
class FLumenPTFrameTemporaries;
class FSceneUniformBuffer;
struct FPostProcessingInputs;
struct FMobilePostProcessingInputs;
class FInstanceCullingManager;
struct FSceneWithoutWaterTextures;
class UMaterialInterface;
class FScene;
class FSceneRendererBase;

namespace Nanite
{
	struct FRasterResults;
}

// Returns whether the full post process pipeline is enabled. Otherwise, the minimal set of operations are performed.
bool IsPostProcessingEnabled(const FViewInfo& View);

// Returns whether the post process pipeline supports using compute passes.
bool IsPostProcessingWithComputeEnabled(ERHIFeatureLevel::Type FeatureLevel);

// Returns whether the post process pipeline supports propagating the alpha channel.
bool IsPostProcessingWithAlphaChannelSupported();

using FPostProcessVS = FScreenPassVS;

void AddPostProcessingPasses(
	FRDGBuilder& GraphBuilder,
	const FSceneRendererBase& SceneRenderer,
	const FViewInfo& View, int32 ViewIndex,
	FSceneUniformBuffer& SceneUniformBuffer,
	EDiffuseIndirectMethod DiffuseIndirectMethod,
	EReflectionsMethod ReflectionsMethod,
	const FPostProcessingInputs& Inputs,
	const Nanite::FRasterResults* NaniteRasterResults,
	FInstanceCullingManager& InstanceCullingManager,
	FVirtualShadowMapArray* VirtualShadowMapArray,
	const FLumenSceneFrameTemporaries& LumenFrameTemporaries,
	const TSharedPtr<FMegaLightsFrameTemporaries>& MegaLightsFrameTemporaries,
	const TSharedPtr<FLumenPTFrameTemporaries>& LumenPTFrameTemporaries,
	const FSceneWithoutWaterTextures& SceneWithoutWaterTextures,
	FScreenPassTexture TSRFlickeringInput,
	FRDGTextureRef& InstancedEditorDepthTexture);

void AddDebugViewPostProcessingPasses(
	FRDGBuilder& GraphBuilder,
	const FSceneRendererBase& SceneRenderer,
	const FViewInfo& View,
	int32 ViewIndex,
	FSceneUniformBuffer& SceneUniformBuffer, 
	const FPostProcessingInputs& Inputs, 
	const Nanite::FRasterResults* NaniteRasterResults, 
	FVirtualShadowMapArray* VirtualShadowMapArray,
	FInstanceCullingManager& InstanceCullingManager);

void AddVisualizeCalibrationMaterialPostProcessingPasses(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FPostProcessingInputs& Inputs, const FMaterialRenderProxy* InMaterialProxy);

void AddMobilePostProcessingPasses(FRDGBuilder& GraphBuilder, const FSceneRendererBase& SceneRenderer, FScene* Scene, const FViewInfo& View, int32 ViewIndex, FSceneUniformBuffer &SceneUniformBuffer, const FMobilePostProcessingInputs& Inputs, FInstanceCullingManager& InstanceCullingManager);

void AddBasicPostProcessPasses(FRDGBuilder& GraphBuilder, const FViewInfo& View);

FRDGTextureRef AddProcessPlanarReflectionPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef SceneColorTexture);

void AddRuntimeReflectionCapturePostPass(FRDGBuilder& GraphBuilder, FViewFamilyInfo& ViewFamily, FRDGTextureRef ViewFamilyTexture, FRDGTextureRef ViewFamilyDepthTexture, TConstArrayView<FViewInfo> Views);
