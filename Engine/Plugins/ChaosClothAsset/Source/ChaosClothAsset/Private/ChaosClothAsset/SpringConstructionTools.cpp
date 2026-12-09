// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/SpringConstructionTools.h"
#include "Algo/MaxElement.h"
#include "Chaos/PBDFlatWeightMap.h"
#include "Chaos/TriangleMesh.h"
#include "CompGeom/Delaunay3.h"
#include "Containers/Map.h"
#include "Distance/DistPoint3Triangle3.h"
#include "Intersection/IntrRay3Triangle3.h"
#include "Spatial/MeshAABBTree3.h"
#include "Spatial/SparseDynamicPointOctree3.h"
#include "TriangleTypes.h"

#if WITH_EDITOR
#include "Chaos/ChaosDebugDrawInterface.h"
#endif

namespace UE::Chaos::ClothAsset
{
	namespace Private
	{
		static void AddConstraint(int32 SourceIndex, int32 TargetIndex, bool bIsSameMesh, TSet<FIntVector2>& OutConstraints)
		{
			if (bIsSameMesh && SourceIndex > TargetIndex)
			{
				Swap(SourceIndex, TargetIndex);
			}
			OutConstraints.Add(FIntVector2(SourceIndex, TargetIndex));
		}

		// Target mesh restricted to the target face set, for the AABB tree queries
		struct FFaceSetMeshAdapter
		{
			const TSet<int32>& TargetFaces;
			TConstArrayView<FIntVector3> Elements;
			TConstArrayView<FVector3f> Positions;
			int32 MaxTriangleId;

			FFaceSetMeshAdapter(const TSet<int32>& InTargetFaces, const FSpringConstructionTools::FMesh& InTarget)
				: TargetFaces(InTargetFaces)
				, Elements(InTarget.Triangles)
				, Positions(InTarget.Positions)
			{
				check(!TargetFaces.IsEmpty());
				MaxTriangleId = *Algo::MaxElement(TargetFaces);
			}

			bool IsTriangle(int32 Index) const
			{
				return TargetFaces.Contains(Index);
			}

			bool IsVertex(int32 Index) const
			{
				return Positions.IsValidIndex(Index);
			}

			int32 MaxTriangleID() const
			{
				return MaxTriangleId;
			}

			int32 TriangleCount() const
			{
				return TargetFaces.Num();
			}

			int32 VertexCount() const
			{
				return Positions.Num();
			}

			uint64 GetChangeStamp() const
			{
				return 1;  // No concept of change
			}

			UE::Geometry::FIndex3i GetTriangle(int32 Index) const
			{
				const FIntVector3& Element = Elements[Index];
				return UE::Geometry::FIndex3i(Element[0], Element[1], Element[2]);
			}

			FVector3d GetVertex(int32 Index) const
			{
				return FVector3d(Positions[Index]);
			}

			void GetTriVertices(int32 TriID, FVector3d& V0, FVector3d& V1, FVector3d& V2) const
			{
				const FIntVector3& Element = Elements[TriID];
				V0 = FVector3d(Positions[Element[0]]);
				V1 = FVector3d(Positions[Element[1]]);
				V2 = FVector3d(Positions[Element[2]]);
			}
		};

		// On the same mesh, a vertex can't be tied to a face it belongs to
		static bool IsFaceUsable(TConstArrayView<FIntVector3> TargetTriangles, int32 Face, int32 SourceVertex, bool bIsSameMesh)
		{
			return !bIsSameMesh || (TargetTriangles[Face][0] != SourceVertex && TargetTriangles[Face][1] != SourceVertex && TargetTriangles[Face][2] != SourceVertex);
		}

		static UE::Geometry::FTriangle3f MakeTriangle(const FSpringConstructionTools::FMesh& Target, const FIntVector3& Element)
		{
			UE::Geometry::FTriangle3f Triangle;
			Triangle.V[0] = Target.Positions[Element[0]];
			Triangle.V[1] = Target.Positions[Element[1]];
			Triangle.V[2] = Target.Positions[Element[2]];
			return Triangle;
		}
	}

