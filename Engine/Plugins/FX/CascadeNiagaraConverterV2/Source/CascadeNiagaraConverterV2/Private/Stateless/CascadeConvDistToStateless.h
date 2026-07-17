// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UDistribution;
struct FNiagaraDistributionRangeFloat;
struct FNiagaraDistributionRangeVector2;
struct FNiagaraDistributionRangeVector3;
struct FNiagaraDistributionRangeColor;
struct FNiagaraDistributionColor;
struct FNiagaraDistributionFloat;
struct FNiagaraDistributionVector2;
struct FNiagaraDistributionVector3;

namespace CascadeConvStateless
{
	/**
	 * Flatten Cascade distributions to the flat constant/range distributions the stateless pipeline uses.
	 * These handle constant and uniform-range distributions (the common LWE-eligible cases). A curve or a parameter
	 * distribution returns false — the caller logs and leaves the stateless default (real curve support is Phase C).
	 */
	bool FlattenToRangeFloat(UDistribution* Distribution, FNiagaraDistributionRangeFloat& OutRange);
	bool FlattenToRangeVector2(UDistribution* Distribution, FNiagaraDistributionRangeVector2& OutRange);
	bool FlattenToRangeVector3(UDistribution* Distribution, FNiagaraDistributionRangeVector3& OutRange);

	/** Combine a Cascade RGB colour distribution and a separate alpha distribution into a stateless colour (constant only). */
	bool FlattenToColor(UDistribution* ColorDistribution, UDistribution* AlphaDistribution, FNiagaraDistributionColor& OutColor);

	/**
	 * Combine a Cascade RGB colour distribution and alpha distribution into a stateless colour, preserving curves: if either
	 * source is a curve it becomes a sampled colour gradient over normalized age [0,1]; otherwise a constant. This is what
	 * keeps colour-over-life a curve in the Lightweight output instead of collapsing to a constant.
	 */
	bool FlattenToColorCurve(UDistribution* ColorDistribution, UDistribution* AlphaDistribution, FNiagaraDistributionColor& OutColor);

	/** Flatten to a constant float / vector2 (the curve-capable distribution types used by the scale modules). Over-life
	 *  variation is not captured — a varying source returns true but uses its first value; the caller warns. */
	bool FlattenToConstFloat(UDistribution* Distribution, FNiagaraDistributionFloat& OutFloat, bool& bOutWasConstant);
	bool FlattenToConstVector2(UDistribution* Distribution, FNiagaraDistributionVector2& OutVector, bool& bOutWasConstant);
	bool FlattenToConstVector3(UDistribution* Distribution, FNiagaraDistributionVector3& OutVector, bool& bOutWasConstant);

	/**
	 * Convert a Cascade distribution to the curve-capable stateless Vector2/Vector3 distributions used by the scale modules.
	 * A constant/uniform source becomes a constant; a curve source is sampled over normalized age [0,1] into the LUT so
	 * over-life scaling is preserved (this is what fixes size-by-life being collapsed to a constant).
	 */
	bool FlattenToVector2Curve(UDistribution* Distribution, FNiagaraDistributionVector2& OutVector);
	bool FlattenToVector3Curve(UDistribution* Distribution, FNiagaraDistributionVector3& OutVector);
	bool FlattenToFloatCurve(UDistribution* Distribution, FNiagaraDistributionFloat& OutFloat);

	/**
	 * Uniform mesh-scale variants: Cascade mesh particles scale uniformly (driven by the X component), so mesh scale must
	 * replicate X across all axes rather than use per-axis values. The range variant is for the initial mesh scale; the
	 * curve variant produces a single-channel uniform curve for Scale Mesh Size (Y/Z mirror X).
	 */
	bool FlattenToRangeVector3Uniform(UDistribution* Distribution, FNiagaraDistributionRangeVector3& OutRange);
	bool FlattenToVector3CurveUniform(UDistribution* Distribution, FNiagaraDistributionVector3& OutVector);
}
