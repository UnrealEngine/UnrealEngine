// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Conformers/WrapConformerLocalWrap.h"

namespace UE::CharacterMeshConformer::Private
{
	void ComputeLocalFrame(
		const FVector3f& InV0, const FVector3f& InV1, const FVector3f& InV2,
		FVector3f& OutTangent, FVector3f& OutBitangent, FVector3f& OutNormal)
	{
		const FVector3f Edge1 = InV1 - InV0;
		const FVector3f Edge2 = InV2 - InV0;

		OutTangent = Edge1.GetSafeNormal();
		OutBitangent = (Edge2 - FVector3f::DotProduct(Edge2, OutTangent) * OutTangent).GetSafeNormal();
		OutNormal = FVector3f::CrossProduct(Edge1, Edge2).GetSafeNormal();
	}

	FVector3f EvaluateBarycentric(
		const FVector3f& InV0, const FVector3f& InV1, const FVector3f& InV2,
		const FVector3f& InWeights)
	{
		return InWeights.X * InV0 + InWeights.Y * InV1 + InWeights.Z * InV2;
	}

	bool ComputeWrapVertexBinding(
		const FVector3f& InVertex,
		const FIntVector3& InDriverTriangle,
		const FVector3f& InBarycentricWeights,
		TConstArrayView<FVector3f> InDriverVertices,
		FWrapVertexBinding& OutBinding)
	{
		OutBinding = FWrapVertexBinding();

		// Driver triangle indices are raw mesh-description VertexIDs; they only align with the
		// densely-built driver vertex array when the mesh description is compact. Guard against
		// non-compact (sparse) IDs rather than reading out of bounds.
		if (!InDriverVertices.IsValidIndex(InDriverTriangle.X)
			|| !InDriverVertices.IsValidIndex(InDriverTriangle.Y)
			|| !InDriverVertices.IsValidIndex(InDriverTriangle.Z))
		{
			return false;
		}

		const FVector3f& V0 = InDriverVertices[InDriverTriangle.X];
		const FVector3f& V1 = InDriverVertices[InDriverTriangle.Y];
		const FVector3f& V2 = InDriverVertices[InDriverTriangle.Z];

		OutBinding.TriangleIndices = InDriverTriangle;
		OutBinding.BarycentricWeights = InBarycentricWeights;

		FVector3f Tangent, Bitangent, Normal;
		ComputeLocalFrame(V0, V1, V2, Tangent, Bitangent, Normal);

		// Project the delta from the barycentric point to the vertex into the triangle's local coordinate system
		const FVector3f BaryPoint = EvaluateBarycentric(V0, V1, V2, InBarycentricWeights);
		const FVector3f Delta = InVertex - BaryPoint;
		OutBinding.DeltaInLocalFrame = FVector3f(
			FVector3f::DotProduct(Delta, Tangent),
			FVector3f::DotProduct(Delta, Bitangent),
			FVector3f::DotProduct(Delta, Normal));

		OutBinding.bIsBound = true;
		return true;
	}

	FVector3f EvaluateWrapVertexBinding(const FWrapVertexBinding& InBinding, TConstArrayView<FVector3f> InDeformedDriverVertices)
	{
		const FVector3f& V0 = InDeformedDriverVertices[InBinding.TriangleIndices.X];
		const FVector3f& V1 = InDeformedDriverVertices[InBinding.TriangleIndices.Y];
		const FVector3f& V2 = InDeformedDriverVertices[InBinding.TriangleIndices.Z];

		FVector3f Tangent, Bitangent, Normal;
		ComputeLocalFrame(V0, V1, V2, Tangent, Bitangent, Normal);

		return EvaluateBarycentric(V0, V1, V2, InBinding.BarycentricWeights)
			+ InBinding.DeltaInLocalFrame.X * Tangent
			+ InBinding.DeltaInLocalFrame.Y * Bitangent
			+ InBinding.DeltaInLocalFrame.Z * Normal;
	}
}