	void FSpringConstructionTools::AppendSourceToClosestTarget(
		const TSet<int32>& SourceVertices,
		const TSet<int32>& TargetVertices,
		TConstArrayView<FVector3f> SourcePositions,
		TConstArrayView<FVector3f> TargetPositions,
		bool bIsSameMesh,
		TSet<FIntVector2>& OutConstraints)
	{
		constexpr int32 MaxBruteForceTargetCount = 500;
		constexpr int32 MaxBruteForceCompareCount = 10000;
		if (TargetVertices.Num() <= MaxBruteForceTargetCount || (int64)SourceVertices.Num() * TargetVertices.Num() <= MaxBruteForceCompareCount)
		{
			for (const int32 SourceIndex : SourceVertices)
			{
				if (!SourcePositions.IsValidIndex(SourceIndex))
				{
					continue;
				}
				const FVector3f& SourcePos = SourcePositions[SourceIndex];
				int32 ClosestIndex = INDEX_NONE;
				float ClosestDistSq = UE_MAX_FLT;
				for (const int32 TargetIndex : TargetVertices)
				{
					if ((!bIsSameMesh || SourceIndex != TargetIndex) && TargetPositions.IsValidIndex(TargetIndex))
					{
						const float DistSq = FVector3f::DistSquared(SourcePos, TargetPositions[TargetIndex]);
						if (DistSq < ClosestDistSq)
						{
							ClosestDistSq = DistSq;
							ClosestIndex = TargetIndex;
						}
					}
				}
				if (ClosestIndex != INDEX_NONE)
				{
					Private::AddConstraint(SourceIndex, ClosestIndex, bIsSameMesh, OutConstraints);
				}
			}
		}
		else
		{
			UE::Geometry::FSparseDynamicPointOctree3 Octree;
			UE::Geometry::FAxisAlignedBox3d BBox;
			for (const int32 TargetIndex : TargetVertices)
			{
				if (TargetPositions.IsValidIndex(TargetIndex))
				{
					BBox.Contain(FVector3d(TargetPositions[TargetIndex]));
				}
			}

			Octree.ConfigureFromPointCountEstimate(BBox.MaxDim(), TargetVertices.Num());

			for (const int32 TargetIndex : TargetVertices)
			{
				if (TargetPositions.IsValidIndex(TargetIndex))
				{
					Octree.InsertPoint_DynamicExpand(TargetIndex,
						[&TargetPositions](int32 Index)
						{
							return FVector3d(TargetPositions[Index]);
						}
					);
				}
			}

			TArray<const UE::Geometry::FSparsePointOctreeCell*> Buffer;
			for (const int32 SourceIndex : SourceVertices)
			{
				if (!SourcePositions.IsValidIndex(SourceIndex))
				{
					continue;
				}
				const FVector3f& SourcePos = SourcePositions[SourceIndex];

				const int32 ClosestTargetIndex = Octree.FindClosestPoint(FVector3d(SourcePos), UE_BIG_NUMBER,
					[SourceIndex, bIsSameMesh](int32 Index)
					{
						return !bIsSameMesh || Index != SourceIndex;
					},
					[&SourcePos, &TargetPositions](int32 Index)
					{
						return (double)FVector3f::DistSquared(SourcePos, TargetPositions[Index]);
					}, &Buffer);

				if (ensure(TargetPositions.IsValidIndex(ClosestTargetIndex)))
				{
					Private::AddConstraint(SourceIndex, ClosestTargetIndex, bIsSameMesh, OutConstraints);
				}
			}
		}
	}

