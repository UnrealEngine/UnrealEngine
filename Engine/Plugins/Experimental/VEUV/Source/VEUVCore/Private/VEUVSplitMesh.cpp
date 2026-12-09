// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VEUVSplitMesh.h"
#include "VEUVGeometry.h"
#include "VEUVCharting.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/Find.h"
#include "Async/ParallelFor.h"
#include "CompGeom/ExactPredicates.h"
#include "MathUtil.h"

struct FRegionRemap
{
	TArray<int32> VertexRemap;
};

struct FRemapContext
{
	void Initialize(int32 ChartCount, int32 VertexCount)
	{
		Remaps.SetNum(ChartCount);
		
		for (FRegionRemap& Remap : Remaps)
		{
			Remap.VertexRemap.Init(INDEX_NONE, VertexCount);
		}
	}
	
	FRegionRemap& Get(int32 Index)
	{
		return Remaps[Index];
	}
	
private:
	TArray<FRegionRemap> Remaps;
};

enum class EFaceClassification
{
	/** Face belongs to a single boundary */
	Singular,
	
	/** Face requires splitting */
	Split
};

struct FFaceClassification
{
	EFaceClassification Result;
	int32 Value;
};

static void SplitFacesInternal(
	VEUV::FVoxelGrid& Grid,
	const VEUV::FEigenMesh& InMesh,
	VEUV::FEigenMesh& OutMesh,
	TArray<int32>* OutVertexVoxelIndices,
	TArray<VEUV::FVertexSource>* OutVertexSources)
{
	FRemapContext RemapContext;
	
	// Initialize remap for reuse and welding
	RemapContext.Initialize(Grid.Voxels.Num(), InMesh.Vertices.Num());
	
	// Helper, get the remap for a voxel index
	auto GetRemap = [&](int32 VoxelIndex) -> FRegionRemap&
	{
		return RemapContext.Get(VoxelIndex);
	};

	// Helper, pulls a vertex and its relevant attributes
	auto PullVertex = [&](FRegionRemap& Remap, int32 SourceIndex, int32 VoxelIndex) -> int32
	{
		// If remapped, just reuse
		if (Remap.VertexRemap[SourceIndex] != INDEX_NONE)
		{
			return Remap.VertexRemap[SourceIndex];
		}

		// Set remap
		int32 Index = OutMesh.Vertices.Num();
		Remap.VertexRemap[SourceIndex] = Index;
			
		// Append attributes
		OutMesh.Vertices.Add(InMesh.Vertices[SourceIndex]);
			
		// Append voxel association
		if (OutVertexVoxelIndices)
		{
			OutVertexVoxelIndices->Add(VoxelIndex);
		}
		
		// Append identity vertex source
		if (OutVertexSources)
		{
			VEUV::FVertexSource Src;
			Src.Vertices[0] = SourceIndex;
			Src.Weights[0] = 1.0f;
			OutVertexSources->Add(Src);
		}
		
		return Index;
	};
	
	TArray<FFaceClassification> Classifications;
	Classifications.SetNumUninitialized(InMesh.Faces.Num());
	
	// Classify in parallel
	ParallelFor(InMesh.Faces.Num(), [&](int32 FaceIndex)
	{
		FFaceClassification& Class = Classifications[FaceIndex];
			
		const Eigen::Vector3i& Face = InMesh.Faces[FaceIndex];
		const Eigen::Vector3f& P0 = InMesh.Vertices[Face.x()];
		const Eigen::Vector3f& P1 = InMesh.Vertices[Face.y()];
		const Eigen::Vector3f& P2 = InMesh.Vertices[Face.z()];
			
		// Find all overlapping voxels
		TArray<int32, TInlineAllocator<32>> OverlappingVoxels;
		Grid.FindOverlappingVoxels(P0, P1, P2, OverlappingVoxels);

		// Guard against degenerate case of triangle that somehow overlapped no voxels
		if (OverlappingVoxels.IsEmpty())
		{
			Class.Result = EFaceClassification::Split;
			Class.Value  = INDEX_NONE;
			return;
		}

		// If a single one, just append it
		if (OverlappingVoxels.Num() == 1)
		{
			Class.Result = EFaceClassification::Singular;
			Class.Value  = OverlappingVoxels[0];
			return;
		}

		// Otherwise, split it
		Class.Result = EFaceClassification::Split;
		Class.Value  = INDEX_NONE;
	});
	
	TArray<int32, TInlineAllocator<32>> OverlappingVoxels;
	TArray<Eigen::Vector3f> ClippedVertices;

	// Visit all faces
	for (int32 FaceIndex = 0; FaceIndex < InMesh.Faces.Num(); FaceIndex++)
	{
		FFaceClassification& Class = Classifications[FaceIndex];
		
		const Eigen::Vector3i& Face = InMesh.Faces[FaceIndex];
		const Eigen::Vector3f& P0 = InMesh.Vertices[Face.x()];
		const Eigen::Vector3f& P1 = InMesh.Vertices[Face.y()];
		const Eigen::Vector3f& P2 = InMesh.Vertices[Face.z()];
		
		// If singular, just accept as is
		if (Class.Result == EFaceClassification::Singular)
		{
			FRegionRemap& Remap = GetRemap(Class.Value);
			
			// Create association
			VEUV::FVoxelData& Voxel = Grid.Voxels[Class.Value];
			Voxel.Faces.Add(OutMesh.Faces.Num());

			// Pull in relevant attributes by its face
			OutMesh.Faces.Add(Eigen::Vector3i(
				PullVertex(Remap, Face.x(), Class.Value),
				PullVertex(Remap, Face.y(), Class.Value),
				PullVertex(Remap, Face.z(), Class.Value)
			));
			
			continue;
		}

		// Find all overlapping voxels (again)
		OverlappingVoxels.Reset();
		Grid.FindOverlappingVoxels(P0, P1, P2, OverlappingVoxels);

		for (int32 VoxelIndex : OverlappingVoxels)
		{
			VEUV::FVoxelData& Voxel = Grid.Voxels[VoxelIndex];
			ClippedVertices.Empty();
			
			FRegionRemap& Remap = GetRemap(VoxelIndex);
			
			// Clip the triangle to the voxel bounds
			VEUV::Geometry::ClipTriangleToVoxel(
				P0, P1, P2,
				Voxel.LogicalMin, Voxel.LogicalMax,
				ClippedVertices
			);

			if (ClippedVertices.Num() < 3)
			{
				continue;
			}

			TArray<int32, TInlineAllocator<16>> ClippedIndices;
			ClippedIndices.SetNumUninitialized(ClippedVertices.Num());

			// Vertex welding
			for (int32 PointIdx = 0; PointIdx < ClippedVertices.Num(); PointIdx++)
			{
				const Eigen::Vector3f& Point = ClippedVertices[PointIdx];
				
				// Evaluate barycentric of the clipped point
				Eigen::Vector3f Bary = VEUV::Geometry::GetBarycentrics(Point, P0, P1, P2);

				// Check if the vertex is at identity
				int32 WeldedIndex = INDEX_NONE;
				for (int32 BaryIndex = 0; BaryIndex < 3; BaryIndex++)
				{
					if (Bary[BaryIndex] <= 1.0f - 1e-4f)
					{
						continue;
					}
					
					int32 SourceIdx = Face[BaryIndex];
					
					// If there's already a remap, reuse it
					if (Remap.VertexRemap[SourceIdx] != INDEX_NONE)
					{
						WeldedIndex = Remap.VertexRemap[SourceIdx];
					}
					else
					{
						// New vertex, add it
						WeldedIndex = OutMesh.Vertices.Num();
						Remap.VertexRemap[SourceIdx] = WeldedIndex;
						OutMesh.Vertices.Add(InMesh.Vertices[SourceIdx]);

						// Associate indices
						if (OutVertexVoxelIndices)
						{
							OutVertexVoxelIndices->Add(VoxelIndex);
						}

						// Add identity source
						if (OutVertexSources)
						{
							VEUV::FVertexSource Source;
							Source.Vertices[0] = SourceIdx;
							Source.Weights[0] = 1.0f;
							OutVertexSources->Add(Source);
						}
					}
					
					break;
				}

				// If the point was welded, just keep the index
				if (WeldedIndex != INDEX_NONE)
				{
					ClippedIndices[PointIdx] = WeldedIndex;
				}
				else
				{
					// Add vertex
					int32 NewIndex = OutMesh.Vertices.Num();
					ClippedIndices[PointIdx] = NewIndex;
					OutMesh.Vertices.Add(Point);

					// Associate indices
					if (OutVertexVoxelIndices)
					{
						OutVertexVoxelIndices->Add(VoxelIndex);
					}

					// Add weighted source
					if (OutVertexSources)
					{
						VEUV::FVertexSource& Source = OutVertexSources->AddDefaulted_GetRef();
						Source.Vertices[0] = Face.x();
						Source.Vertices[1] = Face.y();
						Source.Vertices[2] = Face.z();
						Source.Weights[0] = Bary.x();
						Source.Weights[1] = Bary.y();
						Source.Weights[2] = Bary.z();
					}
				}
			}

			// Triangulate on indices
			for (int32 i = 1; i < ClippedIndices.Num() - 1; i++)
			{
				int32 I0 = ClippedIndices[0];
				int32 I1 = ClippedIndices[i];
				int32 I2 = ClippedIndices[i + 1];

				// Skip exactly-degenerate triangles, e.g. from snapping in ClipTriangleToVoxel
				if (I0 == I1 || I1 == I2 || I0 == I2)
				{
					continue;
				}

				// Register faces with voxel
				Voxel.Faces.Add(OutMesh.Faces.Num());
				
				OutMesh.Faces.Add(Eigen::Vector3i(I0, I1, I2));
			}
		}
	}
}

