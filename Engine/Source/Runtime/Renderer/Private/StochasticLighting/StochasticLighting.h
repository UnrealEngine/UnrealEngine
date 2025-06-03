// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "RenderGraphFwd.h"
#include "Lumen/LumenFrontLayerTranslucency.h"

class FViewInfo;
struct FMinimalSceneTextures;
enum class EReflectionsMethod;

namespace StochasticLighting
{
	enum class EMaterialSource
	{
		GBuffer,
		FrontLayerGBuffer,
		HairStrands,
		MAX
	};

	void TileClassificationMark(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		const FMinimalSceneTextures& SceneTextures,
		const FLumenFrontLayerTranslucencyGBufferParameters& FrontLayerTranslucencyGBuffer,
		StochasticLighting::EMaterialSource MaterialSource,
		EReflectionsMethod ReflectionsMethod,
		FRDGTextureUAVRef DepthHistoryUAV,
		FRDGTextureUAVRef NormalHistoryUAV,
		FRDGTextureUAVRef DownsampledSceneDepthUAV,
		FRDGTextureUAVRef DownsampledWorldNormalUAV,
		FRDGTextureUAVRef LumenTileBitmaskUAV,
		FRDGTextureUAVRef MegaLightsTileBitmaskUAV,
		ERDGPassFlags ComputePassFlags,
		bool bSubstrateOverflow = false);
}