	void FSpringConstructionTools::AppendSourceToAllTargets(
		const TSet<int32>& SourceVertices,
		const TSet<int32>& TargetVertices,
		int32 NumSourcePositions,
		int32 NumTargetPositions,
		bool bIsSameMesh,
		TSet<FIntVector2>& OutConstraints)
	{
		for (const int32 SourceIndex : SourceVertices)
		{
			if (SourceIndex < 0 || SourceIndex >= NumSourcePositions)
			{
				continue;
			}
			for (const int32 TargetIndex : TargetVertices)
			{
				if ((!bIsSameMesh || SourceIndex != TargetIndex) && TargetIndex >= 0 && TargetIndex < NumTargetPositions)
				{
					Private::AddConstraint(SourceIndex, TargetIndex, bIsSameMesh, OutConstraints);
				}
			}
		}
	}

	void FSpringConstructionTools::AppendVertexToClosestFace(
		const TSet<int32>& SourceVertices,
		const TSet<int32>& TargetFaces,
		const FMesh& Source,
		const FMesh& Target,
		bool bIsSameMesh,
		TSet<FVertexFacePair>& OutPairs)
	{
		using namespace UE::Geometry;
		const Private::FFaceSetMeshAdapter MeshAdapter(TargetFaces, Target);
		TMeshAABBTree3<Private::FFaceSetMeshAdapter> Tree(&MeshAdapter);

		for (const int32 SourceVertex : SourceVertices)
		{
			if (!Source.Positions.IsValidIndex(SourceVertex))
			{
				continue;
			}

			double NearestDistSq;
			const int32 HitFace = Tree.FindNearestTriangle(FVector3d(Source.Positions[SourceVertex]), NearestDistSq,
				IMeshSpatial::FQueryOptions([&Target, SourceVertex, bIsSameMesh](int32 Face)
					{
						return Private::IsFaceUsable(Target.Triangles, Face, SourceVertex, bIsSameMesh);
					}));

			if (HitFace != IndexConstants::InvalidID)
			{
				check(TargetFaces.Contains(HitFace));
				OutPairs.Add({ SourceVertex, HitFace, FVertexFacePair::EIntersectionType::Closest });
			}
		}
	}

	void FSpringConstructionTools::AppendVertexToRayHitFace(
		const TSet<int32>& SourceVertices,
		const TSet<int32>& TargetFaces,
		const FMesh& Source,
		const FMesh& Target,
		bool bFlipRayNormal,
		float MaxRayLength,
		bool bIsSameMesh,
		TSet<FVertexFacePair>& OutPairs)
	{
		using namespace UE::Geometry;
		const Private::FFaceSetMeshAdapter MeshAdapter(TargetFaces, Target);
		TMeshAABBTree3<Private::FFaceSetMeshAdapter> Tree(&MeshAdapter);

		for (const int32 SourceVertex : SourceVertices)
		{
			if (!Source.Positions.IsValidIndex(SourceVertex) || !Source.Normals.IsValidIndex(SourceVertex))
			{
				continue;
			}

			const FRay3d Ray(FVector3d(Source.Positions[SourceVertex]), FVector3d(bFlipRayNormal ? -Source.Normals[SourceVertex] : Source.Normals[SourceVertex]));
			const int32 HitFace = Tree.FindNearestHitTriangle(Ray,
				IMeshSpatial::FQueryOptions(MaxRayLength, [&Target, SourceVertex, bIsSameMesh](int32 Face)
					{
						return Private::IsFaceUsable(Target.Triangles, Face, SourceVertex, bIsSameMesh);
					}));

			if (HitFace != IndexConstants::InvalidID)
			{
				check(TargetFaces.Contains(HitFace));
				OutPairs.Add({ SourceVertex, HitFace, bFlipRayNormal ? FVertexFacePair::EIntersectionType::RayFlipped : FVertexFacePair::EIntersectionType::Ray });
			}
		}
	}