void VEUV::FSplitMesh::SplitByVoxels(
	FVoxelGrid& Grid,
	const FEigenMesh& InMesh,
	FEigenMesh& OutMesh,
	TArray<int32>& OutVertexVoxelIndices,
	TArray<FVertexSource>& OutVertexSources)
{
	SplitFacesInternal(
		Grid,
		InMesh, OutMesh,
		&OutVertexVoxelIndices, &OutVertexSources
	);
}

namespace VEUV::SplitMeshLocals
{
	// A triangle is a sliver when its height is below this fraction of its longest edge
	constexpr double SliverAspect = 1e-6;

	// Rounding-level distance, as a multiple of float epsilon times the largest coordinate
	constexpr float RoundingEpsilons = 8.0f;

	enum class EPointKind : uint8
	{
		Corner,
		Edge,
		Interior,
		Centroid
	};

	// A voxel-grid plane, Position[Axis] == Value
	struct FGridPlane
	{
		bool operator==(const FGridPlane& Other) const
		{
			return Axis == Other.Axis && Value == Other.Value;
		}

		int32 Axis = INDEX_NONE;
		float Value = 0.0f;
	};

	// Polygon vertex on an input face, kept symbolic so side tests against grid planes are exact
	struct FFacePoint
	{
		bool IsSame(const FFacePoint& Other) const
		{
			return Kind == Other.Kind && Index == Other.Index && Planes[0] == Other.Planes[0] && Planes[1] == Other.Planes[1];
		}

		EPointKind Kind = EPointKind::Corner;

		/** Corner index for a corner, edge index for an edge point. Edge K runs from corner K to corner K + 1. */
		int32 Index = INDEX_NONE;

		/** The grid plane an edge point lies on, or the two an interior point lies on, lower axis first */
		FGridPlane Planes[2];

		/** Bit K is set when the point lies on edge K */
		uint8 EdgeMask = 0;

		/** Rounded position for output; side tests don't read it */
		Eigen::Vector3f Position = Eigen::Vector3f::Zero();

		/** Barycentric coordinates on the input face */
		Eigen::Vector3f Bary = Eigen::Vector3f::Zero();
	};

	using FPolygon = TArray<FFacePoint, TInlineAllocator<16>>;

	// The voxels of one chart that a face overlaps
	struct FChartGroup
	{
		int32 Chart = INDEX_NONE;
		TArray<int32, TInlineAllocator<2>> Voxels;
	};

	using FFaceChartGroups = TArray<FChartGroup, TInlineAllocator<1>>;

