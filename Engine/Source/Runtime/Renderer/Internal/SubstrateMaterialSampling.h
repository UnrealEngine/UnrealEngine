// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Math/IntPoint.h"
#include "Math/Vector4.h"
#include "RenderGraphFwd.h"

class FSceneView;
class FSceneTextureUniformParameters;

namespace Substrate
{
/** One element of the buffer returned by AddMaterialSamplePass. Matches FMaterialSample in SubstrateMaterialProperties.usf. */
struct FMaterialSample
{
	/** World normal XYZ, total stored closure count. */
	FVector4f NormalAndClosureCount;

	/** Diffuse RGB, roughness. */
	FVector4f DiffuseAndRoughness;

	/** Specular F0 RGB, material ambient occlusion. */
	FVector4f SpecularAndAmbientOcclusion;
};

/**
 * Samples Substrate material properties at scene-texture pixel coordinates.
 * Call on the render thread with the renderer's view and scene textures, after opaque materials
 * have been rendered and before their buffers are released. Coordinates use the view's raw render
 * resolution, not viewport coordinates; order and duplicates are preserved.
 *
 * Returns a structured buffer with one FMaterialSample per coordinate, each describing the first stored closure.
 * Background, unlit pixels, and coordinates outside the rendered view produce zeroes.
 * Returns nullptr for an empty or oversized batch, or a view without adaptive deferred Substrate.
 */
RENDERER_API FRDGBufferRef AddMaterialSamplePass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
	TConstArrayView<FIntPoint> Coordinates);
}