	void FSpringConstructionTools::AppendVertexToFacesWithinRadius(
		const TSet<int32>& SourceVertices,
		const TSet<int32>& TargetFaces,
		const FMesh& Source,
		const FMesh& Target,
		float Radius,
		int32 DisableNeighborDistance,
		bool bIsSameMesh,
		TSet<FVertexFacePair>& OutPairs)
	{
		using namespace UE::Geometry;

		// The N-ring exclusion only has a meaning when source and target share a topology
		::Chaos::FTriangleMesh TriangleMesh;
		if (bIsSameMesh)
		{
			static_assert(sizeof(::Chaos::TVec3<int32>) == sizeof(FIntVector3));
			const TConstArrayView<::Chaos::TVec3<int32>> ChaosElements(reinterpret_cast<const ::Chaos::TVec3<int32>*>(Target.Triangles.GetData()), Target.Triangles.Num());
			TriangleMesh.Init(ChaosElements, 0, Target.Positions.Num(), false);
		}

		const Private::FFaceSetMeshAdapter MeshAdapter(TargetFaces, Target);
		TMeshAABBTree3<Private::FFaceSetMeshAdapter> Tree(&MeshAdapter);

		const float RadiusSq = Radius * Radius;

		for (const int32 SourceVertex : SourceVertices)
		{
			if (!Source.Positions.IsValidIndex(SourceVertex))
			{
				continue;
			}
			const FVector3d Position(Source.Positions[SourceVertex]);

			const TSet<int32> DisabledNeighbors = bIsSameMesh ? TriangleMesh.GetNRing(SourceVertex, DisableNeighborDistance) : TSet<int32>();

			TMeshAABBTree3<Private::FFaceSetMeshAdapter>::FTreeTraversal Traversal;
			Traversal.NextBoxF = [RadiusSq, &Position](const FAxisAlignedBox3d& Box, int32 Depth)
				{
					return Box.DistanceSquared(Position) < RadiusSq;
				};
			Traversal.NextTriangleF = [RadiusSq, &Source, &Target, SourceVertex, &OutPairs](int32 TriangleID)
				{
					FDistPoint3Triangle3f Dist(Source.Positions[SourceVertex], Private::MakeTriangle(Target, Target.Triangles[TriangleID]));
					if (Dist.ComputeResult() < RadiusSq)
					{
						OutPairs.Add({ SourceVertex, TriangleID, FVertexFacePair::EIntersectionType::Closest });
					}
				};

			const IMeshSpatial::FQueryOptions QueryOptions([&DisabledNeighbors, &Target](int32 Face)
				{
					const FIntVector3& Element = Target.Triangles[Face];
					return !(DisabledNeighbors.Contains(Element[0]) || DisabledNeighbors.Contains(Element[1]) || DisabledNeighbors.Contains(Element[2]));
				});

			Tree.DoTraversal(Traversal, QueryOptions);
		}
	}

	void FSpringConstructionTools::AppendVertexToTetrahedralizedFaces(
		const TSet<int32>& SourceVertices,
		const TSet<int32>& TargetFaces,
		const FMesh& Source,
		const FMesh& Target,
		bool bSkipZeroVolumeTets,
		bool bIsSameMesh,
		TSet<FVertexFacePair>& OutPairs)
	{
		// Target faces incident to each target vertex, to recognize the tet faces that are target faces
		TMap<int32, TArray<int32>> TargetVertexToFaces;
		for (const int32 Face : TargetFaces)
		{
			if (!Target.Triangles.IsValidIndex(Face))
			{
				continue;
			}
			const FIntVector3& Element = Target.Triangles[Face];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				TargetVertexToFaces.FindOrAdd(Element[Corner]).Add(Face);
			}
		}

