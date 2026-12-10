// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionChannelSeamErasure.h"

#include "Algo/BinarySearch.h"
#include "Math/IntRect.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "RHIGlobals.h" // GUsingNullRHI
#include "Templates/Function.h"
#include "MeshPartitionChannelBorderTexels.h"
#include "MeshPartitionEditorModule.h" // LogMegaMeshEditor
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::MeshPartition
{

namespace MeshPartitionChannelSeamErasureLocals
{
	// Weight toward the baked value for texels whose centers lie outside every triangle. Their baked value comes from the closest island edge.
	constexpr double UncoveredTexelWeight = 0.3;

	// Seam texel limit for one write dispatch (64 threads per group, 65535 groups)
	constexpr int32 MaxSeamTexels = 64 * 65535;

	// Limit on FTriangleGrid entries
	constexpr int64 MaxTriangleGridEntries = 64 * 1024 * 1024;

	// Pairs the two sides of every seam edge
	TArray<Geometry::FTextureSeamEdgePair> FindSeams(TConstArrayView<int32> InIndices, TConstArrayView<FVector2f> InUVs, TConstArrayView<int32> InElementVertices)
	{
		struct FSide
		{
			uint64 Key;
			// UV elements at the lower and higher mesh vertex of the edge
			int32 LowElement;
			int32 HighElement;
		};
		TArray<FSide> Sides;
		Sides.Reserve(InIndices.Num());
		for (int32 Corner = 0; Corner + 2 < InIndices.Num(); Corner += 3)
		{
			for (int32 Side = 0; Side < 3; ++Side)
			{
				int32 ElementA = InIndices[Corner + Side];
				int32 ElementB = InIndices[Corner + (Side + 1) % 3];
				int32 VertexA = InElementVertices[ElementA];
				int32 VertexB = InElementVertices[ElementB];
				if (VertexA == VertexB)
				{
					continue;
				}
				if (VertexA > VertexB)
				{
					Swap(ElementA, ElementB);
					Swap(VertexA, VertexB);
				}
				Sides.Add(FSide{ ((uint64)(uint32)VertexA << 32) | (uint64)(uint32)VertexB, ElementA, ElementB });
			}
		}
		Sides.Sort([](const FSide& InA, const FSide& InB) { return InA.Key < InB.Key; });

		TArray<Geometry::FTextureSeamEdgePair> Seams;
		for (int32 First = 0; First < Sides.Num();)
		{
			int32 End = First + 1;
			while (End < Sides.Num() && Sides[End].Key == Sides[First].Key)
			{
				++End;
			}
			// Boundary and non-manifold edges have no single opposite side to match
			if (End - First == 2)
			{
				const FSide& SideA = Sides[First];
				const FSide& SideB = Sides[First + 1];
				const FVector2f A0 = InUVs[SideA.LowElement];
				const FVector2f A1 = InUVs[SideA.HighElement];
				const FVector2f B0 = InUVs[SideB.LowElement];
				const FVector2f B1 = InUVs[SideB.HighElement];
				if (A0 != B0 || A1 != B1)
				{
					Seams.Add(Geometry::FTextureSeamEdgePair{ FVector2d(A0), FVector2d(A1), FVector2d(B0), FVector2d(B1) });
				}
			}
			First = End;
		}
		return Seams;
	}

	// Triangles bucketed by the grid cells their UV bounds overlap
	struct FTriangleGrid
	{
		int32 CellsPerSide = 1;
		TArray<int32> CellStarts;
		TArray<int32> Triangles;

		/** @return false if the triangles' bounds overlap more than InMaxEntries cells in total */
		bool Build(TConstArrayView<int32> InIndices, TConstArrayView<FVector2f> InUVs, int32 InCellsPerSide, int64 InMaxEntries)
		{
			CellsPerSide = InCellsPerSide;
			const int32 NumTriangles = InIndices.Num() / 3;
			auto GetCellBounds = [this, InIndices, InUVs](int32 Triangle) -> FIntRect
			{
				const FVector2f A = InUVs[InIndices[Triangle * 3]];
				const FVector2f B = InUVs[InIndices[Triangle * 3 + 1]];
				const FVector2f C = InUVs[InIndices[Triangle * 3 + 2]];
				return FIntRect(
					FMath::Clamp(FMath::FloorToInt32(FMath::Min3(A.X, B.X, C.X) * CellsPerSide), 0, CellsPerSide - 1),
					FMath::Clamp(FMath::FloorToInt32(FMath::Min3(A.Y, B.Y, C.Y) * CellsPerSide), 0, CellsPerSide - 1),
					FMath::Clamp(FMath::FloorToInt32(FMath::Max3(A.X, B.X, C.X) * CellsPerSide), 0, CellsPerSide - 1),
					FMath::Clamp(FMath::FloorToInt32(FMath::Max3(A.Y, B.Y, C.Y) * CellsPerSide), 0, CellsPerSide - 1));
			};
			auto ForEachCell = [&GetCellBounds, this](int32 Triangle, TFunctionRef<void(int32)> InVisit)
			{
				const FIntRect Bounds = GetCellBounds(Triangle);
				for (int32 Y = Bounds.Min.Y; Y <= Bounds.Max.Y; ++Y)
				{
					for (int32 X = Bounds.Min.X; X <= Bounds.Max.X; ++X)
					{
						InVisit(Y * CellsPerSide + X);
					}
				}
			};

			int64 NumEntries = 0;
			for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
			{
				const FIntRect Bounds = GetCellBounds(Triangle);
				NumEntries += int64(Bounds.Max.X - Bounds.Min.X + 1) * int64(Bounds.Max.Y - Bounds.Min.Y + 1);
			}
			if (NumEntries > InMaxEntries)
			{
				return false;
			}

			CellStarts.SetNumZeroed(CellsPerSide * CellsPerSide + 1);
			for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
			{
				ForEachCell(Triangle, [this](int32 Cell) { ++CellStarts[Cell + 1]; });
			}
			for (int32 Cell = 0; Cell < CellsPerSide * CellsPerSide; ++Cell)
			{
				CellStarts[Cell + 1] += CellStarts[Cell];
			}
			Triangles.SetNumUninitialized(CellStarts.Last());
			TArray<int32> Fill(CellStarts);
			for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
			{
				ForEachCell(Triangle, [this, &Fill, Triangle](int32 Cell) { Triangles[Fill[Cell]++] = Triangle; });
			}
			return true;
		}

		/**
		 * @return The last triangle in index order that contains the point, or INDEX_NONE.
		 * Where UVs overlap, the channel raster also keeps the last triangle.
		 */
		int32 FindTriangle(const FVector2d& InPoint, TConstArrayView<int32> InIndices, TConstArrayView<FVector2f> InUVs, FVector3d& OutBarycentrics) const
		{
			const int32 X = FMath::Clamp(FMath::FloorToInt32(InPoint.X * CellsPerSide), 0, CellsPerSide - 1);
			const int32 Y = FMath::Clamp(FMath::FloorToInt32(InPoint.Y * CellsPerSide), 0, CellsPerSide - 1);
			const int32 Cell = Y * CellsPerSide + X;
			for (int32 Entry = CellStarts[Cell + 1] - 1; Entry >= CellStarts[Cell]; --Entry)
			{
				const int32 Triangle = Triangles[Entry];
				const FVector2d A(InUVs[InIndices[Triangle * 3]]);
				const FVector2d B(InUVs[InIndices[Triangle * 3 + 1]]);
				const FVector2d C(InUVs[InIndices[Triangle * 3 + 2]]);
				const double Area = (B - A) ^ (C - A);
				if (Area == 0.0)
				{
					continue;
				}
				const double WeightA = ((B - InPoint) ^ (C - InPoint)) / Area;
				const double WeightB = ((C - InPoint) ^ (A - InPoint)) / Area;
				const double WeightC = 1.0 - WeightA - WeightB;
				if (WeightA >= 0.0 && WeightB >= 0.0 && WeightC >= 0.0)
				{
					OutBarycentrics = FVector3d(WeightA, WeightB, WeightC);
					return Triangle;
				}
			}
			return INDEX_NONE;
		}
	};
}

TSharedPtr<const FChannelSeamErasure> BuildChannelSeamErasure(
	TConstArrayView<int32> InIndices,
	TConstArrayView<FVector2f> InUVs,
	TConstArrayView<int32> InElementVertices,
	FUint32Vector2 InResolution)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::BuildChannelSeamErasure);
	using namespace MeshPartitionChannelSeamErasureLocals;

	// Headless builds render no channel textures
	if (GUsingNullRHI || !FApp::CanEverRender())
	{
		return nullptr;
	}
	if (InResolution.X == 0 || InResolution.Y == 0)
	{
		return nullptr;
	}

	const TArray<Geometry::FTextureSeamEdgePair> Seams = FindSeams(InIndices, InUVs, InElementVertices);
	if (Seams.IsEmpty())
	{
		return nullptr;
	}

	TSharedPtr<FChannelSeamErasure> Erasure = MakeShared<FChannelSeamErasure>();
	const FIntPoint Dimensions((int32)InResolution.X, (int32)InResolution.Y);
	Erasure->Solver.SetSeams(Seams, Dimensions, Geometry::FTextureSeamErasureOptions());
	const TConstArrayView<int32> Texels = Erasure->Solver.GetTexels();
	if (Texels.Num() > MaxSeamTexels)
	{
		UE_LOGF(LogMegaMeshEditor, Display, "Skipping channel seam erasure: %d seam texels, limit %d", Texels.Num(), MaxSeamTexels);
		return nullptr;
	}

	// A texel's baked value comes from the triangle under its center, else from the closest point on an island edge.
	// These point samples can differ slightly from the supersampled raster value they replace at partially covered texels.
	FTriangleGrid Grid;
	if (!Grid.Build(InIndices, InUVs, FMath::Clamp(FMath::Max(Dimensions.X, Dimensions.Y) / 4, 1, 256), MaxTriangleGridEntries))
	{
		UE_LOGF(LogMegaMeshEditor, Display, "Skipping channel seam erasure: UV triangle bounds overlap more than %lld grid cells", (long long)MaxTriangleGridEntries);
		return nullptr;
	}
	const TArray<FChannelBorderTexelSample> EdgeSamples = FindChannelBorderTexels(InIndices, InUVs, InResolution);

	TArray<double> Weights;
	Weights.SetNumUninitialized(Texels.Num());
	Erasure->PackedTexels.SetNumUninitialized(Texels.Num());
	Erasure->SampleElements.SetNumUninitialized(Texels.Num());
	Erasure->SampleWeights.SetNumUninitialized(Texels.Num());
	for (int32 Index = 0; Index < Texels.Num(); ++Index)
	{
		const int32 X = Texels[Index] % Dimensions.X;
		const int32 Y = Texels[Index] / Dimensions.X;
		const uint32 PackedTexel = (uint32)X | ((uint32)Y << 16);
		Erasure->PackedTexels[Index] = PackedTexel;

		const FVector2d Center((X + 0.5) / Dimensions.X, (Y + 0.5) / Dimensions.Y);
		FVector3d Barycentrics;
		const int32 Triangle = Grid.FindTriangle(Center, InIndices, InUVs, Barycentrics);
		if (Triangle != INDEX_NONE)
		{
			Erasure->SampleElements[Index] = FIntVector3(InIndices[Triangle * 3], InIndices[Triangle * 3 + 1], InIndices[Triangle * 3 + 2]);
			Erasure->SampleWeights[Index] = FVector3f(Barycentrics);
			Weights[Index] = 1.0;
			continue;
		}

		Weights[Index] = UncoveredTexelWeight;
		const int32 EdgeSample = Algo::BinarySearchBy(EdgeSamples, PackedTexel, &FChannelBorderTexelSample::PackedTexel);
		if (EdgeSample != INDEX_NONE)
		{
			const FChannelBorderTexelSample& Sample = EdgeSamples[EdgeSample];
			Erasure->SampleElements[Index] = FIntVector3(Sample.ElementA, Sample.ElementB, Sample.ElementA);
			Erasure->SampleWeights[Index] = FVector3f(1.0f - Sample.EdgeParam, Sample.EdgeParam, 0.0f);
		}
		else
		{
			Erasure->SampleElements[Index] = FIntVector3(InIndices[0], InIndices[0], InIndices[0]);
			Erasure->SampleWeights[Index] = FVector3f::ZeroVector;
		}
	}

	const Geometry::ETextureSeamErasureFactorizeResult Result = Erasure->Solver.Factorize(Weights);
	if (Result != Geometry::ETextureSeamErasureFactorizeResult::Success)
	{
		const char* Reason = Result == Geometry::ETextureSeamErasureFactorizeResult::OverCostBudget ? "over the cost budget" : "factorization failed";
		UE_LOGF(LogMegaMeshEditor, Display, "Skipping channel seam erasure: %d seam texels, %s", Texels.Num(), Reason);
		return nullptr;
	}
	return Erasure;
}

