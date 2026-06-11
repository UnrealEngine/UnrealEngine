// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"

#define UE_API DYNAMICMESH_API

class FProgressCancel;

namespace UE
{
namespace Geometry
{

class FDynamicMesh3;

/** Options controlling the InpaintVertexValues solve. */
struct FInpaintVertexValuesOptions
{
	/** If true, use the intrinsic Delaunay mesh to construct the sparse cotangent Laplacian matrix. */
	bool bUseIntrinsicLaplacian = false;

	/** If true, the quadratic solve parallelizes across value channels. */
	bool bUseParallel = true;

	/** Optional handle used to cancel the running solve. */
	FProgressCancel* Progress = nullptr;
};

/**
 * A single sparse per-vertex value: the Value of one Channel at one mesh VertexID.
 * Used both to specify known (fixed) constraints and to return solved values.
 */
struct FInpaintVertexValueEntry
{
	int32 VertexID = 0;
	int32 Channel = 0;
	double Value = 0.0;
};

/**
 * Smoothly inpaint per-vertex multi-channel values across a mesh.
 *
 * Given known ("fixed") values at a subset of vertices, the remaining (variable) vertices receive values
 * that minimize the biharmonic-style energy trace(W^t Q W) with Q = -L + L*M^-1*L (L is the cotangent
 * Laplacian, M the Voronoi mass matrix), subject to the fixed values being held constant.
 *
 * The solver is attribute-type agnostic: it has no knowledge of what the channels represent (bone weights,
 * color components, morph deltas, ...). In particular it performs NO normalization of the result; callers
 * are responsible for any per-vertex normalization, pruning, or clamping appropriate to their attribute.
 *
 * Values are passed and returned in a sparse (VertexID, Channel, Value) form so that attributes with many
 * mostly-zero channels (e.g. skin weights over a large skeleton) do not require a dense matrix.
 *
 * @param InMesh			Target mesh whose connectivity defines the Laplacian.
 * @param InNumChannels		Number of value channels per vertex (the column count of the solve).
 * @param InFixedVertices	Distinct mesh vertex IDs whose values are known and held fixed.
 * @param InFixedValues		Known values. every entry's VertexID must be present in FixedVertices and every
 * 							Channel must be in [0, NumChannels). Channels with no entry are treated as 0.
 * @param InOptions			Solve options.
 * @param OutValues			Solved values for the variable (non-fixed) vertices only. Only non-zero channels
 * 							are emitted. Reset on entry and left empty on failure.
 *
 * @return true on success or false if the inputs were invalid, the solve failed, or it was cancelled.
 * 
 * NOTE: GENERIC INPAINT TRANSFER IS INTERNAL WHILE UNDER ACTIVE DEVELOPMENT.
 */
	
UE_API UE_INTERNAL bool InpaintVertexValues(
	const FDynamicMesh3& InMesh,
	const int32 InNumChannels,
	TConstArrayView<int32> InFixedVertices,
	TConstArrayView<FInpaintVertexValueEntry> InFixedValues,
	const FInpaintVertexValuesOptions& InOptions,
	TArray<FInpaintVertexValueEntry>& OutValues);

} // namespace Geometry
} // namespace UE

#undef UE_API