		// One point cloud made of the source vertices then the target face vertices, each point remembering which vertex it is on either side
		// On the same mesh a vertex is a single point whatever its roles, on two meshes the two index spaces stay apart
		TArray<FVector3f> Points;
		TArray<int32> PointSourceVertices;  // INDEX_NONE when the point isn't a source vertex
		TArray<int32> PointTargetVertices;  // INDEX_NONE when the point isn't a target face vertex
		TMap<int32, int32> TargetVertexToPoint;
		for (const int32 SourceVertex : SourceVertices)
		{
			if (!Source.Positions.IsValidIndex(SourceVertex))
			{
				continue;
			}
			Points.Add(Source.Positions[SourceVertex]);
			PointSourceVertices.Add(SourceVertex);
			PointTargetVertices.Add(bIsSameMesh && TargetVertexToFaces.Contains(SourceVertex) ? SourceVertex : INDEX_NONE);
			if (bIsSameMesh)
			{
				TargetVertexToPoint.Add(SourceVertex, Points.Num() - 1);
			}
		}
		for (const TPair<int32, TArray<int32>>& TargetVertexFaces : TargetVertexToFaces)
		{
			const int32 TargetVertex = TargetVertexFaces.Key;
			if (!TargetVertexToPoint.Contains(TargetVertex) && Target.Positions.IsValidIndex(TargetVertex))
			{
				Points.Add(Target.Positions[TargetVertex]);
				PointSourceVertices.Add(INDEX_NONE);
				PointTargetVertices.Add(TargetVertex);
				TargetVertexToPoint.Add(TargetVertex, Points.Num() - 1);
			}
		}

		// Return the target face made of these three points, or INDEX_NONE
		auto FindTargetFace = [&PointTargetVertices, &TargetVertexToFaces, &Target](const FIntVector3& FacePoints) -> int32
			{
				const FIntVector3 Vertices(PointTargetVertices[FacePoints[0]], PointTargetVertices[FacePoints[1]], PointTargetVertices[FacePoints[2]]);
				if (Vertices[0] == INDEX_NONE || Vertices[1] == INDEX_NONE || Vertices[2] == INDEX_NONE ||
					Vertices[0] == Vertices[1] || Vertices[0] == Vertices[2] || Vertices[1] == Vertices[2])
				{
					return INDEX_NONE;
				}
				for (const int32 Face : TargetVertexToFaces[Vertices[0]])
				{
					const FIntVector3& Element = Target.Triangles[Face];
					if (Element[0] == Element[1] || Element[0] == Element[2] || Element[1] == Element[2])
					{
						continue;
					}
					if ((Element[0] == Vertices[0] || Element[0] == Vertices[1] || Element[0] == Vertices[2]) &&
						(Element[1] == Vertices[0] || Element[1] == Vertices[1] || Element[1] == Vertices[2]) &&
						(Element[2] == Vertices[0] || Element[2] == Vertices[1] || Element[2] == Vertices[2]))
					{
						return Face;
					}
				}
				return INDEX_NONE;
			};

