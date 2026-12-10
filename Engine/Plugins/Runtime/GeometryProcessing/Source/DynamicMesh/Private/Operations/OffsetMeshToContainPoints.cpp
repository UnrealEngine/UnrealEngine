// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Operations/OffsetMeshToContainPoints.h"

#include "Async/ParallelFor.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Distance/DistPoint3Triangle3.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "IndexTypes.h"
#include "MathUtil.h"
#include "MeshAdapter.h"
#include "MeshQueries.h"
#include "Misc/AssertionMacros.h"
#include "Spatial/MeshAABBTree3.h"
#include "Spatial/SpatialInterfaces.h"
#include "Templates/Tuple.h"
#include "VectorUtil.h"

namespace UE::Geometry
{

namespace OffsetMeshToContainPointsLocals
{
	using FTriangleList = TArray<int32, TInlineAllocator<16>>;

	// The triangles of a mesh with movable copies of its vertex positions.
	// Has the mesh functions that TMeshAABBTree3 and TMeshQueries call.
	template<typename MeshType>
	struct TMovedMesh
	{
		const MeshType& Source;
		// Indexed by vertex ID
		TArray<FVector3d> Positions;

		explicit TMovedMesh(const MeshType& InSource)
			: Source(InSource)
		{
			Positions.SetNumZeroed(Source.MaxVertexID());
			for (int32 VID = 0; VID < Positions.Num(); ++VID)
			{
				if (Source.IsVertex(VID))
				{
					Positions[VID] = Source.GetVertex(VID);
				}
			}
		}

		bool IsVertex(int32 VID) const
		{
			return Source.IsVertex(VID);
		}

		bool IsTriangle(int32 TID) const
		{
			return Source.IsTriangle(TID);
		}

		int32 MaxTriangleID() const
		{
			return Source.MaxTriangleID();
		}

		int32 MaxVertexID() const
		{
			return Positions.Num();
		}

		int32 TriangleCount() const
		{
			return Source.TriangleCount();
		}

		uint64 GetChangeStamp() const
		{
			return 0;
		}

		FIndex3i GetTriangle(int32 TID) const
		{
			return Source.GetTriangle(TID);
		}

		FVector3d GetVertex(int32 VID) const
		{
			return Positions[VID];
		}

		void GetTriVertices(int32 TID, FVector3d& OutA, FVector3d& OutB, FVector3d& OutC) const
		{
			const FIndex3i Triangle = Source.GetTriangle(TID);
			OutA = Positions[Triangle.A];
			OutB = Positions[Triangle.B];
			OutC = Positions[Triangle.C];
		}

		FVector3d GetTriNormal(int32 TID) const
		{
			const FIndex3i Triangle = Source.GetTriangle(TID);
			return VectorUtil::Normal(Positions[Triangle.A], Positions[Triangle.B], Positions[Triangle.C]);
		}

		double GetTriArea(int32 TID) const
		{
			const FIndex3i Triangle = Source.GetTriangle(TID);
			return VectorUtil::Area(Positions[Triangle.A], Positions[Triangle.B], Positions[Triangle.C]);
		}
	};

	template<typename MeshType>
	void GetTriangleNormals(const TMovedMesh<MeshType>& Mesh, TArray<FVector3d>& OutNormals)
	{
		OutNormals.SetNumZeroed(Mesh.MaxTriangleID());
		ParallelFor(Mesh.MaxTriangleID(), [&Mesh, &OutNormals](int32 TID)
		{
			if (Mesh.IsTriangle(TID))
			{
				OutNormals[TID] = Mesh.GetTriNormal(TID);
			}
		});
	}

	template<typename MeshType>
	bool HasFixedVertex(const TMovedMesh<MeshType>& Mesh, TConstArrayView<bool> bFixed, int32 TID)
	{
		const FIndex3i Triangle = Mesh.GetTriangle(TID);
		return bFixed[Triangle.A] || bFixed[Triangle.B] || bFixed[Triangle.C];
	}

