// Copyright Epic Games, Inc. All Rights Reserved.

#include "Parameterization/UVOverlapRepair.h"

#include "Async/ParallelFor.h"
#include "BoxTypes.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Math/NumericLimits.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Parameterization/DynamicMeshUVEditor.h"
#include "Parameterization/PatchBasedMeshUVGenerator.h"
#include "Selections/MeshConnectedComponents.h"

namespace UE::Geometry
{
namespace UVOverlapRepairLocals
{
	// Largest island sample grid, in cells
	constexpr int64 MaxGridCells = 16 * 1024 * 1024;

	struct FIslandGrid
	{
		FVector2d Origin = FVector2d::Zero();
		double Spacing = 1.0;
		int32 Width = 0;
		int32 Height = 0;

		void GetCorners(const FDynamicMeshUVOverlay& UVOverlay, int32 TriangleID, FVector2d OutCorners[3]) const
		{
			FVector2f A, B, C;
			UVOverlay.GetTriElements(TriangleID, A, B, C);
			OutCorners[0] = (FVector2d(A) - Origin) / Spacing;
			OutCorners[1] = (FVector2d(B) - Origin) / Spacing;
			OutCorners[2] = (FVector2d(C) - Origin) / Spacing;
		}
	};

	// Makes a sample grid over an island's UV bounds. Coarsens the spacing until the grid fits in MaxGridCells. Returns an empty grid for invalid spacing or bounds.
	FIslandGrid MakeIslandGrid(const FDynamicMeshUVOverlay& UVOverlay, const TArray<int32>& IslandTris, double Spacing)
	{
		FAxisAlignedBox2d Bounds = FAxisAlignedBox2d::Empty();
		for (int32 TriangleID : IslandTris)
		{
			FVector2f A, B, C;
			UVOverlay.GetTriElements(TriangleID, A, B, C);
			Bounds.Contain(FVector2d(A));
			Bounds.Contain(FVector2d(B));
			Bounds.Contain(FVector2d(C));
		}
		FIslandGrid Grid;
		// Coarsening can't grow a subnormal spacing
		if (!(Spacing >= TNumericLimits<double>::Min()) || !FMath::IsFinite(Spacing) || Bounds.IsEmpty() || !FMath::IsFinite(Bounds.Width()) || !FMath::IsFinite(Bounds.Height()))
		{
			return Grid;
		}
		Grid.Origin = Bounds.Min;
		Grid.Spacing = Spacing;
		while (true)
		{
			const double Width = FMath::CeilToDouble(Bounds.Width() / Grid.Spacing) + 1.0;
			const double Height = FMath::CeilToDouble(Bounds.Height() / Grid.Spacing) + 1.0;
			if (Width * Height <= double(MaxGridCells))
			{
				Grid.Width = int32(Width);
				Grid.Height = int32(Height);
				return Grid;
			}
			Grid.Spacing *= 1.25;
		}
	}

	TArray<TArray<int32>> FindUVIslands(const FDynamicMesh3& Mesh, const FDynamicMeshUVOverlay& UVOverlay)
	{
		TArray<int32> SetTriangles;
		SetTriangles.Reserve(Mesh.TriangleCount());
		for (int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (UVOverlay.IsSetTriangle(TriangleID))
			{
				SetTriangles.Add(TriangleID);
			}
		}
		FMeshConnectedComponents Components(&Mesh);
		Components.FindConnectedTriangles(SetTriangles, [&UVOverlay](int32 TriangleA, int32 TriangleB) { return UVOverlay.AreTrianglesConnected(TriangleA, TriangleB); });
		TArray<TArray<int32>> Islands;
		Islands.Reserve(Components.Num());
		for (FMeshConnectedComponents::FComponent& Component : Components)
		{
			Islands.Add(MoveTemp(Component.Indices));
		}
		return Islands;
	}

	// A cell is marked when its stamp equals the current pass's stamp, so a new pass doesn't clear the buffer.
	// Stamps can't wrap, since each call makes at most two passes per triangle.
	struct FStampBuffer
	{
		TArray<uint32> Stamps;
		// Last triangle to cover each cell. Only valid where the cell has the current stamp.
		TArray<int32> Owners;
		uint32 NextStamp = 1;