	// Voxels whose boxes overlap the face
	void FindFaceVoxels(const VEUV::FVoxelGrid& Grid, const Eigen::Vector3f& A, const Eigen::Vector3f& B, const Eigen::Vector3f& C,
		TArray<int32, TInlineAllocator<32>>& OutVoxels)
	{
		const Eigen::Vector3f VoxelExtent = (Grid.LogicalMax - Grid.LogicalMin).cwiseQuotient(
			Eigen::Vector3f(static_cast<float>(Grid.VoxelCount.X), static_cast<float>(Grid.VoxelCount.Y), static_cast<float>(Grid.VoxelCount.Z)));
		const float TriBoxEpsilon = VoxelExtent.minCoeff() * 1e-5f;

		// Test one voxel past the face's bounds too, so a face reaching just across a voxel plane keeps the voxel beyond it
		const Eigen::Vector3i MaxID(Grid.VoxelCount.X - 1, Grid.VoxelCount.Y - 1, Grid.VoxelCount.Z - 1);
		const Eigen::Vector3i MinCell = ((A.cwiseMin(B).cwiseMin(C) - Grid.LogicalMin).cwiseQuotient(VoxelExtent).cast<int32>() - Eigen::Vector3i::Ones())
			.cwiseMax(Eigen::Vector3i::Zero()).cwiseMin(MaxID);
		const Eigen::Vector3i MaxCell = ((A.cwiseMax(B).cwiseMax(C) - Grid.LogicalMin).cwiseQuotient(VoxelExtent).cast<int32>() + Eigen::Vector3i::Ones())
			.cwiseMax(Eigen::Vector3i::Zero()).cwiseMin(MaxID);
		for (int32 Z = MinCell.z(); Z <= MaxCell.z(); ++Z)
		{
			for (int32 Y = MinCell.y(); Y <= MaxCell.y(); ++Y)
			{
				for (int32 X = MinCell.x(); X <= MaxCell.x(); ++X)
				{
					const int32 VoxelIndex = Z * Grid.VoxelCount.Y * Grid.VoxelCount.X + Y * Grid.VoxelCount.X + X;
					const VEUV::FVoxelData& Voxel = Grid.Voxels[VoxelIndex];
					if (VEUV::Geometry::TriBoxTest(Voxel.LogicalMin, Voxel.LogicalMax, A, B, C, TriBoxEpsilon))
					{
						OutVoxels.Add(VoxelIndex);
					}
				}
			}
		}
	}

	/** @return The coordinate of grid plane PlaneIndex on Axis, from 0 to the voxel count, as stored in the voxel bounds */
	float GetGridPlane(const VEUV::FVoxelGrid& Grid, int32 Axis, int32 PlaneIndex)
	{
		const int32 NumVoxels = Grid.VoxelCount[Axis];
		FIntVector VoxelID = FIntVector::ZeroValue;
		VoxelID[Axis] = FMath::Min(PlaneIndex, NumVoxels - 1);
		const VEUV::FVoxelData& Voxel = Grid.Voxels[VoxelID.Z * Grid.VoxelCount.Y * Grid.VoxelCount.X + VoxelID.Y * Grid.VoxelCount.X + VoxelID.X];
		return PlaneIndex < NumVoxels ? Voxel.LogicalMin[Axis] : Voxel.LogicalMax[Axis];
	}

	/** @return The exact coordinate of the voxel-grid plane on Axis nearest Value, as stored in the voxel bounds */
	float GetNearestGridPlane(const VEUV::FVoxelGrid& Grid, int32 Axis, float Value)
	{
		const int32 NumVoxels = Grid.VoxelCount[Axis];
		const float VoxelExtent = (Grid.LogicalMax[Axis] - Grid.LogicalMin[Axis]) / static_cast<float>(NumVoxels);
		return GetGridPlane(Grid, Axis, FMath::Clamp(FMath::RoundToInt((Value - Grid.LogicalMin[Axis]) / VoxelExtent), 0, NumVoxels));
	}

	bool LiesInPlane(const Eigen::Vector3f (&Corners)[3], const FGridPlane& Plane)
	{
		return Corners[0][Plane.Axis] == Plane.Value && Corners[1][Plane.Axis] == Plane.Value && Corners[2][Plane.Axis] == Plane.Value;
	}

	int32 GetOrientation2D(const Eigen::Vector2d& A, const Eigen::Vector2d& B, const Eigen::Vector2d& C)
	{
		return FMathd::SignAsInt(UE::Geometry::ExactPredicates::Orient2D(A.data(), B.data(), C.data()));
	}

	/** @return The sign of the face normal along Axis */
	int32 GetFaceNormalSign(const Eigen::Vector3f (&Corners)[3], int32 Axis)
	{
		const int32 AxisU = (Axis + 1) % 3;
		const int32 AxisV = (Axis + 2) % 3;
		return GetOrientation2D(Eigen::Vector2d(Corners[0][AxisU], Corners[0][AxisV]), Eigen::Vector2d(Corners[1][AxisU], Corners[1][AxisV]),
			Eigen::Vector2d(Corners[2][AxisU], Corners[2][AxisV]));
	}

