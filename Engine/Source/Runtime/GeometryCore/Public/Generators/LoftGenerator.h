// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Generators/MeshShapeGenerator.h"
#include "Generators/SweepGenerator.h"
#include "Math/MathFwd.h"
#include "VectorTypes.h"

namespace UE
{
namespace Geometry
{

/**
 * Build a 1:1 sampling of an input set of curves, so that we can loft across samples with matching indices.
 * Only additive: will not move or shift existing samples, only add new samples where needed,
 * i.e. where there is no existing within-Tolerance sample to correspond.
 *
 * @param CurveParameters one non-decreasing list of parameters per curve
 * @param Tolerance samples from different curves closer together than this share a column
 * @param OutCorrespondedParameters one parameter per column for each curve, every list the same length
 */
void GEOMETRYCORE_API BuildCorrespondingCurveParameters(
	TConstArrayView<TArray<double>> CurveParameters,
	double Tolerance,
	TArray<TArray<double>>& OutCorrespondedParameters);

/**
 * Resample a polyline at the given parameters, interpolating along its segments and clamping to its endpoints.
 *
 * @param Curve vertices of the polyline to resample
 * @param CurveParameters one non-decreasing parameter per vertex of Curve, within [0,1] when bCurveIsClosed
 * @param AtParameters parameters to sample at, sorted
 * @param bCurveIsClosed if true, the last vertex connects back to the first implicitly. Implicit end/loop point has parameter value 1.
 * @param OutCurve resampled vertices, one per element of AtParameters
 */
void GEOMETRYCORE_API ResampleCurveAtParameters(
	TConstArrayView<FVector3d> Curve,
	TConstArrayView<double> CurveParameters,
	TConstArrayView<double> AtParameters,
	bool bCurveIsClosed,
	TArray<FVector3d>& OutCurve);

/**
 * Generate a surface passing through an ordered series of curves, connecting each curve to the next with a strip of quads.
 * 
 * Note: Input Curves must have 1:1 corresponding vertices; for variably-sampled curves, can resample w/ BuildCorrespondingCurveParameters and ResampleCurveAtParameters.
 */
class FLoftGenerator : public FMeshShapeGenerator
{
public:
	/**
	 * Curves to loft through, in order. At least 2 curves are needed, or 3 when bLoopAlongLoft.
	 * Every curve must have the same vertex count, of at least 2, or at least 3 when bLoftCurvesAreClosed.
	 */
	TArray<TArray<FVector3d>> Curves;

	/** If true, the last vertex of each curve connects back to its first. */
	bool bLoftCurvesAreClosed = false;

	/** If true, the last curve connects back to the first. Requires a loft of at least 3 curves. */
	bool bLoopAlongLoft = false;

	/** If true, each quad gets its own polygroup, otherwise the loft surface is one group and each cap another. */
	bool bPolygroupPerQuad = false;

	/** Caps for the first and last curve. Only used when the curves are closed and the loft is not looped. */
	ECapType Caps[2] = { ECapType::None, ECapType::None };

	/** Optional custom texture U coordinates; if used, must have GetNumCurveTexCoords() values. Otherwise, default arc-length coords will be computed. */
	TArray<float> CurveTexCoord;

	/** Optional custom texture V coordinates; if used, must have GetNumLoftTexCoords() values. Otherwise, default arc-length coords will be computed. */
	TArray<float> LoftTexCoord;

public:
	/** Number of values a full CurveTexCoord holds: one per curve vertex, plus one for the seam when bLoftCurvesAreClosed. */
	GEOMETRYCORE_API int32 GetNumCurveTexCoords() const;

	/** Number of values a full LoftTexCoord holds: one per curve, plus one for the seam when bLoopAlongLoft. */
	GEOMETRYCORE_API int32 GetNumLoftTexCoords() const;

	/** Fill CurveTexCoord and LoftTexCoord with a default arc-length parameterization. Note these same UVs will also be applied if the arrays are left empty. */
	GEOMETRYCORE_API void SetTexCoordsFromArcLengths();

public:
	/** Generate the loft */
	GEOMETRYCORE_API virtual FMeshShapeGenerator& Generate() override;

	/** Returns false if the Curves cannot be lofted, in which case Generate() produces an empty mesh. */
	GEOMETRYCORE_API bool ValidateCurves() const;
};

} // end namespace UE::Geometry
} // end namespace UE
