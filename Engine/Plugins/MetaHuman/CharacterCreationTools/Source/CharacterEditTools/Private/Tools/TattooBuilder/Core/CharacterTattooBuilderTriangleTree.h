// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"

/**
 * Candidate-triangle lookup over a triangle mesh, backed by UE::Geometry::TMeshAABBTree3. 2D (UV) triangles are indexed in the
 * Z = 0 plane. Queries return every triangle whose bounds (expanded by the build's InExpand) touch the query, inclusive on all
 * axes and sorted ascending, so callers that keep the first or the strictly nearest exact hit stay deterministic. Immutable after
 * Build; copies share the tree and are safe to query from any thread.
 */
class FCharacterTattooBuilderTriangleTree
{
public:
	/**
	 * Indexes the triangles InIndices (3 per triangle) of InVertices. Empty InIndices = consecutive vertex triples (triangle soup).
	 * Triangles with an out-of-range index are indexed as a point at the origin. InExpand grows every triangle box on all axes.
	 */
	void Build(TConstArrayView<FVector3d> InVertices, TConstArrayView<int32> InIndices, double InExpand = 0.0);
	void Build(TConstArrayView<FVector3f> InVertices, TConstArrayView<int32> InIndices, double InExpand = 0.0);
	void Build(TConstArrayView<FVector2d> InVertices, TConstArrayView<int32> InIndices, double InExpand = 0.0);
	void Build(TConstArrayView<FVector2f> InVertices, TConstArrayView<int32> InIndices, double InExpand = 0.0);

	/** Drops the tree; queries return nothing. */
	void Reset();

	/** True when no triangle is indexed. */
	bool IsEmpty() const;

	/** Triangles whose bounds overlap [InLow, InHigh]. OutTriangles is reset first. */
	void Query(const FVector3d& InLow, const FVector3d& InHigh, TArray<int32>& OutTriangles) const;
	void Query(const FVector2d& InLow, const FVector2d& InHigh, TArray<int32>& OutTriangles) const;

	/** Convenience form of Query returning the array. */
	TArray<int32> Query(const FVector3d& InLow, const FVector3d& InHigh) const;
	TArray<int32> Query(const FVector2d& InLow, const FVector2d& InHigh) const;

	/** Triangles whose bounds the ray InOrigin + t * InDirection (t >= 0) touches (slab test). OutTriangles is reset first. */
	void QueryRay(const FVector3d& InOrigin, const FVector3d& InDirection, TArray<int32>& OutTriangles) const;

private:
	struct FImpl;

	void BuildFromVertices(TArray<FVector3d>&& InVertices, TConstArrayView<int32> InIndices, double InExpand);

	TSharedPtr<const FImpl> Impl;
};
