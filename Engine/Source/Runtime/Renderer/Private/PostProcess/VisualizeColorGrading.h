// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ScreenPass.h"

namespace UE::Renderer::ColorScopes
{
	/** Answers the PostProcess.ColorScopes.* endpoints with the scopes of SceneColor, display-referred scene color after the tonemapper. */
	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& SceneColor);
}
