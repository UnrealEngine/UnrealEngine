// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DebugViewModeHelpers.h"
#include "ScreenPass.h"
#include "UObject/NameTypes.h"

class FSceneRenderer;
class FViewInfo;
class FVirtualShadowMapUniformParameters;
enum class EDisplayColorEncoding : uint8;

namespace Nanite
{
	struct FRasterResults;
}

namespace UE::Renderer::DebugViewModes
{
	struct FDebugViewPass;
}

namespace UE::Renderer::DebugViewModes::Private
{
	struct FEndpointMode;
	struct FDebugViewPassOutputs;
}

/**
 * The shadow casters debug view modes: the DebugViewMode mesh pass draws the shading and instance ID of the opaque and masked meshes,
 * which are classified by how they cast shadows once the shadows are rendered.
 */
namespace UE::Renderer::ShadowCasters
{
	// Named with the shadow endpoints they belong with: the shadow casters are classified with the virtual shadow maps.
	inline const FLazyName ShadowCastersEndpoint(TEXT("Shadow.Virtual.Casters"));
	inline const FLazyName FarShadowCastersEndpoint(TEXT("Shadow.FarCasters"));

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

	TConstArrayView<DebugViewModes::Private::FEndpointMode> GetEndpointModes();

	/** Adds the instance IDs texture. */
	void AddPassOutputs(FRDGBuilder& GraphBuilder, FIntPoint Extent, DebugViewModes::Private::FDebugViewPassOutputs& Outputs);

	/** The pass's outputs, per view, kept to be classified once the shadows are rendered. */
	TArray<FClassifyInputs, TInlineAllocator<1>> GetClassifyInputs(const FSceneRenderer& Renderer, const DebugViewModes::Private::FDebugViewPassOutputs& Outputs,
		EDebugViewShaderMode Mode, TConstArrayView<Nanite::FRasterResults> NaniteRasterResults);

	/** Answers the endpoints, classifying the kept outputs of the drawn pass, if any. Call once the shadows are rendered. */
	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, const DebugViewModes::FDebugViewPass* DrawnPass,
		TConstArrayView<FClassifyInputs> ClassifyInputs, bool bHasRayTracedOverlay);

	/** Draws the mode the view mode compositor requested, DebugView being its endpoint's primary output, into the output. */
	void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const DebugViewModes::Private::FEndpointMode& EndpointMode,
		const FScreenPassTexture& DebugView, const FScreenPassTexture& AuthoringOverlay, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding);
}
