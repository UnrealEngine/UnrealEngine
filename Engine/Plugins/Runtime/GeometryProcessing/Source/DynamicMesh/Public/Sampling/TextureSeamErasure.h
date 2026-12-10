// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "Templates/PimplPtr.h"

#define UE_API DYNAMICMESH_API

namespace UE
{
namespace Geometry
{

namespace Private
{
	struct FTextureSeamErasureState;
}

/** The two UV segments of one seam edge. UVs are in [0,1] over the whole texture. */
struct FTextureSeamEdgePair
{
	FVector2d A0, A1;
	/** Side B's segment, with B0 at the same mesh vertex as A0 */
	FVector2d B0, B1;
};

struct FTextureSeamErasureOptions
{
	/** Strength of the seam term relative to keeping texels at their baked values */
	double SeamWeight = 100.0;
	/** Seam sample points per texel of seam length */
	double SamplesPerTexel = 3.0;
	/**
	 * Scales the estimated-cost budget for Factorize. The estimate depends on the solver implementation.
	 * At 1, typical texture layouts are well within budget. 10 is lenient. Set to 0 to disable the limit.
	 */
	double CostLimitScale = 1.0;
};

/** Outcome of FTextureSeamErasure::Factorize */
enum class ETextureSeamErasureFactorizeResult : uint8
{
	Success,
	/** SetSeams found no texels to change */
	NoSeams,
	/** The estimated factorization cost exceeds the budget set by CostLimitScale */
	OverCostBudget,
	/** The texel weight count doesn't match GetTexels(), or the factorization failed */
	Failed,
};

/**
 * Adjusts texels near UV seams so bilinear samples taken on the two sides of every seam agree, while keeping texels near their baked values.
 * Minimizes SeamWeight * (squared seam mismatch, integrated along each seam) + sum of TexelWeight * (texel - baked)^2.
 * Only texels in the bilinear footprint of some seam sample change.
 *
 * The system depends only on the seams, the texture size and the texel weights. Call SetSeams and Factorize once, then Solve for each set of baked values.
 */
class FTextureSeamErasure
{
public:
	UE_API FTextureSeamErasure();
	UE_API ~FTextureSeamErasure();
	UE_API FTextureSeamErasure(FTextureSeamErasure&&);
	UE_API FTextureSeamErasure& operator=(FTextureSeamErasure&&);

	/** Builds the seam samples and finds the texels they touch. Clears any previous factorization. Finds no texels if the texture has more than MAX_int32 texels. */
	UE_API void SetSeams(TConstArrayView<FTextureSeamEdgePair> InSeams, FIntPoint InDimensions, const FTextureSeamErasureOptions& InOptions);

	/** @return Indices (Y * Width + X) of the texels the solve can change. Solve uses this order. */
	UE_API TConstArrayView<int32> GetTexels() const;

	/**
	 * Factorizes the system.
	 * @param InTexelWeights Weight holding each texel of GetTexels() to its baked value. Use a small weight for texels whose baked value is unreliable.
	 * @return Success, or the reason the system wasn't factorized.
	 */
	UE_API ETextureSeamErasureFactorizeResult Factorize(TConstArrayView<double> InTexelWeights);

	/** @return true once Factorize() has succeeded. */
	UE_API bool IsFactorized() const;

	/**
	 * Solves for one set of baked values.
	 * @param InBakedValues Baked value of each texel of GetTexels().
	 * @param OutValues Adjusted value of each texel of GetTexels().
	 * @return false if not factorized or the sizes don't match.
	 */
	UE_API bool Solve(TConstArrayView<float> InBakedValues, TArrayView<float> OutValues) const;

private:
	TPimplPtr<Private::FTextureSeamErasureState> State;
};

} // namespace Geometry
} // namespace UE

#undef UE_API
