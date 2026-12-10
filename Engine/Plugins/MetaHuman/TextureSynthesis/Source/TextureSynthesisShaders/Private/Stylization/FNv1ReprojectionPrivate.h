// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Stylization/FNv1Reprojection.h"

/**
 * Module-internal parts of the FNv1 reprojection: the map check, the wait for the default build and the pass builders;
 * not exported.
 */
namespace UE::TextureSynthesis::Stylization
{
/** True when the map has a positive size and one source UV and one coverage value per texel. */
bool IsFNv1SamplingMapComplete(const FFNv1SamplingMap& Map);

/** Waits until the task of StartDefaultFNv1SamplingMapBuild, if one was started, has completed. Game thread. */
void WaitForDefaultFNv1SamplingMapBuild();

/**
 * Uploads the map; the map must stay alive until the graph has executed. The coverage goes up as 32-bit values. The map
 * must be complete (IsFNv1SamplingMapComplete).
 */
FFNv1SamplingMapRDG UploadFNv1SamplingMap(FRDGBuilder& GraphBuilder, const FFNv1SamplingMap& Map);

/**
 * Samples the prepared byte image bilinearly through a map in the graph, for example registered from buffers that stay
 * on the GPU between requests, and runs the app's border passes.
 */
FFNv1ReprojectionResult AddFNv1ReprojectionPasses(FRDGBuilder& GraphBuilder, const FRDGImage& PreparedBytes, const FFNv1SamplingMapRDG& Map);
}
