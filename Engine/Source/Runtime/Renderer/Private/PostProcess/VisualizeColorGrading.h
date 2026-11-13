// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ScreenPass.h"

namespace UE::Renderer::ColorScopes
{
	/** Answers the PostProcess.ColorScopes.* endpoints with the scopes of SceneColor, display-referred scene color after the tonemapper. */
	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& SceneColor);
}
