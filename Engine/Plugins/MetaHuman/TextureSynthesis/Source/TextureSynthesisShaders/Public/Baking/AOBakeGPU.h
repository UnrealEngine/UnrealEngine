// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

namespace UE::TextureSynthesis::Baking
{
/** Triangle soup of a mesh that is baked onto itself. Every array holds three entries per triangle. */
struct FAOBakeMesh
{
	TArray<FVector3f> Positions;
	TArray<FVector3f> Normals;
	/** UV channel of the target texture. Image row y increases with V. */
	TArray<FVector2f> UVs;
};

struct FAOBakeSettings
{
	int32 Width = 2048;
	int32 Height = 1024;
	/** Samples per texel along each axis. 4 gives the stock 16 samples per texel, 2 gives 4. */
	int32 SamplesPerAxis = 4;
	/** Rays per sample, arranged as the stock cosine Fibonacci lattice. */
	int32 NumRays = 64;
	/** Rays closer than this angle to the surface plane get the stock quadratic weight. */
	double BiasAngleDegrees = 15.0;
	/** Hits beyond this distance are ignored. Zero means unlimited, as in the stock evaluator. */
	float MaxDistance = 0.0f;
	/** Above zero, a hit at distance t occludes 1 - t / AttenuationDistance and farther hits are ignored, the linear falloff
		assumed for Painter. Zero keeps the stock rule: every hit occludes fully. In mesh units. */
	float AttenuationDistance = 0.0f;
	/** Ray origin offset along the interpolated normal, in mesh units. The stock CPU evaluator uses 1e-5 in double precision. */
	float OriginOffset = 1.0e-4f;
	/** Gutter width in texel diagonals, as in the stock baker. */
	int32 GutterSize = 4;
	/** Seed of the per-sample rotation. Equal seeds give equal results. */
	uint32 Seed = 1;
};
}
