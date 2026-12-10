// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BakeMeshData.h"

#include "Algo/Sort.h"
#include "ShaderCore.h"

namespace UE::TextureSynthesis::Baking::Private
{
constexpr uint32 MaxLeafTriangles = 4;
constexpr int32 NumBins = 16;

void SetBakeCommonDefines(FShaderCompilerEnvironment& OutEnvironment)
{
	// Hexadecimal for the masks, so that the shader sees the same literals as before they came from here.
	OutEnvironment.SetDefine(TEXT("SURFACE_STRIDE"), SurfaceStride);
	OutEnvironment.SetDefine(TEXT("SAMPLE_COUNT_MASK"), FString::Printf(TEXT("0x%X"), SampleCountMask));
	OutEnvironment.SetDefine(TEXT("GUTTER_FLAG"), FString::Printf(TEXT("0x%X"), GutterFlag));
	OutEnvironment.SetDefine(TEXT("STACK_SIZE"), TraversalStackSize);
}

struct FBounds
{
	FVector3f Min = FVector3f(TNumericLimits<float>::Max());
	FVector3f Max = FVector3f(-TNumericLimits<float>::Max());

	void Add(const FVector3f& Point)
	{
		Min = Min.ComponentMin(Point);
		Max = Max.ComponentMax(Point);
	}

	void Add(const FBounds& Other)
	{
		Min = Min.ComponentMin(Other.Min);
		Max = Max.ComponentMax(Other.Max);
	}

	float HalfArea() const
	{
		const FVector3f Extent = Max - Min;
		return Extent.X < 0.0f ? 0.0f : Extent.X * Extent.Y + Extent.Y * Extent.Z + Extent.Z * Extent.X;
	}
};

struct FBuildNode
{
	FBounds Bounds;
	uint32 FirstOrChild = 0;
	uint32 Count = 0;
};

/** Binned surface-area-heuristic tree over the triangles. OutOrder lists the triangles in leaf order. */
void BuildTree(const TArray<FVector3f>& Positions, TArray<FBuildNode>& OutNodes, TArray<int32>& OutOrder, int32& OutDepth)
{
	const int32 NumTriangles = Positions.Num() / 3;
	TArray<FBounds> TriangleBounds;
	TArray<FVector3f> Centroids;
	TriangleBounds.SetNum(NumTriangles);
	Centroids.SetNum(NumTriangles);
	OutOrder.SetNum(NumTriangles);
	for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			TriangleBounds[Triangle].Add(Positions[Triangle * 3 + Corner]);
		}
		Centroids[Triangle] = (TriangleBounds[Triangle].Min + TriangleBounds[Triangle].Max) * 0.5f;
		OutOrder[Triangle] = Triangle;
	}

	struct FTask
	{
		int32 Node;
		int32 Begin;
		int32 End;
		int32 Depth;
	};
	OutNodes.Reset(2 * NumTriangles);
	OutNodes.AddDefaulted();
	TArray<FTask> Tasks;
	Tasks.Add({0, 0, NumTriangles, 0});
	OutDepth = 0;
	while (!Tasks.IsEmpty())
	{
		const FTask Task = Tasks.Pop(EAllowShrinking::No);
		OutDepth = FMath::Max(OutDepth, Task.Depth);
		FBounds NodeBounds;
		FBounds CentroidBounds;
		for (int32 Index = Task.Begin; Index < Task.End; ++Index)
		{
			NodeBounds.Add(TriangleBounds[OutOrder[Index]]);
			CentroidBounds.Add(Centroids[OutOrder[Index]]);
		}
		OutNodes[Task.Node].Bounds = NodeBounds;
		const int32 Count = Task.End - Task.Begin;
		const FVector3f CentroidExtent = CentroidBounds.Max - CentroidBounds.Min;
		const int32 Axis = CentroidExtent.X >= CentroidExtent.Y && CentroidExtent.X >= CentroidExtent.Z ? 0 : (CentroidExtent.Y >= CentroidExtent.Z ? 1 : 2);
		const float AxisMin = CentroidBounds.Min[Axis];
		const float AxisExtent = CentroidExtent[Axis];
		if (Count <= static_cast<int32>(MaxLeafTriangles) || Task.Depth >= MaxTreeDepth || AxisExtent <= 1.0e-12f)
		{
			OutNodes[Task.Node].FirstOrChild = Task.Begin;
			OutNodes[Task.Node].Count = Count;
			continue;
		}

		const auto BinOf = [&](int32 Triangle)
		{
			return FMath::Clamp(static_cast<int32>((Centroids[Triangle][Axis] - AxisMin) / AxisExtent * NumBins), 0, NumBins - 1);
		};
		int32 BinCounts[NumBins] = {};
		FBounds BinBounds[NumBins];
		for (int32 Index = Task.Begin; Index < Task.End; ++Index)
		{
			const int32 Bin = BinOf(OutOrder[Index]);
			++BinCounts[Bin];
			BinBounds[Bin].Add(TriangleBounds[OutOrder[Index]]);
		}
		float LeftCost[NumBins - 1];
		FBounds Accumulated;
		int32 AccumulatedCount = 0;
		for (int32 Split = 0; Split < NumBins - 1; ++Split)
		{
			Accumulated.Add(BinBounds[Split]);
			AccumulatedCount += BinCounts[Split];
			LeftCost[Split] = AccumulatedCount > 0 ? Accumulated.HalfArea() * AccumulatedCount : 0.0f;
		}
		int32 BestSplit = INDEX_NONE;
		float BestCost = TNumericLimits<float>::Max();
		Accumulated = FBounds();
		AccumulatedCount = 0;
		for (int32 Split = NumBins - 2; Split >= 0; --Split)
		{
			Accumulated.Add(BinBounds[Split + 1]);
			AccumulatedCount += BinCounts[Split + 1];
			const int32 LeftCount = Count - AccumulatedCount;
			if (LeftCount > 0 && AccumulatedCount > 0)
			{
				const float Cost = LeftCost[Split] + Accumulated.HalfArea() * AccumulatedCount;
				if (Cost < BestCost)
				{
					BestCost = Cost;
					BestSplit = Split;
				}
			}
		}

		int32 Middle = Task.Begin;
		if (BestSplit != INDEX_NONE)
		{
			int32 Last = Task.End - 1;
			while (Middle <= Last)
			{
				if (BinOf(OutOrder[Middle]) <= BestSplit)
				{
					++Middle;
				}
				else
				{
					Swap(OutOrder[Middle], OutOrder[Last]);
					--Last;
				}
			}
		}
		if (Middle == Task.Begin || Middle == Task.End)
		{
			// All centroids fall into one bin. Split at the median instead.
			Algo::Sort(MakeArrayView(OutOrder.GetData() + Task.Begin, Count), [&](int32 A, int32 B) { return Centroids[A][Axis] < Centroids[B][Axis]; });
			Middle = Task.Begin + Count / 2;
		}

		const int32 Child = OutNodes.Num();
		OutNodes.AddDefaulted(2);
		OutNodes[Task.Node].FirstOrChild = Child;
		OutNodes[Task.Node].Count = 0;
		Tasks.Add({Child, Task.Begin, Middle, Task.Depth + 1});
		Tasks.Add({Child + 1, Middle, Task.End, Task.Depth + 1});
	}
}

