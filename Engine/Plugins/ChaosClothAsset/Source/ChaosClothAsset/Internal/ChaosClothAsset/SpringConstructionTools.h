// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Math/IntVector.h"
#include "Math/Vector.h"
#include "Templates/TypeHash.h"

namespace Chaos { class IDebugDrawInterface; }
namespace Chaos::Softs { class FPBDFlatWeightMapView; }

namespace UE::Chaos::ClothAsset
{
	/**
	 * Spring pairing shared by the cloth and outfit spring config nodes.
	 * Source and target are either the same sim mesh (cloth) or two different sim meshes (outfit pieces), the bIsSameMesh flag enables the self pairing filters.
	 * Vertex-vertex pairs are stored as (SourceIndex, TargetIndex), canonicalized to (min, max) on the same mesh so duplicates collapse.
	 */
	struct FSpringConstructionTools
	{
		//~ Vertex-vertex springs

		/** Connect each source vertex to its closest target vertex. */
		static CHAOSCLOTHASSET_API void AppendSourceToClosestTarget(
			const TSet<int32>& SourceVertices,
			const TSet<int32>& TargetVertices,
			TConstArrayView<FVector3f> SourcePositions,
			TConstArrayView<FVector3f> TargetPositions,
			bool bIsSameMesh,
			TSet<FIntVector2>& OutConstraints);

		/** Connect every source vertex to every target vertex. */
		static CHAOSCLOTHASSET_API void AppendSourceToAllTargets(
			const TSet<int32>& SourceVertices,
			const TSet<int32>& TargetVertices,
			int32 NumSourcePositions,
			int32 NumTargetPositions,
			bool bIsSameMesh,
			TSet<FIntVector2>& OutConstraints);

		//~ Vertex-face springs

		/** One side of a vertex-face pairing. Normals are only read on the source side by the ray method, triangles only on the target side. */
		struct FMesh
		{
			TConstArrayView<FVector3f> Positions;
			TConstArrayView<FVector3f> Normals;
			TConstArrayView<FIntVector3> Triangles;
		};

		/** A source vertex paired with a target face, and how the target point on the face gets resolved. */
		struct FVertexFacePair
		{
			enum struct EIntersectionType : uint8
			{
				Closest,
				Ray,
				RayFlipped
			};

			int32 SourceVertex;
			int32 TargetFace;
			EIntersectionType IntersectionType;

			bool operator==(const FVertexFacePair& Other) const
			{
				return SourceVertex == Other.SourceVertex && TargetFace == Other.TargetFace && IntersectionType == Other.IntersectionType;
			}

			friend uint32 GetTypeHash(const FVertexFacePair& Pair)
			{
				return HashCombineFast(HashCombineFast(::GetTypeHash(Pair.SourceVertex), ::GetTypeHash(Pair.TargetFace)), ::GetTypeHash((uint8)Pair.IntersectionType));
			}
		};

		/** Connect each source vertex to the closest target face. */
		static CHAOSCLOTHASSET_API void AppendVertexToClosestFace(
			const TSet<int32>& SourceVertices,
			const TSet<int32>& TargetFaces,
			const FMesh& Source,
			const FMesh& Target,
			bool bIsSameMesh,
			TSet<FVertexFacePair>& OutPairs);

		/** Connect each source vertex to the target face hit by a ray along its normal, within MaxRayLength. */
		static CHAOSCLOTHASSET_API void AppendVertexToRayHitFace(
			const TSet<int32>& SourceVertices,
			const TSet<int32>& TargetFaces,
			const FMesh& Source,
			const FMesh& Target,
			bool bFlipRayNormal,
			float MaxRayLength,
			bool bIsSameMesh,
			TSet<FVertexFacePair>& OutPairs);

		/** Connect each source vertex to every target face within Radius. On the same mesh, faces touching the source vertex's N-ring (DisableNeighborDistance) are skipped. */
		static CHAOSCLOTHASSET_API void AppendVertexToFacesWithinRadius(
			const TSet<int32>& SourceVertices,
			const TSet<int32>& TargetFaces,
			const FMesh& Source,
			const FMesh& Target,
			float Radius,
			int32 DisableNeighborDistance,
			bool bIsSameMesh,
			TSet<FVertexFacePair>& OutPairs);

		/** Tetrahedralize the source vertices and target face vertices together, and connect each source vertex to the target faces it shares a tetrahedron with. */
		static CHAOSCLOTHASSET_API void AppendVertexToTetrahedralizedFaces(
			const TSet<int32>& SourceVertices,
			const TSet<int32>& TargetFaces,
			const FMesh& Source,
			const FMesh& Target,
			bool bSkipZeroVolumeTets,
			bool bIsSameMesh,
			TSet<FVertexFacePair>& OutPairs);

		/**
		 * Resolve the pairs into spring end points: the target face vertices and the barycentric weights of the target point.
		 * The face vertices are ordered so that the source vertex lies on the face's normal side, as required by the repulsion constraints.
		 */
		static CHAOSCLOTHASSET_API void ResolveVertexFacePairs(
			const TSet<FVertexFacePair>& Pairs,
			const FMesh& Source,
			const FMesh& Target,
			TArray<int32>& OutSourceVertices,
			TArray<FIntVector3>& OutTargetVertices,
			TArray<FVector3f>& OutTargetWeights);

		/** Rest length = distance from the source vertex to the target point, times RestLengthScale. */
		static CHAOSCLOTHASSET_API void CalculateRestLengthsFromPositions(
			TConstArrayView<FVector3f> SourcePositions,
			TConstArrayView<FVector3f> TargetPositions,
			TConstArrayView<int32> SourceVertices,
			TConstArrayView<FIntVector3> TargetVertices,
			TConstArrayView<FVector3f> TargetWeights,
			float RestLengthScale,
			TArray<float>& OutRestLengths);

		/** Rest length = source vertex thickness + target point thickness, each side reading its own thickness map (Low when a side has no map). */
		static CHAOSCLOTHASSET_API void CalculateRestLengthsFromThickness(
			const ::Chaos::Softs::FPBDFlatWeightMapView& SourceThickness,
			const ::Chaos::Softs::FPBDFlatWeightMapView& TargetThickness,
			TConstArrayView<int32> SourceVertices,
			TConstArrayView<FIntVector3> TargetVertices,
			TConstArrayView<FVector3f> TargetWeights,
			TArray<float>& OutRestLengths);

#if WITH_EDITOR
		//~ Debug draw

		/** Draw the AppendVertexToFacesWithinRadius search region, a sphere of Radius around each source vertex. */
		static CHAOSCLOTHASSET_API void DebugDrawVertexToFacesWithinRadius(
			::Chaos::IDebugDrawInterface& DebugDrawInterface,
			const TSet<int32>& SourceVertices,
			const FMesh& Source,
			float Radius);

		/** Draw the AppendVertexToRayHitFace rays, a MaxRayLength segment along each source vertex normal. */
		static CHAOSCLOTHASSET_API void DebugDrawVertexToRayHitFace(
			::Chaos::IDebugDrawInterface& DebugDrawInterface,
			const TSet<int32>& SourceVertices,
			const FMesh& Source,
			bool bFlipRayNormal,
			float MaxRayLength);
#endif
	};
}