		void Reserve(const FIslandGrid& Grid, bool bWithOwners)
		{
			const int32 NumCells = Grid.Width * Grid.Height;
			if (Stamps.Num() < NumCells)
			{
				Stamps.SetNumZeroed(NumCells);
			}
			if (bWithOwners && Owners.Num() < NumCells)
			{
				Owners.SetNumUninitialized(NumCells);
			}
		}
	};

	bool DoesIslandOverlapItself(const FDynamicMeshUVOverlay& UVOverlay, const TArray<int32>& IslandTris, const FIslandGrid& Grid, FStampBuffer& Buffer)
	{
		Buffer.Reserve(Grid, false);
		const uint32 Stamp = Buffer.NextStamp++;
		bool bOverlaps = false;
		for (int32 TriangleID : IslandTris)
		{
			FVector2d Corners[3];
			Grid.GetCorners(UVOverlay, TriangleID, Corners);
			RasterizeTriangleCellCenters(Corners[0], Corners[1], Corners[2], Grid.Width, Grid.Height, [&Buffer, &bOverlaps, &Grid, Stamp](int32 X, int32 Y)
			{
				uint32& CellStamp = Buffer.Stamps[Y * Grid.Width + X];
				bOverlaps = bOverlaps || CellStamp == Stamp;
				CellStamp = Stamp;
			});
			if (bOverlaps)
			{
				return true;
			}
		}
		return false;
	}

	void MarkSelfOverlappingTriangles(const FDynamicMeshUVOverlay& UVOverlay, const TArray<int32>& IslandTris, const FIslandGrid& Grid, FStampBuffer& Buffer, TBitArray<>& InOutMarked)
	{
		Buffer.Reserve(Grid, true);
		const uint32 Stamp = Buffer.NextStamp++;
		for (int32 TriangleID : IslandTris)
		{
			FVector2d Corners[3];
			Grid.GetCorners(UVOverlay, TriangleID, Corners);
			RasterizeTriangleCellCenters(Corners[0], Corners[1], Corners[2], Grid.Width, Grid.Height, [&Buffer, &InOutMarked, &Grid, Stamp, TriangleID](int32 X, int32 Y)
			{
				const int32 Cell = Y * Grid.Width + X;
				if (Buffer.Stamps[Cell] == Stamp)
				{
					InOutMarked[Buffer.Owners[Cell]] = true;
					InOutMarked[TriangleID] = true;
				}
				Buffer.Stamps[Cell] = Stamp;
				Buffer.Owners[Cell] = TriangleID;
			});
		}
	}

	// Returns connected regions of overlapping triangles, grown by GrowRings rings of neighbors
	TArray<TArray<int32>> FindOverlapRegions(const FDynamicMesh3& Mesh, const FDynamicMeshUVOverlay& UVOverlay, const TArray<TArray<int32>>& Islands, double SampleSpacing, int32 GrowRings)
	{
		TArray<TArray<int32>> Regions;
		TBitArray<> InRegion(false, Mesh.MaxTriangleID());
		TBitArray<> Visited(false, Mesh.MaxTriangleID());
		FStampBuffer Buffer;
		TArray<int32> Frontier;
		TArray<int32> NextFrontier;
		for (const TArray<int32>& IslandTris : Islands)
		{
			const FIslandGrid Grid = MakeIslandGrid(UVOverlay, IslandTris, SampleSpacing);
			MarkSelfOverlappingTriangles(UVOverlay, IslandTris, Grid, Buffer, InRegion);
			Frontier.Reset();
			for (int32 TriangleID : IslandTris)
			{
				if (InRegion[TriangleID])
				{
					Frontier.Add(TriangleID);
				}
			}
			for (int32 Ring = 0; Ring < GrowRings && !Frontier.IsEmpty(); ++Ring)
			{
				NextFrontier.Reset();
				for (int32 TriangleID : Frontier)
				{
					const FIndex3i NeighborTriangles = Mesh.GetTriNeighbourTris(TriangleID);
					for (int32 SubIdx = 0; SubIdx < 3; ++SubIdx)
					{
						const int32 NeighborID = NeighborTriangles[SubIdx];
						if (NeighborID != IndexConstants::InvalidID && !InRegion[NeighborID] && UVOverlay.AreTrianglesConnected(TriangleID, NeighborID))
						{
							InRegion[NeighborID] = true;
							NextFrontier.Add(NeighborID);
						}
					}
				}
				Swap(Frontier, NextFrontier);
			}

			for (int32 SeedTriangleID : IslandTris)
			{
				if (!InRegion[SeedTriangleID] || Visited[SeedTriangleID])
				{
					continue;
				}
				TArray<int32>& Region = Regions.Emplace_GetRef();
				Region.Add(SeedTriangleID);
				Visited[SeedTriangleID] = true;
				for (int32 Idx = 0; Idx < Region.Num(); ++Idx)
				{
					const int32 TriangleID = Region[Idx];
					const FIndex3i NeighborTriangles = Mesh.GetTriNeighbourTris(TriangleID);
					for (int32 SubIdx = 0; SubIdx < 3; ++SubIdx)
					{
						const int32 NeighborID = NeighborTriangles[SubIdx];
						if (NeighborID != IndexConstants::InvalidID && InRegion[NeighborID] && !Visited[NeighborID] && UVOverlay.AreTrianglesConnected(TriangleID, NeighborID))
						{
							Visited[NeighborID] = true;
							Region.Add(NeighborID);
						}
					}
				}
			}
		}
		return Regions;
	}

