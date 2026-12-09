// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Math/IntVector.h"
#include "Math/Vector.h"

/**
 * Per-vertex binding data for the wrap deformer.
 * Stores barycentric coordinates on a driver mesh triangle plus an offset
 * expressed in the triangle's local coordinate system.
 */
struct FWrapVertexBinding
{
	/** Vertex indices of the bound driver mesh triangle. */
	FIntVector3 TriangleIndices = FIntVector3::ZeroValue;

	/** Barycentric weights on that triangle. */
	FVector3f BarycentricWeights = FVector3f::ZeroVector;

	/**
	 * Offset from the barycentric point to the actual wrapped vertex,
	 * projected into the triangle's local frame (tangent, bitangent, normal).
	 */
	FVector3f DeltaInLocalFrame = FVector3f::ZeroVector;

	/** Whether this binding is valid (a closest triangle was found). */
	bool bIsBound = false;
};

namespace UE::CharacterMeshConformer::Private
{
	/** Computes tangent, bitangent and normal from three vertex positions (matching Titan's CalculateLocalCoordSystem). */
	void ComputeLocalFrame(
		const FVector3f& InV0, const FVector3f& InV1, const FVector3f& InV2,
		FVector3f& OutTangent, FVector3f& OutBitangent, FVector3f& OutNormal);

	/** Evaluates a barycentric position from three vertices and weights. */
	FVector3f EvaluateBarycentric(
		const FVector3f& InV0, const FVector3f& InV1, const FVector3f& InV2,
		const FVector3f& InWeights);

	/**
	 * Binds a vertex to a driver triangle: stores the barycentric coordinates of the vertex's closest point on the
	 * triangle, and the offset to the vertex in the triangle's local frame.
	 *
	 * @return false if the triangle references a vertex outside InDriverVertices (non-compact mesh description IDs); OutBinding is then unbound.
	 */
	bool ComputeWrapVertexBinding(
		const FVector3f& InVertex,
		const FIntVector3& InDriverTriangle,
		const FVector3f& InBarycentricWeights,
		TConstArrayView<FVector3f> InDriverVertices,
		FWrapVertexBinding& OutBinding);

	/** Rebuilds a bound vertex on the deformed driver mesh: the barycentric point plus the stored offset in the deformed triangle's frame. */
	FVector3f EvaluateWrapVertexBinding(const FWrapVertexBinding& InBinding, TConstArrayView<FVector3f> InDeformedDriverVertices);
}
