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
	void TileClassificationMark(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		const FMinimalSceneTextures& SceneTextures,
		const FLumenFrontLayerTranslucencyGBufferParameters& FrontLayerTranslucencyGBuffer,
		EReflectionsMethod ReflectionsMethod,
		FRDGTextureUAVRef DepthHistoryUAV,
		FRDGTextureUAVRef NormalHistoryUAV,
		FRDGTextureUAVRef DownsampledSceneDepthUAV,
		FRDGTextureUAVRef DownsampledWorldNormalUAV,
		FRDGTextureUAVRef LumenTileBitmaskUAV,
		ERDGPassFlags ComputePassFlags,
		bool bSubstrateOverflow = false);
}