/** The positions centered on their bounding-box center, to keep float32 positions small. Occlusion and curvature do not depend on translation. */
void CenterPositions(const FAOBakeMesh& Mesh, TArray<FVector3f>& OutPositions)
{
	FBounds MeshBounds;
	for (const FVector3f& Position : Mesh.Positions)
	{
		MeshBounds.Add(Position);
	}
	const FVector3f Center = (MeshBounds.Min + MeshBounds.Max) * 0.5f;
	OutPositions.SetNumUninitialized(Mesh.Positions.Num());
	for (int32 Index = 0; Index < OutPositions.Num(); ++Index)
	{
		OutPositions[Index] = Mesh.Positions[Index] - Center;
	}
}

void PrepareBakeMesh(const FAOBakeMesh& Mesh, int32 Width, int32 Height, int32 GutterSize, FBakeMeshData& Out)
{
	PrepareBakeMeshTree(Mesh, Out);
	PrepareBakeMeshSurface(Mesh, Width, Height, GutterSize, Out);
}

void PrepareBakeMeshTree(const FAOBakeMesh& Mesh, FBakeMeshData& Out)
{
	const int32 NumTriangles = Mesh.Positions.Num() / 3;
	TArray<FVector3f> Positions;
	CenterPositions(Mesh, Positions);

	TArray<FBuildNode> Nodes;
	TArray<int32> Order;
	BuildTree(Positions, Nodes, Order, Out.Depth);
	Out.Nodes.SetNumUninitialized(Nodes.Num() * 2);
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		const FBuildNode& Node = Nodes[Index];
		Out.Nodes[Index * 2 + 0] = FVector4f(Node.Bounds.Min, FMath::AsFloat(Node.FirstOrChild));
		Out.Nodes[Index * 2 + 1] = FVector4f(Node.Bounds.Max, FMath::AsFloat(Node.Count));
	}
	Out.BVHTriangles.SetNumUninitialized(NumTriangles * 3);
	Out.TreeOrder.SetNumUninitialized(NumTriangles);
	for (int32 Index = 0; Index < NumTriangles; ++Index)
	{
		const int32 Triangle = Order[Index];
		const FVector3f& V0 = Positions[Triangle * 3 + 0];
		Out.BVHTriangles[Index * 3 + 0] = FVector4f(V0, 0.0f);
		Out.BVHTriangles[Index * 3 + 1] = FVector4f(Positions[Triangle * 3 + 1] - V0, 0.0f);
		Out.BVHTriangles[Index * 3 + 2] = FVector4f(Positions[Triangle * 3 + 2] - V0, 0.0f);
		Out.TreeOrder[Index] = static_cast<uint32>(Triangle);
	}
}

