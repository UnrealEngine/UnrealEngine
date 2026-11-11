// Copyright Epic Games, Inc.All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphDefinitions.h"
#include "SceneRendering.h"

enum class EMobileSSRQuality;
class FSceneTextureUniformParameters;
class FRDGBuilder;
class FRHICommandListImmediate;
class FScene;
class FViewInfo;
struct FRenderTargetBindingSlots;
struct FSortedLightSetSceneInfo;
class FMobileAmbientLightingVolumeBakedTintsParameters;

extern int32 GMobileUseClusteredDeferredShading;

bool IsMobileSceneWithDynamicSkyLight(const FScene& Scene);

void MobileDeferredRenderLocalLight(
	FRHICommandList& RHICmdList,
	const FScene& Scene,
	const FViewInfo& View,
	const FLightSceneInfo& LightSceneInfo,
	const FVisibleLightInfoArray& VisibleLightInfos,
	TRDGUniformBufferRef<LightFunctionAtlas::FLightFunctionAtlasGlobalParameters> LightFunctionAtlasUniformBuffer);

void MobileDeferredShadingPass(
	FRHICommandList& RHICmdList,
	int32 ViewIndex,
	int32 NumViews,
	const FViewInfo& View,
	const FScene& Scene,
	const FSortedLightSetSceneInfo& SortedLightSet,
	const FVisibleLightInfoArray& VisibleLightInfos,
	EMobileSSRQuality MobileSSRQuality,
	TRDGUniformBufferRef<LightFunctionAtlas::FLightFunctionAtlasGlobalParameters> LightFunctionAtlasUniformBuffer,
	const FMobileAmbientLightingVolumeBakedTintsParameters& AmbientLightingVolumeBakedTints,
	FRDGTextureRef DynamicBentNormalAOTexture = nullptr);
