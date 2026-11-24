// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ScreenPass.h"

class FSceneRenderer;
class FViewInfo;
class FVirtualShadowMapUniformParameters;

/**
 * The shadow casters debug view modes: the DebugViewMode mesh pass draws the shading and instance ID of the opaque and masked meshes,
 * which are classified by how they cast shadows once the shadows are rendered.
 */
namespace UE::Renderer::ShadowCasters
{
	struct FClassifyInputs
	{
		/** The DebugViewMode mesh pass color: the shading in R, at the view rect. */
		FScreenPassTexture Shading;

		/** The DebugViewMode mesh pass instance IDs, 0xFFFFFFFF where none was drawn. Same extent and view rect as Shading. */
		FRDGTextureRef InstanceIds = nullptr;

		/** Nanite geometry, classified from the visibility buffer. Optional. */
		FRDGTextureRef NaniteVisBuffer64 = nullptr;
		FRDGBufferRef NaniteVisibleClustersSWHW = nullptr;
		FIntVector4 NanitePageConstants = FIntVector4(ForceInitToZero);

		/** Classifies by virtual shadow map cache invalidation, see GetVirtualShadowMapClassifier. */
		TRDGUniformBufferRef<FVirtualShadowMapUniformParameters> VirtualShadowMap = nullptr;

		bool bFarShadowCasters = false;
	};

	/** Colors the pixels of the view rect of Inputs.Shading by how their instances cast shadows, into a new texture of the same extent. */
	FScreenPassTexture AddClassifyPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FClassifyInputs& Inputs);

	/** The virtual shadow map the view's shadow casters are classified with, or null when they're classified by their primitive flags. */
	TRDGUniformBufferRef<FVirtualShadowMapUniformParameters> GetVirtualShadowMapClassifier(const FSceneRenderer& Renderer, int32 ViewIndex, bool bFarShadowCasters);

	/** Draws the legend of the classification over the output. */
	void AddLegendPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassRenderTarget& Output, bool bFarShadowCasters, bool bVirtualShadowMapClassifier);
}
