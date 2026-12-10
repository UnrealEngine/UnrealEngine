// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "MathUtil.h"
#include "GenericPlatform/GenericPlatformMath.h"

namespace UE {
namespace Geometry {
	
enum class EFBMMode : uint8
{
	/**
	 * Classic Perlin Noise
	 */
	Standard,

	/**
	 * Turbulent Modifier, creating upward bumps.
	 */
	Turbulent,

	/**
	 * Ridge Modifier, creating sharper creases and ridges.
	 */
	Ridge
};

template <typename T>
T FractalBrownianMotionNoise(
	const EFBMMode FBMMode, 
	const uint32 OctaveCount,
	const Math::TVector2<T> Coords, //< sampling coordinates
	const T Lacunarity, //< multiplier to apply to frequency from one octave to the next finer one
	const T Gain, //< weight to apply to amplitude from one octave to the next finer one
	const T Smoothness, //< smoothness amount to apply to turbulent and ridge modes
	const T Gamma) //< gamma to apply to turbulent and ridge
{
	T Amplitude{ 1. };

	checkSlow(Smoothness >= T(0.));
	checkSlow(Gain > T(0.));
	checkSlow(Lacunarity > T(0.));
	checkSlow(Gamma > T(0.));

	const T SmoothEps = Smoothness * T(0.01);
	FVector2d ST(Coords.X, Coords.Y);

	T TotalOffset{ 0. };

	for (uint32 Octave = 0; Octave < OctaveCount; ++Octave)
	{
		T Offset = FMath::PerlinNoise2D(ST);
		switch (FBMMode) {
		case EFBMMode::Standard:
			// nothing to be done
			break;
		case EFBMMode::Turbulent:
			Offset = static_cast<T>(FMath::Pow(2. * FMath::Sqrt(Offset * Offset + SmoothEps), Gamma));
			break;
		case EFBMMode::Ridge:
			// Smoothing can push the base below 0, which Pow can't take to a fractional gamma.
			Offset = static_cast<T>(FMath::Pow(FMath::Max(1. - FMath::Sqrt(Offset * Offset + SmoothEps), 0.), Gamma));
			break;
		};

		TotalOffset += Amplitude * Offset;
		ST *= Lacunarity;
		Amplitude *= Gain;
	}

	return TotalOffset;
}

/** @return Upper bound on the magnitude of FractalBrownianMotionNoise with these parameters, over all sampling coordinates. */
template <typename T>
T FractalBrownianMotionNoiseMaxMagnitude(
	const EFBMMode FBMMode,
	const uint32 OctaveCount,
	const T Gain,
	const T Smoothness,
	const T Gamma)
{
	// Perlin noise is in [-1, 1]. Octave bounds mirror FractalBrownianMotionNoise's expressions, mixing T and double the same way.
	const T SmoothEps = Smoothness * T(0.01);
	double MaxOctaveOffset = 1.;
	if (FBMMode == EFBMMode::Turbulent)
	{
		MaxOctaveOffset = FMath::Pow(2. * FMath::Sqrt(T(1.) + SmoothEps), static_cast<double>(Gamma));
	}
	else if (FBMMode == EFBMMode::Ridge)
	{
		MaxOctaveOffset = FMath::Pow(FMath::Max(1. - FMath::Sqrt(SmoothEps), 0.), static_cast<double>(Gamma));
	}

	double MaxOffset = 0.;
	double Amplitude = 1.;
	for (uint32 Octave = 0; Octave < OctaveCount; ++Octave)
	{
		MaxOffset += Amplitude * MaxOctaveOffset;
		Amplitude *= static_cast<double>(Gain);
	}

	// Pad by a few T rounding errors per octave: the sampler rounds each octave, amplitude and partial sum to T.
	const double RoundingPad = 2. * static_cast<double>(OctaveCount + 1) * static_cast<double>(TMathUtil<T>::Epsilon);
	return static_cast<T>(MaxOffset * (1. + RoundingPad));
}

} // namespace Geometry
} // namespace UE