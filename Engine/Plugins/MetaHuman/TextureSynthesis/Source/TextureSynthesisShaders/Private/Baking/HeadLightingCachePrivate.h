// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/HeadLightingCache.h"

/**
 * Module-internal pass builder of the per-mesh lighting cache; not exported.
 */
namespace UE::TextureSynthesis::Baking
{
/**
 * Adds the per-request compose to a render graph: the filter on the albedo with the cached light term, min(Base * L, 1),
 * then the blend of every cached layer mask in layer order with the present blend pass, then the finish pass. AlbedoUnit
 * holds one float4 per texel of Cache.Size with display values in xyz, as AddBytesToUnitPass writes them. Returns the
 * color buffer, one float4 per texel with display values in xyz and w = 1 for a lit texel; empty texels keep their
 * albedo. The cache must stay alive until the graph has executed.
 */
FRDGBufferRef AddHeadLightingComposePasses(FRDGBuilder& GraphBuilder, const FHeadLightingCache& Cache, FRDGBufferSRVRef AlbedoUnit);
}
