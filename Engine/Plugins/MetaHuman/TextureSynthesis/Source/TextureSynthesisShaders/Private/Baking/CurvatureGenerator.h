// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/LayerStackGPU.h"
#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "RenderGraphFwd.h"

/**
 * The passes of the layer stack's curvature generator operation, Painter's mg_curvature generator.
 * Shader: Shaders/Private/CurvatureGenerator.usf.
 */
namespace UE::TextureSynthesis::Baking::Private
{
/** Adds the passes of one curvature generator operation and returns its mask, one float per texel. */
FRDGBufferRef AddCurvatureGeneratorPasses(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef Curvature, FIntPoint Size, const FMaskOperation& Op,
	const FCurvatureGeneratorKernels& Kernels, const FString& LayerName);

/** Defined in LayerStackGPU.cpp: the generators' level window as center and width. */
FVector2f GeneratorWindow(float Balance, float Contrast);
}