	double ComputeUVArea(const FDynamicMeshUVOverlay& UVOverlay, const TArray<int32>& Triangles)
	{
		double Area = 0.0;
		for (int32 TriangleID : Triangles)
		{
			FVector2f A, B, C;
			UVOverlay.GetTriElements(TriangleID, A, B, C);
			Area += 0.5 * FMath::Abs(FVector2f::CrossProduct(B - A, C - A));
		}
		return Area;
	}

	// Patch-based UVs for one region, computed on a copy of its triangles
	struct FRegionPatchUVs
	{
		bool bValid = false;
		// Indices into ElementUVs for each region triangle
		TArray<FIndex3i> TriangleElements;
		TArray<FVector2f> ElementUVs;
	};

	FRegionPatchUVs ComputeRegionPatchUVs(const FDynamicMesh3& Mesh, const TArray<int32>& RegionTris, const FPatchBasedMeshUVGenerator& PatchSettings)
	{
		FRegionPatchUVs Result;
		FDynamicMesh3 Submesh;
		TMap<int32, int32> MeshToSubmeshVertex;
		for (int32 TriangleID : RegionTris)
		{
			const FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
			FIndex3i SubTriangle;
			for (int32 SubIdx = 0; SubIdx < 3; ++SubIdx)
			{
				if (const int32* Found = MeshToSubmeshVertex.Find(Triangle[SubIdx]))
				{
					SubTriangle[SubIdx] = *Found;
				}
				else
				{
					SubTriangle[SubIdx] = Submesh.AppendVertex(Mesh.GetVertex(Triangle[SubIdx]));
					MeshToSubmeshVertex.Add(Triangle[SubIdx], SubTriangle[SubIdx]);
				}
			}
			// Submesh triangle IDs must match the region's triangle order
			if (Submesh.AppendTriangle(SubTriangle) != Result.TriangleElements.Num())
			{
				return Result;
			}
			Result.TriangleElements.Add(FIndex3i::Invalid());
		}

		Submesh.EnableAttributes();
		FDynamicMeshUVOverlay* SubOverlay = Submesh.Attributes()->GetUVLayer(0);
		FPatchBasedMeshUVGenerator Generator = PatchSettings;
		// Group constraint IDs belong to the caller's mesh
		Generator.GroupConstraint = nullptr;
		Generator.bAutoPack = false;
		const FGeometryResult PatchResult = Generator.AutoComputeUVs(Submesh, *SubOverlay);
		// A warning means some patches failed to solve
		if (!PatchResult.HasResult() || !PatchResult.Warnings.IsEmpty())
		{
			return Result;
		}

		TMap<int32, int32> SubElementToIndex;
		for (int32 SubTriangleID = 0; SubTriangleID < Result.TriangleElements.Num(); ++SubTriangleID)
		{
			if (!SubOverlay->IsSetTriangle(SubTriangleID))
			{
				return Result;
			}
			const FIndex3i SubElements = SubOverlay->GetTriangle(SubTriangleID);
			for (int32 SubIdx = 0; SubIdx < 3; ++SubIdx)
			{
				if (const int32* Found = SubElementToIndex.Find(SubElements[SubIdx]))
				{
					Result.TriangleElements[SubTriangleID][SubIdx] = *Found;
				}
				else
				{
					const int32 Index = Result.ElementUVs.Add(SubOverlay->GetElement(SubElements[SubIdx]));
					SubElementToIndex.Add(SubElements[SubIdx], Index);
					Result.TriangleElements[SubTriangleID][SubIdx] = Index;
				}
			}
		}
		Result.bValid = true;
		return Result;
	}
}

TArray<TArray<int32>> FindSelfOverlappingUVIslands(const FDynamicMesh3& Mesh, const FDynamicMeshUVOverlay& UVOverlay, double SampleSpacing)
{
	using namespace UVOverlapRepairLocals;

	TArray<TArray<int32>> Overlapping;
	FStampBuffer Buffer;
	for (TArray<int32>& IslandTris : FindUVIslands(Mesh, UVOverlay))
	{
		if (DoesIslandOverlapItself(UVOverlay, IslandTris, MakeIslandGrid(UVOverlay, IslandTris, SampleSpacing), Buffer))
		{
			Overlapping.Add(MoveTemp(IslandTris));
		}
	}
	return Overlapping;
}

int32 SplitSelfOverlappingUVIslands(FDynamicMesh3& Mesh, FDynamicMeshUVOverlay& UVOverlay, double SampleSpacing)
{
	using namespace UVOverlapRepairLocals;

	TArray<int32> TrianglePart;
	TrianglePart.Init(INDEX_NONE, Mesh.MaxTriangleID());
	int32 NumParts = 0;
	int32 NumIslandsSplit = 0;
	FStampBuffer Buffer;
	TArray<int32> Queue;
	TArray<int32> Cells;
	for (TArray<int32>& IslandTris : FindUVIslands(Mesh, UVOverlay))
	{
		const FIslandGrid Grid = MakeIslandGrid(UVOverlay, IslandTris, SampleSpacing);
		if (!DoesIslandOverlapItself(UVOverlay, IslandTris, Grid, Buffer))
		{
			continue;
		}
		++NumIslandsSplit;

		// Grow each part from the largest unassigned triangle
		IslandTris.Sort([&Mesh](int32 TriangleA, int32 TriangleB) { return Mesh.GetTriArea(TriangleA) > Mesh.GetTriArea(TriangleB); });
		for (int32 SeedTriangleID : IslandTris)
		{
			if (TrianglePart[SeedTriangleID] != INDEX_NONE)
			{
				continue;
			}
			const int32 PartID = NumParts++;
			const uint32 Stamp = Buffer.NextStamp++;
			Queue.Reset();
			Queue.Add(SeedTriangleID);
			for (int32 QueueIdx = 0; QueueIdx < Queue.Num(); ++QueueIdx)
			{
				const int32 TriangleID = Queue[QueueIdx];
				if (TrianglePart[TriangleID] != INDEX_NONE)
				{
					continue;
				}
				FVector2d Corners[3];
				Grid.GetCorners(UVOverlay, TriangleID, Corners);
				Cells.Reset();
				bool bConflict = false;
				RasterizeTriangleCellCenters(Corners[0], Corners[1], Corners[2], Grid.Width, Grid.Height, [&Buffer, &Cells, &bConflict, &Grid, Stamp](int32 X, int32 Y)
				{
					const int32 Cell = Y * Grid.Width + X;
					bConflict = bConflict || Buffer.Stamps[Cell] == Stamp;
					Cells.Add(Cell);
				});
				// Leave a triangle that would overlap the part for a later part
				if (bConflict)
				{
					continue;
				}
				for (const int32 Cell : Cells)
				{
					Buffer.Stamps[Cell] = Stamp;
				}
				TrianglePart[TriangleID] = PartID;
				const FIndex3i NeighborTriangles = Mesh.GetTriNeighbourTris(TriangleID);
				for (int32 SubIdx = 0; SubIdx < 3; ++SubIdx)
				{
					const int32 NeighborID = NeighborTriangles[SubIdx];
					if (NeighborID != IndexConstants::InvalidID && TrianglePart[NeighborID] == INDEX_NONE && UVOverlay.AreTrianglesConnected(TriangleID, NeighborID))
					{
						Queue.Add(NeighborID);
					}
				}
			}
		}
	}

	// Give each part its own copies of its elements
	TMap<FIndex2i, int32> ElementPartToNewElement;
	for (int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		if (TrianglePart[TriangleID] == INDEX_NONE)
		{
			continue;
		}
		const FIndex3i Elements = UVOverlay.GetTriangle(TriangleID);
		FIndex3i NewElements;
		for (int32 SubIdx = 0; SubIdx < 3; ++SubIdx)
		{
			const FIndex2i Key(Elements[SubIdx], TrianglePart[TriangleID]);
			if (const int32* Found = ElementPartToNewElement.Find(Key))
			{
				NewElements[SubIdx] = *Found;
			}
			else
			{
				NewElements[SubIdx] = UVOverlay.AppendElement(UVOverlay.GetElement(Elements[SubIdx]));
				ElementPartToNewElement.Add(Key, NewElements[SubIdx]);
			}
		}
		UVOverlay.SetTriangle(TriangleID, NewElements);
	}
	return NumIslandsSplit;
}

int32 RecomputeUVsOfSelfOverlappingIslands(FDynamicMesh3& Mesh, FDynamicMeshUVOverlay& UVOverlay, double SampleSpacing, const FPatchBasedMeshUVGenerator& PatchSettings, int32 GrowRings)
{
	using namespace UVOverlapRepairLocals;

	TArray<TArray<int32>> Regions = FindSelfOverlappingUVIslands(Mesh, UVOverlay, SampleSpacing);
	if (GrowRings >= 0)
	{
		Regions = FindOverlapRegions(Mesh, UVOverlay, Regions, SampleSpacing, GrowRings);
	}
	TArray<FRegionPatchUVs> PatchUVs;
	PatchUVs.SetNum(Regions.Num());
	ParallelFor(Regions.Num(), [&Mesh, &Regions, &PatchUVs, &PatchSettings](int32 RegionIdx)
	{
		PatchUVs[RegionIdx] = ComputeRegionPatchUVs(Mesh, Regions[RegionIdx], PatchSettings);
	});

	int32 NumRelaidOut = 0;
	TArray<int32> NewElements;
	for (int32 RegionIdx = 0; RegionIdx < Regions.Num(); ++RegionIdx)
	{
		const FRegionPatchUVs& Patch = PatchUVs[RegionIdx];
		const TArray<int32>& RegionTris = Regions[RegionIdx];
		const double OldArea = ComputeUVArea(UVOverlay, RegionTris);
		double NewArea = 0.0;
		for (const FIndex3i& Elements : Patch.TriangleElements)
		{
			NewArea += Patch.bValid ? 0.5 * FMath::Abs(FVector2f::CrossProduct(Patch.ElementUVs[Elements.B] - Patch.ElementUVs[Elements.A], Patch.ElementUVs[Elements.C] - Patch.ElementUVs[Elements.A])) : 0.0;
		}
		const double AreaRatio = OldArea / NewArea;
		if (!Patch.bValid || !(AreaRatio > 0.0) || !FMath::IsFinite(AreaRatio))
		{
			continue;
		}
		const float Scale = float(FMath::Sqrt(AreaRatio));

		NewElements.Reset();
		for (const FVector2f& UV : Patch.ElementUVs)
		{
			NewElements.Add(UVOverlay.AppendElement(UV * Scale));
		}
		for (int32 Idx = 0; Idx < RegionTris.Num(); ++Idx)
		{
			const FIndex3i& Elements = Patch.TriangleElements[Idx];
			UVOverlay.SetTriangle(RegionTris[Idx], FIndex3i(NewElements[Elements.A], NewElements[Elements.B], NewElements[Elements.C]));
		}
		++NumRelaidOut;
	}

	SplitSelfOverlappingUVIslands(Mesh, UVOverlay, SampleSpacing);
	return NumRelaidOut;
}

} // namespace UE::Geometry
