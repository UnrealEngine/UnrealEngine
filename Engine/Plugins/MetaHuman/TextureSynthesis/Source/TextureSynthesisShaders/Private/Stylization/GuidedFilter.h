// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Stylization/StylizationTypes.h"

/**
 * Full-color guided filter. Ports guided_filter (guided.py) of the Stylization App: box means of the guide,
 * the source and their products, a per-texel 3 x 3 solve for the slopes, box means of slopes and intercept, then the
 * linear model applied to the guide. The app computes in float64 on the CPU; the port computes in float32 on centered
 * values. Shader: Shaders/Private/Stylization/GuidedFilter.usf.
 */
namespace UE::TextureSynthesis::Stylization
{
/**
 * Filters Source with Guide, both encoded RGB in 0 to 1 of the same size, over a (2 Radius + 1) square window with
 * variance regularization Epsilon in squared normalized RGB units. The output is unclipped.
 */
FRDGImage AddGuidedFilterPasses(FRDGBuilder& GraphBuilder, const FRDGImage& Source, const FRDGImage& Guide, int32 Radius, float Epsilon, const TCHAR* Name);
}