	// Gets the triangles that touch the closest point of Query. More than one if the closest point is on an edge or vertex of triangle TID.
	template<typename MeshType, typename ConnType>
	void GetTrianglesAtClosestPoint(const TMovedMesh<MeshType>& Mesh, const ConnType& Connectivity, const FDistPoint3Triangle3d& Query, int32 TID, FTriangleList& OutTriangles)
	{
		// Barycentric coordinates below this are on a triangle edge
		constexpr double OnEdgeTolerance = 1e-6;

		const FIndex3i Triangle = Mesh.GetTriangle(TID);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (Query.TriangleBaryCoords[Index] > 1. - OnEdgeTolerance)
			{
				Connectivity.EnumerateVertexTriangles(Triangle[Index], [&OutTriangles](int32 VertexTID)
				{
					OutTriangles.Add(VertexTID);
				});
				return;
			}
		}
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (Query.TriangleBaryCoords[Index] < OnEdgeTolerance)
			{
				// Edge opposite the vertex
				Connectivity.EnumerateEdgeTriangles(Connectivity.GetTriEdges(TID)[(Index + 1) % 3], [&OutTriangles](int32 EdgeTID)
				{
					OutTriangles.Add(EdgeTID);
				});
				return;
			}
		}
		OutTriangles.Add(TID);
	}

	// @return Whether moving the vertices from Offsets to NewOffsets turns the triangle to face away from its initial normal
	template<typename MeshType>
	bool IsFlipped(const TMovedMesh<MeshType>& Mesh, TConstArrayView<FVector3d> Offsets, TConstArrayView<FVector3d> NewOffsets, TConstArrayView<FVector3d> InitialNormals, int32 TID)
	{
		if (InitialNormals[TID].IsZero())
		{
			return false;
		}
		const FIndex3i Triangle = Mesh.GetTriangle(TID);
		FVector3d Positions[3];
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const int32 VID = Triangle[Index];
			Positions[Index] = Mesh.GetVertex(VID) + (NewOffsets[VID] - Offsets[VID]);
		}
		return VectorUtil::NormalDirection(Positions[0], Positions[1], Positions[2]).Dot(InitialNormals[TID]) <= 0.;
	}

	// Changes NewOffsets until moving the vertices from Offsets to NewOffsets flips no triangle. Offsets must flip no triangle.
	template<typename MeshType>
	void RemoveFlips(const TMovedMesh<MeshType>& Mesh, TConstArrayView<bool> bFixed, TConstArrayView<FVector3d> Offsets, TConstArrayView<FVector3d> InitialNormals,
		double MaxOffset, TArrayView<FVector3d> NewOffsets)
	{
		// Number of times to spread or shorten the moves around a flipped triangle before dropping them
		constexpr int32 MaxSmoothIterations = 8;

		TArray<bool> bFlipped;
		bFlipped.SetNumUninitialized(Mesh.MaxTriangleID());
		for (int32 Iteration = 0; ; ++Iteration)
		{
			ParallelFor(Mesh.MaxTriangleID(), [&Mesh, &Offsets, &NewOffsets, &InitialNormals, &bFlipped](int32 TID)
			{
				bFlipped[TID] = Mesh.IsTriangle(TID) && IsFlipped(Mesh, Offsets, NewOffsets, InitialNormals, TID);
			});

			bool bAnyFlipped = false;
			for (int32 TID = 0; TID < Mesh.MaxTriangleID(); ++TID)
			{
				// A change for an earlier triangle can have unflipped this one
				if (!bFlipped[TID] || !IsFlipped(Mesh, Offsets, NewOffsets, InitialNormals, TID))
				{
					continue;
				}
				bAnyFlipped = true;

				const FIndex3i Triangle = Mesh.GetTriangle(TID);
				if (Iteration >= MaxSmoothIterations)
				{
					for (int32 Index = 0; Index < 3; ++Index)
					{
						NewOffsets[Triangle[Index]] = Offsets[Triangle[Index]];
					}
					continue;
				}

				FVector3d Moves[3];
				int32 Shortest = 0;
				for (int32 Index = 0; Index < 3; ++Index)
				{
					Moves[Index] = NewOffsets[Triangle[Index]] - Offsets[Triangle[Index]];
					if (Moves[Index].SquaredLength() < Moves[Shortest].SquaredLength())
					{
						Shortest = Index;
					}
				}

				// Carry the vertex that moves least along with the other two. This keeps their points contained.
				const int32 ShortestVID = Triangle[Shortest];
				if (!bFixed[ShortestVID])
				{
					FVector3d Offset = Offsets[ShortestVID] + .5 * (Moves[(Shortest + 1) % 3] + Moves[(Shortest + 2) % 3]);
					const double OffsetLength = Offset.Length();
					if (OffsetLength > MaxOffset)
					{
						Offset *= MaxOffset / OffsetLength;
					}
					NewOffsets[ShortestVID] = Offset;
					if (!IsFlipped(Mesh, Offsets, NewOffsets, InitialNormals, TID))
					{
						continue;
					}
				}

				for (int32 Index = 0; Index < 3; ++Index)
				{
					const int32 VID = Triangle[Index];
					NewOffsets[VID] = Offsets[VID] + .5 * (NewOffsets[VID] - Offsets[VID]);
				}
			}
			if (!bAnyFlipped)
			{
				break;
			}
		}
	}
}