	/** @return -1, 0 or 1 as Point lies below, on or above Plane along its axis, decided exactly from the input corners */
	int32 GetPlaneSide(const Eigen::Vector3f (&Corners)[3], const FFacePoint& Point, const FGridPlane& Plane)
	{
		const int32 Axis = Plane.Axis;
		if (Point.Kind == EPointKind::Corner)
		{
			return FMathd::SignAsInt(static_cast<double>(Corners[Point.Index][Axis]) - Plane.Value);
		}

		for (const FGridPlane& OwnPlane : Point.Planes)
		{
			if (OwnPlane.Axis == Axis)
			{
				return FMathd::SignAsInt(static_cast<double>(OwnPlane.Value) - Plane.Value);
			}
		}

		if (Point.Kind == EPointKind::Edge)
		{
			// Take the side of the edge's corners unless they straddle the plane
			const Eigen::Vector3f& A = Corners[Point.Index];
			const Eigen::Vector3f& B = Corners[(Point.Index + 1) % 3];
			const int32 StartSide = FMathd::SignAsInt(static_cast<double>(A[Axis]) - Plane.Value);
			const int32 EndSide = FMathd::SignAsInt(static_cast<double>(B[Axis]) - Plane.Value);
			if (StartSide == EndSide || StartSide == 0 || EndSide == 0)
			{
				return StartSide != 0 ? StartSide : EndSide;
			}

			// Orient2D of (A, B, (OwnPlane, Plane)) in the two planes' axes says which side of Plane the cut lies on
			const int32 OwnAxis = Point.Planes[0].Axis;
			return -GetOrientation2D(Eigen::Vector2d(A[OwnAxis], A[Axis]), Eigen::Vector2d(B[OwnAxis], B[Axis]), Eigen::Vector2d(Point.Planes[0].Value, Plane.Value))
				* FMathd::SignAsInt(static_cast<double>(B[OwnAxis]) - A[OwnAxis]);
		}

		// Take the corners' side when they all lie strictly on one side of the plane
		const int32 CornerSide = FMathd::SignAsInt(static_cast<double>(Corners[0][Axis]) - Plane.Value);
		if (CornerSide != 0
			&& FMathd::SignAsInt(static_cast<double>(Corners[1][Axis]) - Plane.Value) == CornerSide
			&& FMathd::SignAsInt(static_cast<double>(Corners[2][Axis]) - Plane.Value) == CornerSide)
		{
			return CornerSide;
		}

		// Orient3D of the face and the grid corner of all three planes, signed by the face normal along Axis, says which side of Plane
		//  the point lies on
		Eigen::Vector3d GridCorner;
		GridCorner[Point.Planes[0].Axis] = Point.Planes[0].Value;
		GridCorner[Point.Planes[1].Axis] = Point.Planes[1].Value;
		GridCorner[Axis] = Plane.Value;
		const Eigen::Vector3d V0 = Corners[0].cast<double>();
		const Eigen::Vector3d V1 = Corners[1].cast<double>();
		const Eigen::Vector3d V2 = Corners[2].cast<double>();
		return FMathd::SignAsInt(UE::Geometry::ExactPredicates::Orient3D(V0.data(), V1.data(), V2.data(), GridCorner.data())) * GetFaceNormalSign(Corners, Axis);
	}