		UE::Geometry::FDelaunay3 Delaunay;
		if (!Delaunay.Triangulate(Points))
		{
			return;
		}
		for (const FIntVector4& Tet : Delaunay.GetTetrahedra())
		{
			for (int32 TetFaceIndex = 0; TetFaceIndex < 4; ++TetFaceIndex)
			{
				// A tet face that is a target face gets tied to the opposite tet vertex when that one is a source vertex
				const FIntVector3 FacePoints(Tet[TetFaceIndex], Tet[(TetFaceIndex + 1) % 4], Tet[(TetFaceIndex + 2) % 4]);
				const int32 TargetFace = FindTargetFace(FacePoints);
				if (TargetFace == INDEX_NONE)
				{
					continue;
				}
				const int32 SourceVertex = PointSourceVertices[Tet[(TetFaceIndex + 3) % 4]];
				if (SourceVertex == INDEX_NONE)
				{
					continue;
				}
				check(Private::IsFaceUsable(Target.Triangles, TargetFace, SourceVertex, bIsSameMesh));

				if (bSkipZeroVolumeTets)
				{
					const FVector3f& VertexPosition = Source.Positions[SourceVertex];
					const FIntVector3& Element = Target.Triangles[TargetFace];
					const FVector3f A = Target.Positions[Element[0]] - VertexPosition;
					const FVector3f B = Target.Positions[Element[1]] - VertexPosition;
					const FVector3f C = Target.Positions[Element[2]] - VertexPosition;
					if (FMath::Abs(FVector3f::DotProduct(A, FVector3f::CrossProduct(B, C))) < UE_KINDA_SMALL_NUMBER)
					{
						continue;
					}
				}

				OutPairs.Add({ SourceVertex, TargetFace, FVertexFacePair::EIntersectionType::Closest });
			}
		}
	}

	void FSpringConstructionTools::ResolveVertexFacePairs(
		const TSet<FVertexFacePair>& Pairs,
		const FMesh& Source,
		const FMesh& Target,
		TArray<int32>& OutSourceVertices,
		TArray<FIntVector3>& OutTargetVertices,
		TArray<FVector3f>& OutTargetWeights)
	{
		using namespace UE::Geometry;
		const int32 NumPairs = Pairs.Num();
		OutSourceVertices.Reset(NumPairs);
		OutTargetVertices.Reset(NumPairs);
		OutTargetWeights.Reset(NumPairs);

		for (const FVertexFacePair& Pair : Pairs)
		{
			FIntVector3 Element = Target.Triangles[Pair.TargetFace];
			const FTriangle3f Triangle = Private::MakeTriangle(Target, Element);
			const FVector3f ChaosNormal = -Triangle.Normal();  // Chaos triangles follow the right-hand convention rather than UE's left-hand one
			const FVector3f& SourcePosition = Source.Positions[Pair.SourceVertex];

			FVector3f TargetWeight;
			FVector3f TargetPoint;
			switch (Pair.IntersectionType)
			{
			case FVertexFacePair::EIntersectionType::Closest:
			{
				FDistPoint3Triangle3f Dist(SourcePosition, Triangle);
				Dist.ComputeResult();
				TargetWeight = Dist.TriangleBaryCoords;
				TargetPoint = Dist.ClosestTrianglePoint;
				break;
			}
			case FVertexFacePair::EIntersectionType::Ray:  // Fallthrough
			case FVertexFacePair::EIntersectionType::RayFlipped:
			{
				const bool bFlipRay = Pair.IntersectionType == FVertexFacePair::EIntersectionType::RayFlipped;
				const FRay3f Ray(SourcePosition, bFlipRay ? -Source.Normals[Pair.SourceVertex] : Source.Normals[Pair.SourceVertex]);
				FIntrRay3Triangle3f Intr(Ray, Triangle);
				Intr.Find();
				if (Intr.IntersectionType != EIntersectionType::Point)
				{
					continue;  // The double precision tree hit doesn't reproduce in float on a grazing edge, drop the pair
				}
				TargetWeight = FVector3f(Intr.TriangleBaryCoords);
				TargetPoint = Triangle.BarycentricPoint(TargetWeight);
				break;
			}
			default:
				checkNoEntry();
				continue;
			}

			// Order the face so that the source vertex is always on its normal side, as the repulsion constraints require
			if (FVector3f::DotProduct(SourcePosition - TargetPoint, ChaosNormal) < 0.f)
			{
				Swap(Element[0], Element[1]);
				Swap(TargetWeight[0], TargetWeight[1]);
			}
			OutSourceVertices.Add(Pair.SourceVertex);
			OutTargetVertices.Add(Element);
			OutTargetWeights.Add(TargetWeight);
		}
	}

	void FSpringConstructionTools::CalculateRestLengthsFromPositions(
		TConstArrayView<FVector3f> SourcePositions,
		TConstArrayView<FVector3f> TargetPositions,
		TConstArrayView<int32> SourceVertices,
		TConstArrayView<FIntVector3> TargetVertices,
		TConstArrayView<FVector3f> TargetWeights,
		float RestLengthScale,
		TArray<float>& OutRestLengths)
	{
		const int32 NumConstraints = SourceVertices.Num();
		check(TargetVertices.Num() == NumConstraints);
		check(TargetWeights.Num() == NumConstraints);
		OutRestLengths.SetNumUninitialized(NumConstraints);

		for (int32 ConstraintIdx = 0; ConstraintIdx < NumConstraints; ++ConstraintIdx)
		{
			const FVector3f& SourcePosition = SourcePositions[SourceVertices[ConstraintIdx]];
			const FVector3f TargetPosition = TargetPositions[TargetVertices[ConstraintIdx][0]] * TargetWeights[ConstraintIdx][0] +
				TargetPositions[TargetVertices[ConstraintIdx][1]] * TargetWeights[ConstraintIdx][1] + TargetPositions[TargetVertices[ConstraintIdx][2]] * TargetWeights[ConstraintIdx][2];
			OutRestLengths[ConstraintIdx] = FVector3f::Dist(SourcePosition, TargetPosition) * RestLengthScale;
		}
	}

	void FSpringConstructionTools::CalculateRestLengthsFromThickness(
		const ::Chaos::Softs::FPBDFlatWeightMapView& SourceThickness,
		const ::Chaos::Softs::FPBDFlatWeightMapView& TargetThickness,
		TConstArrayView<int32> SourceVertices,
		TConstArrayView<FIntVector3> TargetVertices,
		TConstArrayView<FVector3f> TargetWeights,
		TArray<float>& OutRestLengths)
	{
		const int32 NumConstraints = SourceVertices.Num();
		check(TargetVertices.Num() == NumConstraints);
		check(TargetWeights.Num() == NumConstraints);
		if (!SourceThickness.HasWeightMap() && !TargetThickness.HasWeightMap())
		{
			// Constant thickness on both sides, keeps the exact 2 * Low of a single mesh without a map
			OutRestLengths.Init(SourceThickness.GetLow() + TargetThickness.GetLow(), NumConstraints);
			return;
		}
		OutRestLengths.SetNumUninitialized(NumConstraints);

		for (int32 ConstraintIdx = 0; ConstraintIdx < NumConstraints; ++ConstraintIdx)
		{
			const float SourceValue = SourceThickness.GetValue(SourceVertices[ConstraintIdx]);
			const float TargetValue = TargetThickness.GetValue(TargetVertices[ConstraintIdx][0]) * TargetWeights[ConstraintIdx][0] +
				TargetThickness.GetValue(TargetVertices[ConstraintIdx][1]) * TargetWeights[ConstraintIdx][1] + TargetThickness.GetValue(TargetVertices[ConstraintIdx][2]) * TargetWeights[ConstraintIdx][2];
			OutRestLengths[ConstraintIdx] = SourceValue + TargetValue;
		}
	}

