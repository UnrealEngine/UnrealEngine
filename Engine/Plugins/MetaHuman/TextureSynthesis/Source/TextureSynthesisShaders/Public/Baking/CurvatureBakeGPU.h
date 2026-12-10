// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/AOBakeGPU.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/Vector2D.h"

/**
 * Curvature mesh map of a head, as Substance Painter's ray-based curvature baker writes it with the ring pattern, ray
 * offset and depth equal to the sampling radius, and the first hit of each secondary ray.
 *
 * Per texel sample P with interpolated unit normal N, NumSecondaryRays points D_k lie on a ring of radius RingRadius in
 * the plane orthogonal to N. A ray from P + D_k + RayOffset N along -N finds the first surface point Q_k within
 * RayLength and its interpolated unit normal N_k. The sample's mean curvature is the
 * mean of (N_k - N) . (Q_k - P) / |Q_k - P|^2 over the rays that hit, in 1/cm of mesh units, convex positive. The texel
 * holds the mean over its samples. Painter's stored value is
 *
 *     v = 0.5 + 0.5 sign(c) ln(1 + 20 |c| / b) / ln 21, clamped to [0, 1],
 *
 * with b = ConvexBound for c >= 0 and b = ConcaveBound for c < 0.
 */
namespace UE::TextureSynthesis::Baking
{
/**
 * Bake values measured on the FNv1 archetype head (the test head of TextureSynthesisTestUtils.h). The size ratio
 * s = sqrt(surface area / SurfaceArea) of a head feeds the size guard of HeadBakeSettings.h. The texture synthesis
 * API uses the fixed values in centimeters of FHeadBakeSettings, which equal these values at head scale 1.
 */
struct FHeadSizeReference
{
	/** Surface area of the FNv1 archetype head, LOD 0, head material element, in cm^2: the sum of the float32 triangles in double. */
	static constexpr double SurfaceArea = 1348.4177337242281;
	/** Painter's automatic tonemapping bounds of the archetype's curvature map, measured with fixed-bound rebakes in Painter, in 1/cm. */
	static constexpr double CurvatureConvexBound = 16.57035612;
	static constexpr double CurvatureConcaveBound = 51.7602036;
	/** The AO falloff distance that matches Painter's AO on the archetype: its bounding-box diagonal, in cm. */
	static constexpr double AOAttenuationDistance = 38.6047;
	/** Painter's sampling radius on the archetype: 0.001 of the bounding-box diagonal, in cm. */
	static constexpr double SamplingRadius = 0.038604733;
};

struct FCurvatureBakeSettings
{
	int32 Width = 2048;
	int32 Height = 1024;
	/** Samples per texel along each axis. 4 gives Painter's 4 x 4 subsampling. */
	int32 SamplesPerAxis = 4;
	/** Secondary rays per sample, at equal angles on the ring. Painter uses 32. */
	int32 NumSecondaryRays = 32;
	/**
	 * Ring radius in mesh units (centimeters for the UE heads). Painter's sampling radius is 0.001 of the bounding-box
	 * diagonal, which is 0.038604733 cm on the archetype. The shader receives float(RingRadius).
	 */
	double RingRadius = FHeadSizeReference::SamplingRadius;
	/**
	 * The secondary ray starts RayOffset above the ring and ends RayLength - RayOffset below it, in mesh units. The
	 * offset and the depth equal the ring radius on the archetype, so a facing surface, such as the other lip, counts only
	 * when it is closer than the ring radius, as Painter's baker behaves on test meshes with small gaps. The shader receives float(RayOffset) and
	 * float(RayLength).
	 */
	double RayOffset = FHeadSizeReference::SamplingRadius;
	double RayLength = FHeadSizeReference::SamplingRadius + FHeadSizeReference::SamplingRadius;
	/** Tonemapping bounds in 1/cm for convex and concave curvature, applied as given. */
	float ConvexBound = static_cast<float>(FHeadSizeReference::CurvatureConvexBound);
	float ConcaveBound = static_cast<float>(FHeadSizeReference::CurvatureConcaveBound);
	/** Gutter width in texel diagonals, as in the AO bake. */
	int32 GutterSize = 4;
};

struct FCurvatureBakeResult
{
	/** Width * Height mean curvatures in 1/cm, row-major, row 0 at V = 0. Zero for an empty texel. */
	TArray<float> Curvature;
	/** Painter's stored value of each texel with the settings' bounds. 0.5 for an empty texel. */
	TArray<float> Value;
	/** Per texel: low 16 bits hold the number of samples with at least one secondary hit; bit 16 marks a gutter texel. */
	TArray<uint32> TexelInfo;
	/** Smallest and largest curvature of the covered texels, in 1/cm. */
	FVector2f RawRange = FVector2f::ZeroVector;
};
}
