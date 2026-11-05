// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RenderBroker.h"
#include "Templates/UniquePtr.h"
#include "VirtualShadowMaps/VirtualShadowMapArray.h"

namespace UE::Renderer::ViewModes
{
	class IRenderTargetViewModeCompositor;
}

#if VSM_ENABLE_VISUALIZATION
struct FVirtualShadowMapArray::FVisualizationEndpoint
{
	UE::Renderer::Requests::FEndpointOffer Offer;
	// VIRTUAL_SHADOW_MAP_VISUALIZE_*
	int32 ModeID = INDEX_NONE;
	// Whether it is one of the visualizations that can be produced together with others.
	bool bNonExclusive = false;
};
#endif

/**
 * The virtual shadow map view modes of FRenderTargetViewModeCompositor: translates the legacy show flag and console variables
 * (VisualizeVirtualShadowMap, r.Shadow.Virtual.Visualize, r.Shadow.Virtual.ShowStats, ...) to requests for the
 * Shadow.Virtual.* endpoints, and composes the responses the way the visualization post processing passes used to.
 */
namespace UE::Renderer::VirtualShadowMap::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetViewModeCompositor();
}
