// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Operations/MeshClusterSimplifier.h"

// Multigrid V-cycle smoother for the Vertex Sculpt tool.
//
// Each brush stamp solves a linear system L*x = b on the source mesh: L is a weighted Laplacian
// (uniform or cotangent weights) plus a falloff-weighted diagonal that anchors verts toward their
// original positions (see SolveSoftDirichlet).
namespace UE::Geometry::BrushMultiGridSmoothing
{

/**
 * Per-tool-session multigrid data for the MultiGrid brush smoother. Intended to be built once and re-used.
 */
struct FBrushMultiGridData
{
	UE::Geometry::MeshClusterSimplify::FClusterHierarchy Hierarchy;
};

/**
 * Build the multigrid hierarchy data re-used by the brush solve below.
 * Note an empty hierarchy can still be valid (e.g. for a very small or constrained mesh).
 *
 * Returns false only if the mesh has no geometry or the hierarchy build fails.
 */
DYNAMICMESH_API bool BuildBrushMultiGridData(const UE::Geometry::FDynamicMesh3& Mesh, FBrushMultiGridData& OutData);

/**
 * Soft-Dirichlet brush solve. Solves a laplacian system w/ a falloff-weighted bias term towards original positions.
 *
 * Specifically, solves: (L + diag(lambda(v))) Delta = -L*OrigPos, then sets OutPositions = OrigPos+Delta, where
 *     lambda(v) = s(v) * max(RowDiagonal(v), 0),  s(v) = LambdaScale * (1 - Weights[v])^LambdaFalloffExponent
 *  and if LockDirections is set, constrains Delta to a per-vertex ray (Delta_i = t_i * direction_i), and solves for the scalar t_i values.
 * Scaling the anchor by the Laplacian diagonal keeps a consistent relative weight between the smoothing and pinning terms, of lambda/(lambda + diagonal) = s/(s+1) --
 * independent of valence/triangle shape (a diagonal-scaled Tikhonov/ridge anchor).
 * In the center of the brush where weights=1, lambda=0, we solve for a smooth minimal surface; low-falloff verts get large lambda and stay near OrigPos.
 *
 * Solver works via applying MultiGrid V-cycles.
 * For a 'nice' mesh, the system is likely to converge in a few V-cycles.
 *
 * @param Mesh                        Source mesh.
 * @param Hierarchy                   Precomputed multigrid hierarchy for the mesh.
 * @param ActiveVerts                 Brush ROI.
 * @param ActiveVertWeights           Per-active-vert falloff in [0,1], parallel to ActiveVerts.
 * @param LambdaScale                 Boundary pinning ratio s: ratio of weights pinning towards original positions vs laplacian weight.
 * @param LambdaFalloffExponent       Shapes the LambdaScale falloff ramp: s(v) = LambdaScale * (1 - Weights[v])^p.
 *                                    p>1 holds the boundary ratio at LambdaScale but softens the anchor faster across the falloff band, so the brush interior is more free.
 * @param OutPositions                The solved positions, parallel to ActiveVerts.
 * @param NumVCycles                  Number of V-cycles (full fine-to-coarse, from level 0).
 * @param Tol                         If > 0, stop early once the full-resolution relative residual drops below it.
 * @param bUseCotanWeights            Use cotangent weights instead of uniform, preserving relative triangle shapes.
 *                                    Note: For degenerate triangles, we blend cotan weights toward uniform to keep the system stable.
 * @param LockDirections              Optional unit ray per active vert, constraining the solve to those rays (only if size matches ActiveVerts)
 * @param OutPerChannelIters          Optional per-channel V-cycle iteration counts (for tests/validation)
 * @param OutPerChannelFinalRelResidual  Optional per-channel final relative residuals (for tests/validation)
 */
DYNAMICMESH_API void SolveSoftDirichlet(
	const UE::Geometry::FDynamicMesh3& Mesh,
	const UE::Geometry::MeshClusterSimplify::FClusterHierarchy& Hierarchy,
	const TArray<int32>& ActiveVerts,
	const TArray<float>& ActiveVertWeights,
	float LambdaScale,
	double LambdaFalloffExponent,
	TArray<FVector3d>& OutPositions,
	int32 NumVCycles = 3,
	double Tol = 0.0,
	bool bUseCotanWeights = false,
	TArrayView<const FVector3d> LockDirections = {},
	TArray<int32>* OutPerChannelIters = nullptr,
	TArray<double>* OutPerChannelFinalRelResidual = nullptr);

} // namespace UE::Geometry::BrushMultiGridSmoothing
