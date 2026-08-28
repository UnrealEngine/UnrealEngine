// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RenderGraph.h"
#include "SceneView.h"
#include "ScreenSpaceDenoise.h"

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
	FTiledReflection* TiledScreenSpaceReflection = nullptr);

FLinearColor ComputeSSRParams(const FViewInfo& View, ESSRQuality SSRQuality, bool bEnableDiscard);

} // namespace ScreenSpaceRayTracing