	/** @return The number of grid planes Point lies on exactly, at most one per axis */
	int32 GetPlanesOn(const VEUV::FVoxelGrid& Grid, const Eigen::Vector3f (&Corners)[3], const FFacePoint& Point, FGridPlane (&OutPlanes)[3])
	{
		int32 NumPlanes = 0;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const FGridPlane Candidate{ Axis, GetNearestGridPlane(Grid, Axis, Point.Position[Axis]) };
			if (LiesInPlane(Corners, Candidate))
			{
				// Skip the plane the face lies in
				continue;
			}
			if (GetPlaneSide(Corners, Point, Candidate) == 0)
			{
				OutPlanes[NumPlanes++] = Candidate;
			}
		}
		return NumPlanes;
	}

	FFacePoint MakeCorner(const Eigen::Vector3f (&Corners)[3], int32 Corner)
	{
		FFacePoint Point;
		Point.Kind = EPointKind::Corner;
		Point.Index = Corner;
		Point.EdgeMask = static_cast<uint8>((1 << Corner) | (1 << ((Corner + 2) % 3)));
		Point.Position = Corners[Corner];
		Point.Bary[Corner] = 1.0f;
		return Point;
	}

	// Where input edge Edge meets Plane
	FFacePoint MakeEdgePoint(const Eigen::Vector3f (&Corners)[3], int32 Edge, const FGridPlane& Plane)
	{
		// Use only the edge's corners and the plane, so the position is identical for every face sharing the edge
		bool bFromStart = true;
		const float T = VEUV::Geometry::GetAxisCrossing(Corners[Edge], Corners[(Edge + 1) % 3], Plane.Axis, Plane.Value, bFromStart);
		const int32 From = bFromStart ? Edge : (Edge + 1) % 3;
		const int32 To = bFromStart ? (Edge + 1) % 3 : Edge;

		FFacePoint Point;
		Point.Kind = EPointKind::Edge;
		Point.Index = Edge;
		Point.Planes[0] = Plane;
		Point.EdgeMask = static_cast<uint8>(1 << Edge);
		Point.Position = Corners[From] + (Corners[To] - Corners[From]) * T;
		Point.Position[Plane.Axis] = Plane.Value;
		Point.Bary[From] = 1.0f - T;
		Point.Bary[To] = T;
		return Point;
	}

	// Where the face meets the line of two grid planes on different axes
	FFacePoint MakeInteriorPoint(const Eigen::Vector3f (&Corners)[3], const FGridPlane& PlaneA, const FGridPlane& PlaneB)
	{
		FFacePoint Point;
		Point.Kind = EPointKind::Interior;
		Point.Planes[0] = PlaneA.Axis < PlaneB.Axis ? PlaneA : PlaneB;
		Point.Planes[1] = PlaneA.Axis < PlaneB.Axis ? PlaneB : PlaneA;

		const int32 AxisU = Point.Planes[0].Axis;
		const int32 AxisV = Point.Planes[1].Axis;
		const int32 AxisW = 3 - AxisU - AxisV;
		const Eigen::Vector3d V0 = Corners[0].cast<double>();
		const Eigen::Vector3d E1 = Corners[1].cast<double>() - V0;
		const Eigen::Vector3d E2 = Corners[2].cast<double>() - V0;
		const double U = static_cast<double>(Point.Planes[0].Value) - V0[AxisU];
		const double V = static_cast<double>(Point.Planes[1].Value) - V0[AxisV];

		// Compute barycentric coordinates in the two planes' axes, where the point's coordinates are exact
		const double Det = E1[AxisU] * E2[AxisV] - E1[AxisV] * E2[AxisU];
		const double B1 = (U * E2[AxisV] - V * E2[AxisU]) / Det;
		const double B2 = (E1[AxisU] * V - E1[AxisV] * U) / Det;
		Point.Bary = Eigen::Vector3f(static_cast<float>(1.0 - B1 - B2), static_cast<float>(B1), static_cast<float>(B2));
		Point.Position[AxisU] = Point.Planes[0].Value;
		Point.Position[AxisV] = Point.Planes[1].Value;
		Point.Position[AxisW] = static_cast<float>(V0[AxisW] + B1 * E1[AxisW] + B2 * E2[AxisW]);
		return Point;
	}

	// Redefines a point by its lowest-axis defining planes, so each location has one identity
	void Canonicalize(const VEUV::FVoxelGrid& Grid, const Eigen::Vector3f (&Corners)[3], FFacePoint& Point)
	{
		FGridPlane PlanesOn[3];
		const int32 NumPlanes = GetPlanesOn(Grid, Corners, Point, PlanesOn);
		if (Point.Kind == EPointKind::Edge)
		{
			// Skip planes the edge lies in, which don't pick out a point
			const Eigen::Vector3f& Start = Corners[Point.Index];
			const Eigen::Vector3f& End = Corners[(Point.Index + 1) % 3];
			const FGridPlane* Lowest = Algo::FindByPredicate(TArrayView<FGridPlane>(PlanesOn, NumPlanes),
				[&Start, &End](const FGridPlane& Plane) { return Start[Plane.Axis] != End[Plane.Axis]; });
			if (Lowest && !(*Lowest == Point.Planes[0]))
			{
				Point = MakeEdgePoint(Corners, Point.Index, *Lowest);
			}
			return;
		}

		if (Point.Kind == EPointKind::Interior && NumPlanes == 3)
		{
			// Take the first pair of planes whose line crosses the face, where the face normal along the third axis is nonzero
			for (int32 ThirdAxis = 2; ThirdAxis >= 0; --ThirdAxis)
			{
				if (GetFaceNormalSign(Corners, ThirdAxis) != 0)
				{
					const int32 AxisU = (ThirdAxis + 1) % 3;
					const int32 AxisV = (ThirdAxis + 2) % 3;
					const FGridPlane& PlaneU = PlanesOn[FMath::Min(AxisU, AxisV)];
					const FGridPlane& PlaneV = PlanesOn[FMath::Max(AxisU, AxisV)];
					if (!(PlaneU == Point.Planes[0] && PlaneV == Point.Planes[1]))
					{
						Point = MakeInteriorPoint(Corners, PlaneU, PlaneV);
					}
					return;
				}
			}
		}
	}

	/** @return Where side (InA, InB) crosses Plane. Its ends must lie strictly on opposite sides of Plane. */
	FFacePoint MakeCrossing(const VEUV::FVoxelGrid& Grid, const Eigen::Vector3f (&Corners)[3], const FFacePoint& InA, const FFacePoint& InB, const FGridPlane& Plane)
	{
		FFacePoint Point;
		if (const uint8 CommonEdges = InA.EdgeMask & InB.EdgeMask)
		{
			Point = MakeEdgePoint(Corners, FMath::CountTrailingZeros(static_cast<uint32>(CommonEdges)), Plane);
			Canonicalize(Grid, Corners, Point);
			return Point;
		}

		FGridPlane PlanesA[3];
		FGridPlane PlanesB[3];
		const int32 NumPlanesA = GetPlanesOn(Grid, Corners, InA, PlanesA);
		const int32 NumPlanesB = GetPlanesOn(Grid, Corners, InB, PlanesB);
		for (int32 IndexA = 0; IndexA < NumPlanesA; ++IndexA)
		{
			for (int32 IndexB = 0; IndexB < NumPlanesB; ++IndexB)
			{
				if (PlanesA[IndexA] == PlanesB[IndexB] && PlanesA[IndexA].Axis != Plane.Axis)
				{
					Point = MakeInteriorPoint(Corners, PlanesA[IndexA], Plane);
					Canonicalize(Grid, Corners, Point);
					return Point;
				}
			}
		}

		// Every side inside the face lies on an earlier clip plane, so this isn't reached
		checkSlow(false);
		return InA;
	}

	void AddUniquePoint(FPolygon& Polygon, const FFacePoint& Point)
	{
		if (Polygon.IsEmpty() || !Polygon.Last().IsSame(Point))
		{
			Polygon.Add(Point);
		}
	}

	// Clips the polygon to the voxel and drops repeated points. OutPolygon is empty if the piece has no area.
	void ClipFacePolygon(const VEUV::FVoxelGrid& Grid, const Eigen::Vector3f (&Corners)[3], const FPolygon& InPolygon, const VEUV::FVoxelData& Voxel,
		FPolygon& OutPolygon)
	{
		OutPolygon = InPolygon;
		VEUV::Geometry::ClipPolygonToBox(OutPolygon, Voxel.LogicalMin, Voxel.LogicalMax,
			[&Corners](const FFacePoint& Point, int32 Axis, float Plane)
			{
				return static_cast<float>(GetPlaneSide(Corners, Point, FGridPlane{ Axis, Plane }));
			},
			[&Grid, &Corners](const FFacePoint& Current, const FFacePoint& Next, int32 Axis, float Plane)
			{
				return MakeCrossing(Grid, Corners, Current, Next, FGridPlane{ Axis, Plane });
			},
			[](FPolygon& Working, const FFacePoint& Point) { AddUniquePoint(Working, Point); });

		if (OutPolygon.Num() > 1 && OutPolygon.Last().IsSame(OutPolygon[0]))
		{
			OutPolygon.Pop();
		}
		if (OutPolygon.Num() < 3)
		{
			OutPolygon.Reset();
			return;
		}

		// Drop pieces whose points all lie on one input edge or one grid plane
		uint8 CommonEdges = 0x7;
		for (const FFacePoint& Point : OutPolygon)
		{
			CommonEdges &= Point.EdgeMask;
		}
		bool bOnCommonPlane = false;
		FGridPlane PlanesOn[3];
		const int32 NumPlanes = GetPlanesOn(Grid, Corners, OutPolygon[0], PlanesOn);
		for (int32 PlaneIndex = 0; PlaneIndex < NumPlanes && !bOnCommonPlane; ++PlaneIndex)
		{
			bOnCommonPlane = Algo::AllOf(OutPolygon, [&Corners, &PlanesOn, PlaneIndex](const FFacePoint& Point)
			{
				return GetPlaneSide(Corners, Point, PlanesOn[PlaneIndex]) == 0;
			});
		}
		if (CommonEdges != 0 || bOnCommonPlane)
		{
			OutPolygon.Reset();
		}
	}

	bool IsSliver(const Eigen::Vector3f& A, const Eigen::Vector3f& B, const Eigen::Vector3f& C)
	{
		const Eigen::Vector3d AB = (B - A).cast<double>();
		const Eigen::Vector3d AC = (C - A).cast<double>();
		const Eigen::Vector3d BC = (C - B).cast<double>();
		const double MaxEdgeSq = FMath::Max3(AB.squaredNorm(), AC.squaredNorm(), BC.squaredNorm());
		if (MaxEdgeSq == 0.0)
		{
			return true;
		}

		// Sliver if height (2 * area / longest edge) is below SliverAspect * longest edge, compared squared
		return AB.cross(AC).squaredNorm() < SliverAspect * SliverAspect * MaxEdgeSq * MaxEdgeSq;
	}

	// An output vertex, with the input vertices of the corner, edge or face it was made on
	struct FOutputVertexSlot
	{
		/** @return Whether this slot and Other use different copies of one input vertex, which puts them across an input attribute seam */
		bool IsAcrossSeam(const FOutputVertexSlot& Other, TConstArrayView<int32> WeldedVertex) const
		{
			return Algo::AnyOf(Sources, [&Other, WeldedVertex](int32 Source)
			{
				return Algo::AnyOf(Other.Sources, [Source, WeldedVertex](int32 OtherSource)
				{
					return OtherSource != Source && WeldedVertex[OtherSource] == WeldedVertex[Source];
				});
			});
		}

		TArray<int32, TInlineAllocator<3>> Sources;

		int32 Vertex = INDEX_NONE;
	};
}

