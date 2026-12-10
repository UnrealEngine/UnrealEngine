// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class FRDGBuilder;
class FSceneRenderer;

namespace UE::Renderer::ViewModes
{
	class IRenderTargetViewModeCompositor;
}

namespace UE::Renderer::GBufferHints
{
	/** Computed by ComputeAdvice in PostProcessGBufferHints.usf. */
	inline const FLazyName AdviceEndpoint(TEXT("GBufferHints.Advice"));

	/** The output of GBufferHints.Advice. */
	inline const FLazyName AdviceEndpointOutput(TEXT("Advice"));

	/** Answers the endpoints after all rendering. Called by FVisualizationEndpointsExtension. */
	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FSceneRenderer& SceneRenderer);
}

/**
 * The GBuffer hints view mode of FRenderTargetViewModeCompositor: translates the GBufferHints show flag to requests for
 * GBufferHints.Advice, and outlines the pixels with advice.
 */
namespace UE::Renderer::GBufferHints::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor();
}
