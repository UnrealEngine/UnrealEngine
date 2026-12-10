// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ScreenPass.h"

class FScene;

// Accumulates distortion offsets and applies them to SceneColor, returning a new distorted scene color
FScreenPassTexture AddMobileDistortionPasses(FRDGBuilder& GraphBuilder, FScene* Scene, const FViewInfo& View, const FScreenPassTexture& SceneColor);

// Returns whether distortion is enabled and there are primitives to draw. When true, the renderer keeps a resolved SceneDepth for it.
bool ShouldRenderMobileDistortion(const FViewInfo& View);

// Distortion is rendered before translucency with multi-pass deferred shading, otherwise in the post-process chain
bool IsMobileDistortionBeforeTranslucency(EShaderPlatform ShaderPlatform);