void SolveChannelSeams(
	const FChannelSeamErasure& InErasure,
	TConstArrayView<float> InChannels,
	int32 InVertexCount,
	TConstArrayView<int32> InUVElementToVertexID,
	TArray<float>& OutValues)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::SolveChannelSeams);
	OutValues.Reset();
	const int32 NumTexels = InErasure.PackedTexels.Num();
	if (InVertexCount <= 0 || NumTexels == 0)
	{
		return;
	}
	const int32 NumPages = InChannels.Num() / InVertexCount;
	OutValues.SetNumUninitialized(NumPages * NumTexels);
	TArray<float> Baked;
	Baked.SetNumUninitialized(NumTexels);
	for (int32 Page = 0; Page < NumPages; ++Page)
	{
		const TConstArrayView<float> PageValues = InChannels.Slice(Page * InVertexCount, InVertexCount);
		for (int32 Index = 0; Index < NumTexels; ++Index)
		{
			const FIntVector3& Elements = InErasure.SampleElements[Index];
			const FVector3f& Weights = InErasure.SampleWeights[Index];
			// Match the channel texture, which saturates to [0,1]
			Baked[Index] = FMath::Clamp(Weights.X * PageValues[InUVElementToVertexID[Elements.X]]
				+ Weights.Y * PageValues[InUVElementToVertexID[Elements.Y]]
				+ Weights.Z * PageValues[InUVElementToVertexID[Elements.Z]], 0.0f, 1.0f);
		}
		const TArrayView<float> Solved(OutValues.GetData() + Page * NumTexels, NumTexels);
		if (!InErasure.Solver.Solve(Baked, Solved))
		{
			OutValues.Reset();
			return;
		}
		for (float& Value : Solved)
		{
			Value = FMath::Clamp(Value, 0.0f, 1.0f);
		}
	}
}

} // namespace UE::MeshPartition
