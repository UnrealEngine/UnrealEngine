// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
struct FNiagaraDistributionCurveVector3;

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

	/** Flatten to a constant vector3 (the curve-capable distribution type used by the initial-position module). */
	bool FlattenToConstVector3(UDistribution* Distribution, FNiagaraDistributionVector3& OutVector, bool& bOutWasConstant);

	/**
	 * Convert a Cascade distribution to the curve-capable stateless distributions used by the scale/parameter modules,
	 * preserving the original curve keys: a constant/uniform source becomes a constant; a curve source keeps its keys so
	 * over-life variation is retained.
	 */
	bool FlattenToVector2Curve(UDistribution* Distribution, FNiagaraDistributionVector2& OutVector);
	bool FlattenToFloatCurve(UDistribution* Distribution, FNiagaraDistributionFloat& OutFloat);
	/** Curve-only vector3 (e.g. a mesh rotation-rate scale curve). Constant sources become a flat curve. */
	bool FlattenToCurveVector3(UDistribution* Distribution, FNiagaraDistributionCurveVector3& OutCurve);

	/**
	 * Uniform mesh-scale variants: Cascade mesh particles scale uniformly (driven by the X component), so mesh scale must
	 * replicate X across all axes rather than use per-axis values. The range variant is for the initial mesh scale; the
	 * curve variant produces a single-channel uniform curve for Scale Mesh Size (Y/Z mirror X).
	 */
	bool FlattenToRangeVector3Uniform(UDistribution* Distribution, FNiagaraDistributionRangeVector3& OutRange);
	bool FlattenToVector3CurveUniform(UDistribution* Distribution, FNiagaraDistributionVector3& OutVector);

	/**
	 * Multiply a set of Cascade size-scale distributions into a single stateless scale distribution so multiple size
	 * modules compose onto the one stateless Scale module (instead of only the first applying). The result mode follows the
	 * operands: any curve -> curve, otherwise any range -> range, otherwise constant. Returns false if any operand is an
	 * unflattenable parameter. bOutLostRangeSpread is set when a per-particle range met a curve and was folded to its midpoint.
	 */
	bool ComposeScaleToVector2(const TArray<UDistribution*>& Distributions, FNiagaraDistributionVector2& OutVector, bool& bOutLostRangeSpread);
	/** Uniform mesh variant of ComposeScaleToVector2 (X drives all axes). */
	bool ComposeScaleToVector3Uniform(const TArray<UDistribution*>& Distributions, FNiagaraDistributionVector3& OutVector, bool& bOutLostRangeSpread);
}