void PrepareBakeMeshSurface(const FAOBakeMesh& Mesh, int32 Width, int32 Height, int32 GutterSize, FBakeMeshData& Out)
{
	const int32 NumTriangles = Mesh.Positions.Num() / 3;
	TArray<FVector3f> Positions;
	CenterPositions(Mesh, Positions);

	// Surface data and the UV grid, both in pixel units of the target image.
	const FVector2f PixelScale(static_cast<float>(Width), static_cast<float>(Height));
	// The grid also has to hold the triangles a sample finds within its interior search distance, which a zero gutter would not cover.
	const float GutterDistance = FMath::Max(static_cast<float>(GutterSize), 1.0f) * UE_SQRT_2;
	Out.GridSize = FIntPoint(FMath::DivideAndRoundUp(Width, GridCellPixels), FMath::DivideAndRoundUp(Height, GridCellPixels));
	TArray<FIntRect> CellRanges;
	CellRanges.SetNum(NumTriangles);
	TArray<uint32> CellCounts;
	CellCounts.SetNumZeroed(Out.GridSize.X * Out.GridSize.Y);
	Out.Surface.SetNumZeroed(NumTriangles * SurfaceStride);
	for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
	{
		FVector2f UV[3];
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			UV[Corner] = Mesh.UVs[Triangle * 3 + Corner] * PixelScale;
			Out.Surface[Triangle * SurfaceStride + Corner] = FVector4f(Positions[Triangle * 3 + Corner], 0.0f);
			Out.Surface[Triangle * SurfaceStride + 3 + Corner] = FVector4f(Mesh.Normals[Triangle * 3 + Corner], 0.0f);
		}
		Out.Surface[Triangle * SurfaceStride + 6] = FVector4f(UV[0].X, UV[0].Y, UV[1].X, UV[1].Y);
		Out.Surface[Triangle * SurfaceStride + 7] = FVector4f(UV[2].X, UV[2].Y, 0.0f, 0.0f);
		const double T00 = UV[0].X - UV[2].X;
		const double T01 = UV[1].X - UV[2].X;
		const double T10 = UV[0].Y - UV[2].Y;
		const double T11 = UV[1].Y - UV[2].Y;
		const double Determinant = T00 * T11 - T01 * T10;
		CellRanges[Triangle] = FIntRect(0, 0, -1, -1);
		if (FMath::Abs(Determinant) < 1.0e-12)
		{
			// A triangle without UV area cannot contain samples. It stays out of the grid.
			continue;
		}
		Out.Surface[Triangle * SurfaceStride + 8] = FVector4f(T11 / Determinant, -T01 / Determinant, -T10 / Determinant, T00 / Determinant);
		const FVector2f Min = FVector2f::Min(FVector2f::Min(UV[0], UV[1]), UV[2]) - FVector2f(GutterDistance + 0.5f);
		const FVector2f Max = FVector2f::Max(FVector2f::Max(UV[0], UV[1]), UV[2]) + FVector2f(GutterDistance + 0.5f);
		const FIntRect Range(
			FMath::Clamp(FMath::FloorToInt32(Min.X / GridCellPixels), 0, Out.GridSize.X - 1),
			FMath::Clamp(FMath::FloorToInt32(Min.Y / GridCellPixels), 0, Out.GridSize.Y - 1),
			FMath::Clamp(FMath::FloorToInt32(Max.X / GridCellPixels), 0, Out.GridSize.X - 1),
			FMath::Clamp(FMath::FloorToInt32(Max.Y / GridCellPixels), 0, Out.GridSize.Y - 1));
		CellRanges[Triangle] = Range;
		for (int32 Y = Range.Min.Y; Y <= Range.Max.Y; ++Y)
		{
			for (int32 X = Range.Min.X; X <= Range.Max.X; ++X)
			{
				++CellCounts[Y * Out.GridSize.X + X];
			}
		}
	}
	// A reused output keeps no Count of an earlier preparation: the population below counts from zero.
	Out.GridCells.Reset();
	Out.GridCells.SetNumZeroed(CellCounts.Num());
	uint64 Entries = 0;
	for (int32 Cell = 0; Cell < CellCounts.Num(); ++Cell)
	{
		Out.GridCells[Cell].First = static_cast<uint32>(Entries);
		Entries += CellCounts[Cell];
	}
	// A gutter that makes every triangle fill every cell can exceed the array size.
	checkf(Entries <= static_cast<uint64>(MAX_int32), TEXT("The bake UV grid has %llu entries, more than an array holds; the gutter size is too large."), Entries);
	Out.GridTriangles.SetNumUninitialized(FMath::Max<int32>(static_cast<int32>(Entries), 1));
	for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
	{
		const FIntRect& Range = CellRanges[Triangle];
		for (int32 Y = Range.Min.Y; Y <= Range.Max.Y; ++Y)
		{
			for (int32 X = Range.Min.X; X <= Range.Max.X; ++X)
			{
				FGridCell& Cell = Out.GridCells[Y * Out.GridSize.X + X];
				Out.GridTriangles[Cell.First + Cell.Count++] = Triangle;
			}
		}
	}
}
}