#if WITH_EDITOR
	void FSpringConstructionTools::DebugDrawVertexToFacesWithinRadius(
		::Chaos::IDebugDrawInterface& DebugDrawInterface,
		const TSet<int32>& SourceVertices,
		const FMesh& Source,
		float Radius)
	{
		for (const int32 SourceVertex : SourceVertices)
		{
			if (Source.Positions.IsValidIndex(SourceVertex))
			{
				DebugDrawInterface.DrawSphere(FVector(Source.Positions[SourceVertex]), Radius);
			}
		}
	}

	void FSpringConstructionTools::DebugDrawVertexToRayHitFace(
		::Chaos::IDebugDrawInterface& DebugDrawInterface,
		const TSet<int32>& SourceVertices,
		const FMesh& Source,
		bool bFlipRayNormal,
		float MaxRayLength)
	{
		for (const int32 SourceVertex : SourceVertices)
		{
			if (Source.Positions.IsValidIndex(SourceVertex) && Source.Normals.IsValidIndex(SourceVertex))
			{
				const FVector Position(Source.Positions[SourceVertex]);
				const FVector RayDirection(bFlipRayNormal ? -Source.Normals[SourceVertex] : Source.Normals[SourceVertex]);
				DebugDrawInterface.DrawLine(Position, Position + RayDirection * MaxRayLength);
			}
		}
	}
#endif // WITH_EDITOR
}