static void SplitFacesByChartSeams(
	const VEUV::FVoxelGrid& Grid,
	const VEUV::FGlobalSolveContext& SolveContext,
	const VEUV::FNormalization& Norm,
	const VEUV::FEigenMesh& InMesh,
	VEUV::FEigenMesh& OutMesh,
	TArray<int32>& OutVertexVoxelIndices,
	TArray<VEUV::FVertexSource>& OutVertexSources)
{
	using namespace VEUV::SplitMeshLocals;

	// Move input coordinates within rounding of a voxel plane onto it, so the exact tests see them on the plane and no cut lands
	//  a rounding error from a corner
	TArray<Eigen::Vector3f> Vertices = InMesh.Vertices;
	for (Eigen::Vector3f& Vertex : Vertices)
	{
		const float SnapDistance = RoundingEpsilons * FLT_EPSILON * FMath::Max(1.0f, Vertex.cwiseAbs().maxCoeff());
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const float Plane = GetNearestGridPlane(Grid, Axis, Vertex[Axis]);
			if (FMath::Abs(Vertex[Axis] - Plane) <= SnapDistance)
			{
				Vertex[Axis] = Plane;
			}
		}
	}

	auto GetCorners = [&InMesh, &Vertices](int32 FaceIndex, Eigen::Vector3f (&OutCorners)[3])
	{
		const Eigen::Vector3i& Face = InMesh.Faces[FaceIndex];
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			OutCorners[Corner] = Vertices[Face[Corner]];
		}
	};

	TArray<FFaceChartGroups> FaceGroups;
	FaceGroups.SetNum(InMesh.Faces.Num());
	ParallelFor(InMesh.Faces.Num(), [&Grid, &InMesh, &Vertices, &FaceGroups, &SolveContext](int32 FaceIndex)
	{
		const Eigen::Vector3i& Face = InMesh.Faces[FaceIndex];
		TArray<int32, TInlineAllocator<32>> OverlappingVoxels;
		FindFaceVoxels(Grid, Vertices[Face.x()], Vertices[Face.y()], Vertices[Face.z()], OverlappingVoxels);

		// For a face lying in a grid plane, keep the voxel above it unless only the one below has a chart
		const Eigen::Vector3f Corners[3] = { Vertices[Face.x()], Vertices[Face.y()], Vertices[Face.z()] };
		const int32 VoxelStrides[3] = { 1, Grid.VoxelCount.X, Grid.VoxelCount.X * Grid.VoxelCount.Y };
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const FGridPlane Plane{ Axis, GetNearestGridPlane(Grid, Axis, Corners[0][Axis]) };
			if (!LiesInPlane(Corners, Plane))
			{
				continue;
			}
			const TArray<int32, TInlineAllocator<32>> PlaneVoxels = OverlappingVoxels;
			OverlappingVoxels.RemoveAll([&Grid, &SolveContext, &PlaneVoxels, &VoxelStrides, &Plane](int32 VoxelIndex)
			{
				const bool bAbove = Grid.Voxels[VoxelIndex].LogicalMin[Plane.Axis] == Plane.Value;
				const int32 Opposite = VoxelIndex + (bAbove ? -VoxelStrides[Plane.Axis] : VoxelStrides[Plane.Axis]);
				if (!PlaneVoxels.Contains(Opposite))
				{
					return false;
				}
				const bool bUseBelow = SolveContext.GetVoxelChart(bAbove ? VoxelIndex : Opposite) == INDEX_NONE
					&& SolveContext.GetVoxelChart(bAbove ? Opposite : VoxelIndex) != INDEX_NONE;
				return bAbove == bUseBelow;
			});
		}

		FFaceChartGroups& Groups = FaceGroups[FaceIndex];
		for (int32 VoxelIndex : OverlappingVoxels)
		{
			const int32 Chart = SolveContext.GetVoxelChart(VoxelIndex);
			FChartGroup* Group = Groups.FindByPredicate([Chart](const FChartGroup& Candidate) { return Candidate.Chart == Chart; });
			if (!Group)
			{
				Group = &Groups.AddDefaulted_GetRef();
				Group->Chart = Chart;
			}
			Group->Voxels.Add(VoxelIndex);
		}
	});

	// Match edges by position, so faces on both sides of an input attribute seam cut the edge at the same points
	TArray<int32> WeldedVertex;
	WeldedVertex.SetNumUninitialized(InMesh.Vertices.Num());
	{
		TMap<FVector3f, int32> VertexAtPosition;
		VertexAtPosition.Reserve(InMesh.Vertices.Num());
		for (int32 VertexIndex = 0; VertexIndex < InMesh.Vertices.Num(); ++VertexIndex)
		{
			// Adding zero folds -0 into +0, so equal positions hash equally
			const Eigen::Vector3f& Position = Vertices[VertexIndex];
			WeldedVertex[VertexIndex] = VertexAtPosition.FindOrAdd(FVector3f(Position.x() + 0.0f, Position.y() + 0.0f, Position.z() + 0.0f), VertexIndex);
		}
	}

	auto GetWeldedEdge = [&InMesh, &WeldedVertex](int32 FaceIndex, int32 Edge) -> FIntPoint
	{
		const Eigen::Vector3i& Face = InMesh.Faces[FaceIndex];
		const int32 A = WeldedVertex[Face[Edge]];
		const int32 B = WeldedVertex[Face[(Edge + 1) % 3]];
		return FIntPoint(FMath::Min(A, B), FMath::Max(A, B));
	};

	// Pass 1: collect the grid planes that cut each edge of a face spanning charts. Clipping per voxel cuts the edge at every grid
	//  plane strictly between its corners.
	TMap<FIntPoint, TArray<FGridPlane>> EdgeCuts;
	for (int32 FaceIndex = 0; FaceIndex < InMesh.Faces.Num(); ++FaceIndex)
	{
		if (FaceGroups[FaceIndex].Num() < 2)
		{
			continue;
		}

		Eigen::Vector3f Corners[3];
		GetCorners(FaceIndex, Corners);
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			const Eigen::Vector3f& Start = Corners[Edge];
			const Eigen::Vector3f& End = Corners[(Edge + 1) % 3];
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				for (int32 PlaneIndex = 0; PlaneIndex <= Grid.VoxelCount[Axis]; ++PlaneIndex)
				{
					const float Plane = GetGridPlane(Grid, Axis, PlaneIndex);
					if (Plane > FMath::Min(Start[Axis], End[Axis]) && Plane < FMath::Max(Start[Axis], End[Axis]))
					{
						FFacePoint Cut = MakeEdgePoint(Corners, Edge, FGridPlane{ Axis, Plane });
						Canonicalize(Grid, Corners, Cut);
						EdgeCuts.FindOrAdd(GetWeldedEdge(FaceIndex, Edge)).AddUnique(Cut.Planes[0]);
					}
				}
			}
		}
	}

	// Order each edge's cuts from its lower welded vertex, exactly
	// TODO: A voxel edge passing within rounding of an input edge leaves two planes' cuts within rounding of each other, joined by
	//  slivers. We may want to merge such cuts into one point symbolically.
	for (TPair<FIntPoint, TArray<FGridPlane>>& Pair : EdgeCuts)
	{
		const Eigen::Vector3f& Start = Vertices[Pair.Key.X];
		const Eigen::Vector3f& End = Vertices[Pair.Key.Y];
		Pair.Value.Sort([&Start, &End](const FGridPlane& PlaneA, const FGridPlane& PlaneB)
		{
			const int32 SignA = FMathd::SignAsInt(static_cast<double>(End[PlaneA.Axis]) - Start[PlaneA.Axis]);
			if (PlaneA.Axis == PlaneB.Axis)
			{
				return FMathd::SignAsInt(static_cast<double>(PlaneA.Value) - PlaneB.Value) * SignA < 0;
			}

			// Orient2D of (Start, End, (A, B)) in the two planes' axes orders the cuts along the edge
			const int32 SignB = FMathd::SignAsInt(static_cast<double>(End[PlaneB.Axis]) - Start[PlaneB.Axis]);
			const int32 Orientation = GetOrientation2D(Eigen::Vector2d(Start[PlaneA.Axis], Start[PlaneB.Axis]), Eigen::Vector2d(End[PlaneA.Axis], End[PlaneB.Axis]),
				Eigen::Vector2d(PlaneA.Value, PlaneB.Value));
			return -Orientation * SignA * SignB < 0;
		});
	}

	// Pass 2: give every face all the cuts on its edges, so it meets its neighbours without T-junctions
	FPolygon Polygon;
	FPolygon Piece;
	TMap<TPair<int32, FVector3f>, TArray<FOutputVertexSlot, TInlineAllocator<1>>> OutputVertices;

	auto EmitVertex = [&InMesh, &Grid, &SolveContext, &Norm, &WeldedVertex, &OutMesh, &OutVertexVoxelIndices, &OutVertexSources, &OutputVertices]
		(const FFacePoint& Point, int32 FaceIndex, const FChartGroup& Group) -> int32
	{
		const Eigen::Vector3i& Face = InMesh.Faces[FaceIndex];

		// Share one vertex between points at one world position in one chart, unless they lie across an input attribute seam
		FOutputVertexSlot Slot;
		if (Point.Kind == EPointKind::Corner)
		{
			Slot.Sources.Add(Face[Point.Index]);
		}
		else if (Point.Kind == EPointKind::Edge)
		{
			Slot.Sources.Add(Face[Point.Index]);
			Slot.Sources.Add(Face[(Point.Index + 1) % 3]);
		}
		else
		{
			Slot.Sources.Append({ Face.x(), Face.y(), Face.z() });
		}

		// Key on world position, since rounding there can join points that differ in normalized space
		const Eigen::Vector3f WorldPosition = Norm.ToWorld(Point.Position);
		TArray<FOutputVertexSlot, TInlineAllocator<1>>& Slots = OutputVertices.FindOrAdd(
			TPair<int32, FVector3f>(Group.Chart, FVector3f(WorldPosition.x() + 0.0f, WorldPosition.y() + 0.0f, WorldPosition.z() + 0.0f)));
		for (const FOutputVertexSlot& Existing : Slots)
		{
			if (!Existing.IsAcrossSeam(Slot, WeldedVertex))
			{
				return Existing.Vertex;
			}
		}

		const int32 VertexIndex = OutMesh.Vertices.Add(Point.Position);
		Slot.Vertex = VertexIndex;
		Slots.Add(MoveTemp(Slot));

		// Pick the voxel of the vertex's chart nearest the vertex, ideally containing it, so AssignVertexUVs interpolates that chart's cage
		int32 VoxelIndex = Grid.GetVoxelIndexAtPosition(Point.Position);
		if (SolveContext.GetVoxelChart(VoxelIndex) != Group.Chart)
		{
			float BestDistanceSq = TNumericLimits<float>::Max();
			for (int32 Candidate : Group.Voxels)
			{
				const VEUV::FVoxelData& Voxel = Grid.Voxels[Candidate];
				const Eigen::Vector3f Nearest = Point.Position.cwiseMax(Voxel.LogicalMin).cwiseMin(Voxel.LogicalMax);
				const float DistanceSq = (Nearest - Point.Position).squaredNorm();
				if (DistanceSq < BestDistanceSq)
				{
					BestDistanceSq = DistanceSq;
					VoxelIndex = Candidate;
				}
			}
		}
		OutVertexVoxelIndices.Add(VoxelIndex);

		VEUV::FVertexSource& Source = OutVertexSources.AddDefaulted_GetRef();
		if (Point.Kind == EPointKind::Corner)
		{
			Source.Vertices[0] = Face[Point.Index];
		}
		else if (Point.Kind == EPointKind::Edge)
		{
			const int32 Next = (Point.Index + 1) % 3;
			Source.Vertices[0] = Face[Point.Index];
			Source.Vertices[1] = Face[Next];
			Source.Weights[0] = Point.Bary[Point.Index];
			Source.Weights[1] = Point.Bary[Next];
		}
		else
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				Source.Vertices[Corner] = Face[Corner];
				Source.Weights[Corner] = Point.Bary[Corner];
			}
		}

		return VertexIndex;
	};

	// Triangulates a piece, fanning from the apex with the fewest slivers, or from the centroid if every apex makes slivers
	auto EmitPolygon = [&OutMesh, &EmitVertex](const FPolygon& InPolygon, int32 FaceIndex, const FChartGroup& Group)
	{
		const int32 NumPoints = InPolygon.Num();
		int32 BestApex = 0;
		int32 BestSlivers = (NumPoints == 3) ? 0 : MAX_int32;
		for (int32 Apex = 0; Apex < NumPoints && BestSlivers > 0; ++Apex)
		{
			int32 NumSlivers = 0;
			for (int32 Offset = 1; Offset < NumPoints - 1; ++Offset)
			{
				NumSlivers += IsSliver(InPolygon[Apex].Position, InPolygon[(Apex + Offset) % NumPoints].Position, InPolygon[(Apex + Offset + 1) % NumPoints].Position) ? 1 : 0;
			}
			if (NumSlivers < BestSlivers)
			{
				BestSlivers = NumSlivers;
				BestApex = Apex;
			}
		}

		FPolygon FanPoints = InPolygon;
		const bool bUseCentroid = BestSlivers > 0;
		if (bUseCentroid)
		{
			Eigen::Vector3d Sum = Eigen::Vector3d::Zero();
			Eigen::Vector3f BarySum = Eigen::Vector3f::Zero();
			for (const FFacePoint& Point : InPolygon)
			{
				Sum += Point.Position.cast<double>();
				BarySum += Point.Bary;
			}
			FFacePoint& Centroid = FanPoints.AddDefaulted_GetRef();
			Centroid.Kind = EPointKind::Centroid;
			Centroid.Position = (Sum / NumPoints).cast<float>();
			Centroid.Bary = BarySum / static_cast<float>(NumPoints);
		}

		// Emit vertices on first use
		TArray<int32, TInlineAllocator<16>> Indices;
		Indices.Init(INDEX_NONE, FanPoints.Num());
		auto GetIndex = [&FanPoints, &Indices, &EmitVertex, FaceIndex, &Group](int32 PointIndex) -> int32
		{
			if (Indices[PointIndex] == INDEX_NONE)
			{
				Indices[PointIndex] = EmitVertex(FanPoints[PointIndex], FaceIndex, Group);
			}
			return Indices[PointIndex];
		};

		auto AddTriangle = [&OutMesh, &GetIndex](int32 P0, int32 P1, int32 P2)
		{
			const int32 I0 = GetIndex(P0);
			const int32 I1 = GetIndex(P1);
			const int32 I2 = GetIndex(P2);
			if (I0 != I1 && I1 != I2 && I0 != I2)
			{
				OutMesh.Faces.Add(Eigen::Vector3i(I0, I1, I2));
			}
		};

		if (bUseCentroid)
		{
			for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
			{
				AddTriangle(NumPoints, PointIndex, (PointIndex + 1) % NumPoints);
			}
			return;
		}

		for (int32 Offset = 1; Offset < NumPoints - 1; ++Offset)
		{
			AddTriangle(BestApex, (BestApex + Offset) % NumPoints, (BestApex + Offset + 1) % NumPoints);
		}
	};

	for (int32 FaceIndex = 0; FaceIndex < InMesh.Faces.Num(); ++FaceIndex)
	{
		const FFaceChartGroups& Groups = FaceGroups[FaceIndex];
		if (Groups.IsEmpty())
		{
			continue;
		}

		Eigen::Vector3f Corners[3];
		GetCorners(FaceIndex, Corners);

		const Eigen::Vector3i& Face = InMesh.Faces[FaceIndex];
		Polygon.Reset();
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			Polygon.Add(MakeCorner(Corners, Edge));

			const FIntPoint EdgeKey = GetWeldedEdge(FaceIndex, Edge);
			const TArray<FGridPlane>* Cuts = EdgeCuts.Find(EdgeKey);
			if (!Cuts)
			{
				continue;
			}

			// Cuts run from the edge's lower welded vertex
			const bool bForward = WeldedVertex[Face[Edge]] == EdgeKey.X;
			for (int32 Offset = 0; Offset < Cuts->Num(); ++Offset)
			{
				Polygon.Add(MakeEdgePoint(Corners, Edge, (*Cuts)[bForward ? Offset : Cuts->Num() - 1 - Offset]));
			}
		}

		if (Groups.Num() == 1)
		{
			EmitPolygon(Polygon, FaceIndex, Groups[0]);
			continue;
		}

		for (const FChartGroup& Group : Groups)
		{
			for (int32 VoxelIndex : Group.Voxels)
			{
				ClipFacePolygon(Grid, Corners, Polygon, Grid.Voxels[VoxelIndex], Piece);
				if (!Piece.IsEmpty())
				{
					EmitPolygon(Piece, FaceIndex, Group);
				}
			}
		}
	}
}

void VEUV::FSplitMesh::SplitByChartSeams(
	FVoxelGrid& Grid,
	const FGlobalSolveContext& SolveContext,
	const FNormalization& Norm,
	const FEigenMesh& InMesh,
	FEigenMesh& OutMesh,
	TArray<int32>& OutVertexVoxelIndices,
	TArray<FVertexSource>& OutVertexSources)
{
	SplitFacesByChartSeams(Grid, SolveContext, Norm, InMesh, OutMesh, OutVertexVoxelIndices, OutVertexSources);
}
