// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderGraph.h"
#include "SceneView.h"
#include "ScreenSpaceDenoise.h"
#include "HZB.h"

class FViewInfo;
class FSceneTextureParameters;


enum class ESSRQuality
{
	VisualizeSSR,

	Low,
	Medium,
	High,
	Epic,

	MAX
};

struct FTiledReflection
{
	FRDGBufferRef DrawIndirectParametersBuffer;
	FRDGBufferRef DispatchIndirectParametersBuffer;
	FRDGBufferRef DispatchClearIndirectParametersBuffer;
	FRDGBufferRef DispatchDownsampledIndirectParametersBuffer;
	FRDGBufferRef DispatchDownsampledClearIndirectParametersBuffer;
	FRDGBufferSRVRef TileListDataBufferSRV;
	FRDGBufferSRVRef ClearTileListDataBufferSRV;
	FRDGBufferSRVRef DownsampledTileListDataBufferSRV;
	FRDGBufferSRVRef DownsampledClearTileListDataBufferSRV;
	uint32 TileSize;
};

namespace ScreenSpaceRayTracing
{

BEGIN_SHADER_PARAMETER_STRUCT(FPrevSceneColorParameters, )
	SHADER_PARAMETER(FVector4f, PrevScreenPositionScaleBias)
	SHADER_PARAMETER(float, PrevSceneColorPreExposureCorrection)
	SHADER_PARAMETER_STRUCT_INCLUDE(FHZBParameters, HZBParameters)
	SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, PrevSceneColorTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, PrevSceneColorSampler)
END_SHADER_PARAMETER_STRUCT()

bool ShouldRenderScreenSpaceReflections(const FViewInfo& View);
bool ShouldRenderScreenSpaceReflectionsWater(const FViewInfo& View);

void GetSSRQualityForView(const FViewInfo& View, ESSRQuality* OutQuality, IScreenSpaceDenoiser::FReflectionsRayTracingConfig* OutRayTracingConfigs);

bool IsSSRTemporalPassRequired(const FViewInfo& View);

void RenderScreenSpaceReflections(
	FRDGBuilder& GraphBuilder,
	const FSceneTextureParameters& SceneTextures,
	const FRDGTextureRef CurrentSceneColor,
	const FViewInfo& View,
	ESSRQuality SSRQuality,
	bool bDenoiser,
	IScreenSpaceDenoiser::FReflectionsInputs* DenoiserInputs,
	bool bSingleLayerWater = false,
	bool bUseStencilSandboxBit = false,
	FTiledReflection* TiledScreenSpaceReflection = nullptr);

FLinearColor ComputeSSRParams(const FViewInfo& View, ESSRQuality SSRQuality, bool bEnableDiscard);

FPrevSceneColorParameters GetPrevSceneColorParameters(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FRDGTextureRef CurrentSceneColor,
	const FIntRect& CurrentSceneColorViewRect,
	ESSRQuality SSRQuality);

} // namespace ScreenSpaceRayTracing