template<typename MeshType, typename ConnType>
void FOffsetMeshToContainPoints::FindMovedPositions(const MeshType& InMesh, const ConnType& Connectivity, int32 NumPoints, TFunctionRef<FPoint(int32 PointIndex)> GetPoint, TArray<FVector3d>& OutPositions)
{
	using namespace OffsetMeshToContainPointsLocals;

	TMovedMesh<MeshType> Mesh(InMesh);
	NumMovedVertices = 0;
	NumClampedVertices = 0;
	NumMiterLimitedVertices = 0;
	NumPointsOutside = 0;
	MaxOutsideDistance = 0.;

	// Outside distances below this are rounding error
	constexpr double MinOutsideDistance = FMathf::ZeroTolerance;
	const double MinNormalDot = FMath::Cos(FMath::DegreesToRadians(MaxNormalAngle));
	const double MinKeptPlaneSinSqr = FMath::Square(FMath::Sin(FMath::DegreesToRadians(MinAngleFromContainScaleZeroPlane)));
	const int32 MaxVID = Mesh.MaxVertexID();
	const int32 MaxTID = Mesh.MaxTriangleID();

	TArray<bool> bFixed;
	bFixed.SetNumZeroed(MaxVID);
	if (IsVertexFixedF)
	{
		for (int32 VID = 0; VID < MaxVID; ++VID)
		{
			bFixed[VID] = InMesh.IsVertex(VID) && IsVertexFixedF(VID);
		}
	}
	if (bFixBoundaryVertices)
	{
		for (int32 EID = 0; EID < Connectivity.MaxEdgeID(); ++EID)
		{
			if (Connectivity.IsEdge(EID) && Connectivity.IsBoundaryEdge(EID))
			{
				const FIndex2i EdgeVertices = Connectivity.GetEdgeV(EID);
				bFixed[EdgeVertices.A] = true;
				bFixed[EdgeVertices.B] = true;
			}
		}
	}
	TArray<double> TriangleContainScale;
	TriangleContainScale.Init(1., MaxTID);
	if (TriangleContainScaleF)
	{
		for (int32 TID = 0; TID < MaxTID; ++TID)
		{
			if (Mesh.IsTriangle(TID))
			{
				TriangleContainScale[TID] = FMath::Clamp(TriangleContainScaleF(TID), 0., 1.);
			}
		}
	}
	// Fixed vertices and vertices of triangles with contain scale 0. RemoveFlips does not carry these along with a flipped triangle.
	TArray<bool> bMovesAlone = bFixed;
	for (int32 TID = 0; TID < MaxTID; ++TID)
	{
		if (Mesh.IsTriangle(TID) && TriangleContainScale[TID] <= 0.)
		{
			const FIndex3i Triangle = Mesh.GetTriangle(TID);
			bMovesAlone[Triangle.A] = true;
			bMovesAlone[Triangle.B] = true;
			bMovesAlone[Triangle.C] = true;
		}
	}

	TArray<FVector3d> InitialNormals;
	GetTriangleNormals(Mesh, InitialNormals);
	TArray<FVector3d> TriangleNormals = InitialNormals;

	// Distance each point is outside the mesh when first measured against a triangle that faces it. Negative until then.
	TArray<double> InitialOutside;
	InitialOutside.Init(-1., NumPoints);
	// Largest distance a point is outside each triangle
	TArray<double> TriangleOutside;
	// Movement of each vertex from its initial position
	TArray<FVector3d> Offsets;
	Offsets.SetNumZeroed(MaxVID);
	TArray<FVector3d> NewOffsets;
	TArray<bool> bMiterLimited;
	bMiterLimited.SetNumZeroed(MaxVID);
	// Largest distance a point is outside one of each vertex's triangles, over all passes
	TArray<double> VertexOutside;
	VertexOutside.SetNumZeroed(MaxVID);

	// Distance each point is outside its target in the latest measurement. Only filled if bMeasureResult.
	TArray<double> PointOutside;

	for (int32 Pass = 0; Pass < NumPasses + (int32)bMeasureResult; ++Pass)
	{
		// After the last pass, only measure the points
		const bool bMeasureOnly = Pass >= NumPasses;
		if (Pass > 0)
		{
			GetTriangleNormals(Mesh, TriangleNormals);
		}
		if (bMeasureResult)
		{
			PointOutside.Init(0., NumPoints);
		}
		const TMeshAABBTree3<TMovedMesh<MeshType>> Spatial(&Mesh, true);

		// Triangle ID and distance outside it for the points each task finds outside the mesh
		TArray<TArray<TPair<int32, double>>> TaskTriangleOutside;
		ParallelForWithTaskContext(TaskTriangleOutside, NumPoints,
			[this, &Mesh, &Connectivity, &GetPoint, &Spatial, &TriangleNormals, &bFixed, &InitialOutside, &TriangleContainScale, &PointOutside, MinNormalDot, Pass](TArray<TPair<int32, double>>& TaskOutside, int32 PointIndex)
		{
			const FPoint Point = GetPoint(PointIndex);
			if (Point.ContainFraction <= 0.)
			{
				return;
			}
			const bool bHasNormal = !Point.Normal.IsZero();
			const auto FacesPoint = [&TriangleNormals, &Point, bHasNormal, MinNormalDot](int32 TID)
			{
				return !TriangleNormals[TID].IsZero() && (!bHasNormal || TriangleNormals[TID].Dot(Point.Normal) >= MinNormalDot);
			};
			IMeshSpatial::FQueryOptions QueryOptions(MaxPointDistance);
			QueryOptions.TriangleFilterF = FacesPoint;
			double DistanceSqr = 0.;
			const int32 NearestTID = Spatial.FindNearestTriangle(Point.Position, DistanceSqr, QueryOptions);
			if (NearestTID == IndexConstants::InvalidID)
			{
				return;
			}
			const FDistPoint3Triangle3d Query = TMeshQueries<TMovedMesh<MeshType>>::TriangleDistance(Mesh, NearestTID, Point.Position);
			const FVector3d FromMesh = Point.Position - Query.ClosestTrianglePoint;

			// The point is equally near all these triangles. Measure it against each one.
			FTriangleList Triangles;
			GetTrianglesAtClosestPoint(Mesh, Connectivity, Query, NearestTID, Triangles);
			TArray<double, TInlineAllocator<16>> Distances;
			double MaxDistance = -TNumericLimits<double>::Max();
			for (int32 TID : Triangles)
			{
				const bool bFacesPoint = FacesPoint(TID) && TriangleContainScale[TID] > 0.;
				const double Distance = bFacesPoint ? FromMesh.Dot(TriangleNormals[TID]) + Point.Margin : -TNumericLimits<double>::Max();
				Distances.Add(Distance);
				MaxDistance = FMath::Max(MaxDistance, Distance);
			}
			if (MaxDistance == -TNumericLimits<double>::Max())
			{
				return;
			}
			if (InitialOutside[PointIndex] < 0.)
			{
				InitialOutside[PointIndex] = FMath::Max(0., MaxDistance);
			}

			for (int32 Index = 0; Index < Triangles.Num(); ++Index)
			{
				const int32 TID = Triangles[Index];
				// Leave the point outside each triangle by the part of its initial distance that the triangle's fraction does not remove
				const double Distance = Distances[Index] - InitialOutside[PointIndex] * (1. - FMath::Min(Point.ContainFraction, 1.) * TriangleContainScale[TID]);
				if (bMeasureResult)
				{
					PointOutside[PointIndex] = FMath::Max(PointOutside[PointIndex], Distance);
				}
				// A triangle with a fixed vertex can't contain the points near that vertex. Only move its other vertices once.
				if (Distance > MinOutsideDistance && (Pass == 0 || !HasFixedVertex(Mesh, bFixed, TID)))
				{
					TaskOutside.Emplace(TID, Distance);
				}
			}
		});

		TriangleOutside.Init(0., MaxTID);
		bool bAnyOutside = false;
		for (const TArray<TPair<int32, double>>& TaskOutside : TaskTriangleOutside)
		{
			for (const TPair<int32, double>& Outside : TaskOutside)
			{
				TriangleOutside[Outside.Key] = FMath::Max(TriangleOutside[Outside.Key], Outside.Value);
			}
			bAnyOutside |= !TaskOutside.IsEmpty();
		}
		if (!bAnyOutside || bMeasureOnly)
		{
			break;
		}

		NewOffsets = Offsets;
		const bool bHasContainScale = (bool)TriangleContainScaleF;
		ParallelFor(MaxVID, [this, &Mesh, &Connectivity, &TriangleOutside, &TriangleNormals, &TriangleContainScale, &bFixed, &Offsets, &NewOffsets, &bMiterLimited, &VertexOutside, bHasContainScale, MinKeptPlaneSinSqr](int32 VID)
		{
			if (bFixed[VID] || !Mesh.IsVertex(VID))
			{
				return;
			}
			FTriangleList VertexTriangles;
			Connectivity.EnumerateVertexTriangles(VID, [&VertexTriangles](int32 TID)
			{
				VertexTriangles.Add(TID);
			});
			for (int32 TID : VertexTriangles)
			{
				VertexOutside[VID] = FMath::Max(VertexOutside[VID], TriangleOutside[TID]);
			}

			// Move the vertex past the furthest point outside each of its triangles, along that triangle's normal.
			// Cyclic projection finds a move that does this for all the triangles at once.
			constexpr int32 MaxSweeps = 16;
			FVector3d Move = FVector3d::Zero();
			// Keep the vertex in the mean plane of its triangles with contain scale 0
			FVector3d KeptPlaneNormal = FVector3d::Zero();
			if (bHasContainScale)
			{
				for (int32 TID : VertexTriangles)
				{
					if (TriangleContainScale[TID] <= 0.)
					{
						KeptPlaneNormal += Mesh.GetTriArea(TID) * TriangleNormals[TID];
					}
				}
				const double Length = KeptPlaneNormal.Length();
				KeptPlaneNormal = Length > 0. ? KeptPlaneNormal / Length : FVector3d::Zero();
			}
			const bool bHasKeptPlane = !KeptPlaneNormal.IsZero();
			for (int32 Sweep = 0; Sweep < MaxSweeps; ++Sweep)
			{
				bool bMoved = false;
				for (int32 TID : VertexTriangles)
				{
					if (TriangleOutside[TID] <= 0.)
					{
						continue;
					}
					const double Remaining = TriangleOutside[TID] - TriangleNormals[TID].Dot(Move);
					if (Remaining > MinOutsideDistance)
					{
						const FVector3d Direction = TriangleNormals[TID] - TriangleNormals[TID].Dot(KeptPlaneNormal) * KeptPlaneNormal;
						// Moving this triangle by a distance along Direction moves it by that distance times DirectionDot along its normal
						const double DirectionDot = Direction.SquaredLength();
						// DirectionDot is the squared sine of the angle from the kept plane to the triangle
						if (DirectionDot <= UE_DOUBLE_SMALL_NUMBER || (bHasKeptPlane && DirectionDot < MinKeptPlaneSinSqr))
						{
							continue;
						}
						Move += (Remaining / DirectionDot) * Direction;
						bMoved = true;
					}
				}
				if (!bMoved)
				{
					break;
				}
				// Remove the part of the move that points outward from a triangle with contain scale 0. Needed when these triangles are not in one plane.
				for (int32 KeepSweep = 0; bHasContainScale && KeepSweep < MaxSweeps; ++KeepSweep)
				{
					bool bStopped = false;
					for (int32 TID : VertexTriangles)
					{
						const double Outward = TriangleNormals[TID].Dot(Move);
						if (TriangleContainScale[TID] <= 0. && Outward > MinOutsideDistance)
						{
							Move -= Outward * TriangleNormals[TID];
							bStopped = true;
						}
					}
					if (!bStopped)
					{
						break;
					}
				}
			}

			FVector3d Offset = Offsets[VID] + Move;
			const double OffsetLength = Offset.Length();
			const double MiterMaxOffset = MiterLimit * VertexOutside[VID];
			// Don't shorten the offset from earlier passes
			const double OffsetLimit = FMath::Max(FMath::Min(MaxOffset, MiterMaxOffset), Offsets[VID].Length());
			if (OffsetLength > OffsetLimit)
			{
				Offset *= OffsetLimit / OffsetLength;
				bMiterLimited[VID] |= MiterMaxOffset < MaxOffset;
			}
			NewOffsets[VID] = Offset;
		});

		RemoveFlips(Mesh, bMovesAlone, Offsets, InitialNormals, MaxOffset, NewOffsets);

		for (int32 VID = 0; VID < MaxVID; ++VID)
		{
			if (NewOffsets[VID] != Offsets[VID])
			{
				Mesh.Positions[VID] += NewOffsets[VID] - Offsets[VID];
			}
		}
		Swap(Offsets, NewOffsets);
	}

	for (int32 VID = 0; VID < MaxVID; ++VID)
	{
		NumMovedVertices += !Offsets[VID].IsZero();
		NumClampedVertices += !Offsets[VID].IsZero() && Offsets[VID].Length() >= MaxOffset * (1. - FMathd::ZeroTolerance);
		NumMiterLimitedVertices += bMiterLimited[VID];
	}
	for (double Outside : PointOutside)
	{
		if (Outside > MinOutsideDistance)
		{
			++NumPointsOutside;
			MaxOutsideDistance = FMath::Max(MaxOutsideDistance, Outside);
		}
	}
	OutPositions = MoveTemp(Mesh.Positions);
}

void FOffsetMeshToContainPoints::Apply(FDynamicMesh3& Mesh, int32 NumPoints, TFunctionRef<FPoint(int32 PointIndex)> GetPoint)
{
	TArray<FVector3d> Positions;
	FindMovedPositions(Mesh, Mesh, NumPoints, GetPoint, Positions);
	for (int32 VID : Mesh.VertexIndicesItr())
	{
		if (Positions[VID] != Mesh.GetVertex(VID))
		{
			Mesh.SetVertex(VID, Positions[VID]);
		}
	}
}

void FOffsetMeshToContainPoints::Apply(const FTriangleMeshAdapterd& Mesh, TArray<FVector3d>& OutPositions, int32 NumPoints, TFunctionRef<FPoint(int32 PointIndex)> GetPoint)
{
	const TTriangleMeshAdapterEdgeConnectivity<FTriangleMeshAdapterd> Connectivity(&Mesh);
	FindMovedPositions(Mesh, Connectivity, NumPoints, GetPoint, OutPositions);
}

} // namespace UE::Geometry
