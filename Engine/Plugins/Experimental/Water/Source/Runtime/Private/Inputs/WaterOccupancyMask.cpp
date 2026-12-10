// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Inputs/WaterOccupancyMask.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "Math/Box2D.h"
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace WaterOccupancyMask
{
	/** Limit mask memory and bake cost by increasing the cell size for larger meshes. */
	static constexpr int32 MaxResolution = 2048;

	/** Test the triangle's three edge-normal axes; the caller already restricts candidates to its XY bounds. */
	static bool OverlapsTriangle(const FVector2D* Vertices, const FVector2D& Center, double HalfSize)
	{
		for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
		{
			const FVector2D Edge = Vertices[(EdgeIndex + 1) % 3] - Vertices[EdgeIndex];
			const FVector2D Axis(-Edge.Y, Edge.X);
			const double A = FVector2D::DotProduct(Vertices[0] - Center, Axis);
			const double B = FVector2D::DotProduct(Vertices[1] - Center, Axis);
			const double C = FVector2D::DotProduct(Vertices[2] - Center, Axis);
			const double Radius = HalfSize * (FMath::Abs(Axis.X) + FMath::Abs(Axis.Y));

			if (FMath::Min3(A, B, C) > Radius || FMath::Max3(A, B, C) < -Radius)
			{
				return false;
			}
		}

		return true;
	}

	/** Bake all cells touched by the expanded mesh footprint, then preserve that coverage in every coarser mip. */
	bool Build(const UE::Geometry::FDynamicMesh3& Mesh, double CellSize, double GeometryMargin, FWaterOccupancyMaskData& OutData)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WaterOccupancyMask::Build);

		OutData = {};

		if (Mesh.TriangleCount() == 0 || !FMath::IsFinite(CellSize) || CellSize <= 0.0 || !FMath::IsFinite(GeometryMargin) || GeometryMargin < 0.0)
		{
			return false;
		}

		FBox2D Bounds(ForceInit);
		for (int32 VertexID : Mesh.VertexIndicesItr())
		{
			const FVector2D Vertex(Mesh.GetVertex(VertexID));
			if (!FMath::IsFinite(Vertex.X) || !FMath::IsFinite(Vertex.Y))
			{
				return false;
			}

			Bounds += Vertex;
		}

		Bounds = Bounds.ExpandBy(GeometryMargin);

		const FVector2D Size = Bounds.GetSize();
		// Keep narrow footprints rectangular rather than paying for a square mask along the longer axis.
		OutData.CellSize = FMath::Max(CellSize, FMath::Max(Size.X, Size.Y) / MaxResolution);
		OutData.Origin = Bounds.Min;
		OutData.Resolution = FIntPoint(
			FMath::RoundUpToPowerOfTwo(FMath::Clamp(FMath::CeilToInt(Size.X / OutData.CellSize), 1, MaxResolution)),
			FMath::RoundUpToPowerOfTwo(FMath::Clamp(FMath::CeilToInt(Size.Y / OutData.CellSize), 1, MaxResolution)));
		OutData.MipOffsets.Add(0);
		OutData.Pixels.SetNumZeroed(OutData.Resolution.X * OutData.Resolution.Y);

		// Expand in cell units, with a small tolerance so geometry on a cell boundary survives rounding.
		const double Margin = GeometryMargin / OutData.CellSize + 1.e-6;

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(WaterOccupancyMask::Rasterize);

			for (int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				FVector3d Points[3];
				Mesh.GetTriVertices(TriangleID, Points[0], Points[1], Points[2]);
				FVector2D Vertices[3];
				FBox2D TriangleBounds(ForceInit);

				for (int32 Index = 0; Index < 3; ++Index)
				{
					Vertices[Index] = (FVector2D(Points[Index]) - OutData.Origin) / OutData.CellSize;
					TriangleBounds += Vertices[Index];
				}

				TriangleBounds = TriangleBounds.ExpandBy(Margin);

				const FIntPoint Min(FMath::Clamp(FMath::FloorToInt(TriangleBounds.Min.X), 0, OutData.Resolution.X - 1), FMath::Clamp(FMath::FloorToInt(TriangleBounds.Min.Y), 0, OutData.Resolution.Y - 1));
				const FIntPoint Max(FMath::Clamp(FMath::FloorToInt(TriangleBounds.Max.X), 0, OutData.Resolution.X - 1), FMath::Clamp(FMath::FloorToInt(TriangleBounds.Max.Y), 0, OutData.Resolution.Y - 1));

				for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
				{
					for (int32 X = Min.X; X <= Max.X; ++X)
					{
						// Test the whole cell so thin triangles survive even when they miss every cell centre.
						if (OverlapsTriangle(Vertices, FVector2D(X + 0.5, Y + 0.5), 0.5 + Margin))
						{
							OutData.Pixels[Y * OutData.Resolution.X + X] = 255;
						}
					}
				}
			}
		}

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(WaterOccupancyMask::GenerateMips);

			// Coarse mips retain any occupied child; averaging would dilute narrow features and could wrongly cull them.
			FIntPoint PreviousSize = OutData.Resolution;
			while (PreviousSize.X > 1 || PreviousSize.Y > 1)
			{
				const FIntPoint MipSize(FMath::Max(1, PreviousSize.X / 2), FMath::Max(1, PreviousSize.Y / 2));
				const int32 PreviousOffset = OutData.MipOffsets.Last();
				const int32 Offset = OutData.Pixels.Num();
				OutData.MipOffsets.Add(Offset);
				OutData.Pixels.AddZeroed(MipSize.X * MipSize.Y);

				for (int32 Y = 0; Y < MipSize.Y; ++Y)
				{
					for (int32 X = 0; X < MipSize.X; ++X)
					{
						uint8 Value = 0;
						for (int32 DY = 0; DY < 2; ++DY)
						{
							for (int32 DX = 0; DX < 2; ++DX)
							{
								Value |= OutData.Pixels[PreviousOffset + FMath::Min(2 * Y + DY, PreviousSize.Y - 1) * PreviousSize.X + FMath::Min(2 * X + DX, PreviousSize.X - 1)];
							}
						}

						OutData.Pixels[Offset + Y * MipSize.X + X] = Value;
					}
				}

				PreviousSize = MipSize;
			}
		}

		return true;
	}
}
