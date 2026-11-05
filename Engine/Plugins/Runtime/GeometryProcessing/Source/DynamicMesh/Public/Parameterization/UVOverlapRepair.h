// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "HAL/Platform.h"
#include "Math/UnrealMathUtility.h"
#include "VectorTypes.h"

#define UE_API DYNAMICMESH_API

namespace UE::Geometry
{
class FDynamicMesh3;
class FPatchBasedMeshUVGenerator;

/**
 * Calls CellFunc(X, Y) for each cell of a Width x Height unit grid whose center lies in the triangle.
 * Uses a fill rule to avoid double-counting cell centers if they land on shared triangle edges or vertices.
 */
template<typename CellFuncType>
void RasterizeTriangleCellCenters(const FVector2d& A, const FVector2d& B, const FVector2d& C, int32 Width, int32 Height, CellFuncType&& CellFunc)
{
	FVector2d Corners[3] = { A, B, C };
	const double Area = FVector2d::CrossProduct(Corners[1] - Corners[0], Corners[2] - Corners[0]);
	// Also rejects NaN corners
	if (!(FMath::Abs(Area) > 0.0))
	{
		return;
	}
	// Wind counter-clockwise
	if (Area < 0.0)
	{
		Swap(Corners[1], Corners[2]);
	}

	auto IsInside = [&Corners](const FVector2d& Point)
	{
		for (int32 EdgeIdx = 0; EdgeIdx < 3; ++EdgeIdx)
		{
			const FVector2d& Start = Corners[EdgeIdx];
			const FVector2d& End = Corners[(EdgeIdx + 1) % 3];
			const FVector2d Edge = End - Start;
			// For consistency, compute edge test on lexicographically-ordered edge (and then negate if we swapped to get that order)
			const bool bStartFirst = Start.X < End.X || (Start.X == End.X && Start.Y < End.Y);
			const double Side = bStartFirst ? FVector2d::CrossProduct(Edge, Point - Start) : -FVector2d::CrossProduct(Start - End, Point - End);
			// If exactly on the edge, assume multiple tris are on the point and use a tie-break rule -- the neighbor whose edge points down, or right if horizontal, claims the point
			const bool bTakesTies = Edge.Y < 0.0 || (Edge.Y == 0.0 && Edge.X > 0.0);
			if (Side < 0.0 || (Side == 0.0 && !bTakesTies))
			{
				return false;
			}
		}
		return true;
	};

	// Clamp before converting. Huge coordinates overflow int32.
	const int32 MinX = FMath::CeilToInt32(FMath::Clamp(FMath::Min3(Corners[0].X, Corners[1].X, Corners[2].X) - 0.5, 0.0, double(Width)));
	const int32 MaxX = FMath::FloorToInt32(FMath::Clamp(FMath::Max3(Corners[0].X, Corners[1].X, Corners[2].X) - 0.5, -1.0, double(Width - 1)));
	const int32 MinY = FMath::CeilToInt32(FMath::Clamp(FMath::Min3(Corners[0].Y, Corners[1].Y, Corners[2].Y) - 0.5, 0.0, double(Height)));
	const int32 MaxY = FMath::FloorToInt32(FMath::Clamp(FMath::Max3(Corners[0].Y, Corners[1].Y, Corners[2].Y) - 0.5, -1.0, double(Height - 1)));
	for (int32 Y = MinY; Y <= MaxY; ++Y)
	{
		// Scan only where this row crosses the triangle, plus a cell of slack for rounding
		const double CenterY = Y + 0.5;
		double SpanMin = MinX - 1.0;
		double SpanMax = MaxX + 1.0;
		for (int32 EdgeIdx = 0; EdgeIdx < 3; ++EdgeIdx)
		{
			const FVector2d& Start = Corners[EdgeIdx];
			const FVector2d Edge = Corners[(EdgeIdx + 1) % 3] - Start;
			if (Edge.Y == 0.0)
			{
				continue;
			}
			// Upward edges bound the span on the right, downward edges on the left
			const double CrossingX = Start.X + Edge.X * ((CenterY - Start.Y) / Edge.Y);
			if (Edge.Y > 0.0)
			{
				SpanMax = FMath::Min(SpanMax, CrossingX);
			}
			else
			{
				SpanMin = FMath::Max(SpanMin, CrossingX);
			}
		}
		const int32 RowMinX = FMath::Max(MinX, FMath::CeilToInt32(FMath::Clamp(SpanMin, MinX - 1.0, MaxX + 1.0) - 0.5) - 1);
		const int32 RowMaxX = FMath::Min(MaxX, FMath::FloorToInt32(FMath::Clamp(SpanMax, MinX - 1.0, MaxX + 1.0) - 0.5) + 1);
		for (int32 X = RowMinX; X <= RowMaxX; ++X)
		{
			if (IsInside(FVector2d(X + 0.5, CenterY)))
			{
				CellFunc(X, Y);
			}
		}
	}
}

/**
 * Finds UV islands that overlap themselves.
 * Overlap is tested at grid points SampleSpacing apart, so smaller overlaps can be missed. Very large islands use a coarser grid.
 * @return Triangles of each island that overlaps itself
 */
UE_API TArray<TArray<int32>> FindSelfOverlappingUVIslands(const FDynamicMesh3& Mesh, const FDynamicMeshUVOverlay& UVOverlay, double SampleSpacing);

/**
 * Splits self-overlapping UV islands into smaller islands without self-overlap.
 * Doesn't change UV coordinates. Self-overlaps smaller than SampleSpacing can remain. Very large islands use a coarser grid.
 * @return Number of islands split
 */
UE_API int32 SplitSelfOverlappingUVIslands(FDynamicMesh3& Mesh, FDynamicMeshUVOverlay& UVOverlay, double SampleSpacing);

/**
 * Locally replaces the UVs of self-overlapping islands with patch-based UVs, for the whole island or a region around each overlap.
 * Scales new UVs to the old UV area. Keeps original UVs where patch generation fails.
 * Any overlap that remains is split into separate islands. The result isn't packed.
 * @param PatchSettings Settings for the patch-based UVs. bAutoPack and GroupConstraint are ignored.
 * @param GrowRings Number of rings of neighboring triangles around the overlapping triangles that also get new UVs. Negative recomputes each whole island.
 * @return Number of regions given patch-based UVs
 */
UE_API int32 RecomputeUVsOfSelfOverlappingIslands(FDynamicMesh3& Mesh, FDynamicMeshUVOverlay& UVOverlay, double SampleSpacing, const FPatchBasedMeshUVGenerator& PatchSettings, int32 GrowRings = -1);

} // namespace UE::Geometry

#undef UE_API
