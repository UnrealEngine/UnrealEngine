// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class FRDGBuilder;
class FSceneRenderer;

namespace UE::Renderer::ViewModes
{
	class IRenderTargetViewModeCompositor;
}

namespace UE::Renderer::StationaryLightOverlap
{
	inline const FLazyName OverlapEndpoint(TEXT("Lighting.StationaryLightOverlap"));

	/** The output of Lighting.StationaryLightOverlap. */
	inline const FLazyName OverlapEndpointOutput(TEXT("Overlap"));

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FSceneRenderer& SceneRenderer);
}

namespace UE::Renderer::StationaryLightOverlap::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor();
}
