// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/AOBakeGPU.h"
#include "Baking/CurvatureBakeGPU.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Vector2D.h"

#define UE_API TEXTURESYNTHESISSHADERS_API

/**
 * The mesh map bake settings of a head with fixed lengths in centimeters. Every length of the AO and curvature bakes is an
 * absolute value in mesh units, multiplied by HeadScale; the curvature bounds are divided by HeadScale. The defaults are
 * the values measured on the FNv1 archetype: there the lengths equal Painter's lengths, which are fractions of the
 * bounding-box diagonal, and the bounds equal Painter's automatic bounds. Resources/Config/texture_synthesis.json,
 * block "bake", holds the delivered values; a caller fills this struct from it.
 *
 * The size ratio s = sqrt(surface area / ReferenceSurfaceAreaCm2) does not change any value. It feeds a guard that warns
 * when s / HeadScale lies outside SizeGuardWarn and refuses the bake outside SizeGuardFail, so that a mesh in meters,
 * millimeters or inches cannot pass.
 */
namespace UE::TextureSynthesis::Baking
{
enum class ESizeGuardResult : uint8
{
	Pass,
	Warn,
	Fail,
};

struct FHeadBakeSettings
{
	/** Samples per texel along each axis, for the normals bake and, unless they have their own value, for the AO and the curvature bake. 4 gives 16 samples per texel. */
	int32 SamplesPerAxis = 4;
	/** Gutter width in texel diagonals, for both bakes. */
	int32 GutterSize = 4;
	/** Seed of the per-sample rotation of the AO rays. */
	uint32 Seed = 1;
	/** Multiplies every length and divides both curvature bounds. 1 for the archetype size. */
	double HeadScale = 1.0;

	/** AO rays per sample, the stock cosine lattice. */
	int32 AORays = 64;
	/** Rays closer than this angle to the surface plane get the stock quadratic weight. 0 matches Painter. */
	double AOHorizonBiasDegrees = 0.0;
	/** Linear falloff: a hit at distance t occludes 1 - t / distance. 0 selects the stock rule without falloff. */
	double AOFalloffDistanceCm = FHeadSizeReference::AOAttenuationDistance;
	/** Ray origin offset along the interpolated normal. */
	double AOOriginOffsetCm = 0.0001;
	/**
	 * The AO map is baked at 1 / AOResolutionDivisor of the atlas size along each axis and enlarged to the atlas size.
	 * 1 bakes at the atlas size. The atlas size must be a multiple of the divisor. The layer stack blurs the AO mask
	 * widely, so a small AO map changes the result little; the delivered configuration uses 8.
	 */
	int32 AOResolutionDivisor = 1;
	/** Samples per texel along each axis of the AO bake. 0 takes SamplesPerAxis. The delivered configuration uses 2. */
	int32 AOSamplesPerAxis = 0;

	/** The sample count of the AO bake that the two values above give. */
	int32 GetAOSamplesPerAxis() const
	{
		return AOSamplesPerAxis > 0 ? AOSamplesPerAxis : SamplesPerAxis;
	}

	/** True when the AO bake differs from the normals bake in size or sample count, so that it runs as its own pass. */
	bool HasSeparateAOBake() const
	{
		return AOResolutionDivisor != 1 || GetAOSamplesPerAxis() != SamplesPerAxis;
	}

	/** Secondary rays per curvature sample. */
	int32 CurvatureSecondaryRays = 32;
	double CurvatureRingRadiusCm = FHeadSizeReference::SamplingRadius;
	double CurvatureRayOffsetCm = FHeadSizeReference::SamplingRadius;
	double CurvatureRayDepthCm = FHeadSizeReference::SamplingRadius;
	/** Tonemapping bounds of the stored curvature value, in 1/cm. */
	double CurvatureConvexBoundPerCm = FHeadSizeReference::CurvatureConvexBound;
	double CurvatureConcaveBoundPerCm = FHeadSizeReference::CurvatureConcaveBound;
	/**
	 * The curvature map is baked at 1 / CurvatureResolutionDivisor of the atlas size along each axis, and its stored value
	 * is enlarged to the atlas size. 1 bakes at the atlas size. The atlas size must be a multiple of the divisor. A
	 * reduced map weakens the thin crease lines that the layer masks draw from the curvature; the delivered
	 * configuration uses 4.
	 */
	int32 CurvatureResolutionDivisor = 1;
	/** Samples per texel along each axis of the curvature bake. 0 takes SamplesPerAxis. The delivered configuration uses 2. */
	int32 CurvatureSamplesPerAxis = 0;

	/** The sample count of the curvature bake that the two values above give. */
	int32 GetCurvatureSamplesPerAxis() const
	{
		return CurvatureSamplesPerAxis > 0 ? CurvatureSamplesPerAxis : SamplesPerAxis;
	}

	/** True when the curvature bake differs from the bake at the atlas size with SamplesPerAxis. */
	bool HasSeparateCurvatureBake() const
	{
		return CurvatureResolutionDivisor != 1 || GetCurvatureSamplesPerAxis() != SamplesPerAxis;
	}

	/**
	 * The blurs of the layer masks, and the Levels operations that directly follow a blur, run at 1 / MaskBlurResolutionDivisor
	 * of the atlas size along each axis (AddLayerMaskPasses). 1 keeps them at the atlas size: the default and the
	 * delivered value. Above 1 the result changes (DESIGN.md section 14.1); the atlas size must be a multiple of the divisor.
	 */
	int32 MaskBlurResolutionDivisor = 1;

	/** Surface area of the archetype head, LOD 0, head material element, in cm^2. */
	double ReferenceSurfaceAreaCm2 = FHeadSizeReference::SurfaceArea;
	/** The guard reads s / HeadScale: a warning outside [X, Y] of SizeGuardWarn, a refusal outside [X, Y] of SizeGuardFail. */
	FVector2D SizeGuardWarn = FVector2D(0.85, 1.20);
	FVector2D SizeGuardFail = FVector2D(0.5, 2.0);

	/** Range checks of every value (samples 1 to 8, AO rays 1 to 1024, secondary rays 1 to 256, no negative length). */
	UE_API bool Validate(FString& OutError) const;
};

/** Size measures of a head mesh and the guard result for one set of bake settings. */
struct FHeadSizeMeasures
{
	double SurfaceAreaCm2 = 0.0;
	double DiagonalCm = 0.0;
	/** s = sqrt(SurfaceAreaCm2 / ReferenceSurfaceAreaCm2). */
	double SizeRatio = 0.0;
	ESizeGuardResult Guard = ESizeGuardResult::Pass;
	/** Empty for Pass; otherwise names s, HeadScale and the violated range. */
	FString GuardMessage;
};
}

#undef UE_API
