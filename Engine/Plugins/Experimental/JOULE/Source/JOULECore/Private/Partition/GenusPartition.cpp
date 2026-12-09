// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Partition/GenusPartition.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Cuts/GenusCut.h"
#include "JOULECore/Internal/JOULE/Cuts/SeamOpen.h"
#include "JOULECore/Internal/JOULE/Topology/TutteConditioning.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULECore/Internal/JOULE/Mesh/Repair.h"
#include "JOULECore/Internal/JOULE/Mesh/SurfaceVerdict.h"
#include "JOULECore/Internal/JOULE/Topology/Homology.h"
#include "JOULECore/Internal/JOULE/Topology/Tear.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <cstddef>
#include <unordered_map>
#include <utility>
#include <vector>

static constexpr int32 GMaxGenusCutAttempts = 256;
static constexpr int32 GVirtualDupIdStride = 1000000;
static constexpr int32 GBulkGenusAbove = 16;
static constexpr size_t GMinSeamVerts = 3;

struct FConnectedFaceGroup
{
	/** The group's faces */
	std::vector<int32> Faces;
};

struct FGeneratorSides
{
	/** The side of the generator each local face lies on */
	std::vector<int32> Sides;
};

static std::vector<FConnectedFaceGroup> ConnectedFaceGroups(const JOULE::FMesh& Mesh, const std::vector<int32>& Faces)
{
	const int32 NumLocal = static_cast<int32>(Faces.size());

	// Edge -> local face idxs.
	std::unordered_map<uint64, std::vector<int32>> EdgeToFace;
	EdgeToFace.reserve(NumLocal * 3);
	for (int32 LocalFace = 0; LocalFace < NumLocal; ++LocalFace)
	{
		const int32 Tri = Faces[LocalFace];
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			EdgeToFace[JOULE::PackUndirectedEdge(Mesh.F(Tri, Corner), Mesh.F(Tri, (Corner + 1) % 3))].push_back(LocalFace);
		}
	}

	std::vector<int32> Parent(NumLocal);
	for (int32 i = 0; i < NumLocal; ++i)
	{
		Parent[i] = i;
	}

	for (auto& [EdgeKey, Incident] : EdgeToFace)
	{
		for (size_t i = 1; i < Incident.size(); ++i)
		{
			const int32 RootA = JOULE::FindRoot(Parent, Incident[0]);
			const int32 RootB = JOULE::FindRoot(Parent, Incident[i]);
			if (RootA != RootB)
			{
				Parent[RootA] = RootB;
			}
		}
	}

	// Groups in order of their first face
	std::vector<int32> GroupOfRoot(NumLocal, -1);
	std::vector<FConnectedFaceGroup> Out;
	for (int32 LocalFace = 0; LocalFace < NumLocal; ++LocalFace)
	{
		int32& Group = GroupOfRoot[JOULE::FindRoot(Parent, LocalFace)];
		if (Group < 0)
		{
			Group = static_cast<int32>(Out.size());
			Out.emplace_back();
		}

		Out[Group].Faces.push_back(Faces[LocalFace]);
	}

	return Out;
}

static int32 GenusCut(const JOULE::FBuildContext& Ctx, const JOULE::FMesh& Mesh, const std::vector<int32>& Faces,
                      std::vector<int32>& FaceLabel)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::GenusCut);

	const int32 NumLocal = static_cast<int32>(Faces.size());
	FaceLabel.assign(NumLocal, 0);

	if (NumLocal < 3)
	{
		return 0;
	}

	JOULE::FHomologyBasis Basis;
	Basis.BuildAdjacency(Mesh, &Faces, NumLocal);
	const JOULE::FSurfaceCensus Census = JOULE::BuildSurfaceCensus(Mesh, &Faces, NumLocal);
	const int32 Genus = JOULE::GenusOf(Census);

	if (Genus <= 0)
	{
		return Genus;
	}

	if (Genus > Ctx.Config.Partition.GenusCap)
	{
		JOULE_LOG(Display, Partition, "Genus %d > cap %d, skipping handle cut", Genus, Ctx.Config.Partition.GenusCap);
		return Genus;
	}

	Basis.BuildTreesAndGenerators(Mesh, &Faces, NumLocal);
	if (Basis.Homology.empty())
	{
		return Genus;
	}

	// Keep only genus-reducing generators (virtual vertex-duplication test)
	std::vector<FGeneratorSides> GenSides;
	for (uint64 HomologyEdge : Basis.Homology)
	{
		const std::vector<int32> Cycle = Basis.ExtractTreeCycle(HomologyEdge);
		std::vector<int32> Sides = Basis.ClassifyCycleSides(Mesh, &Faces, NumLocal, Cycle);
		const int32 FirstDupId = Mesh.NumVerts() + static_cast<int32>(GenSides.size()) * GVirtualDupIdStride;
		if (JOULE::GenusWithStencil(Mesh, &Faces, NumLocal, Cycle, Sides, FirstDupId) < Genus)
		{
			GenSides.push_back({std::move(Sides)});
		}
	}

	if (GenSides.empty())
	{
		return Genus;
	}

	for (size_t Gen = 0; Gen < GenSides.size(); ++Gen)
	{
		const std::vector<int32>& Sides = GenSides[Gen].Sides;
		for (int32 LocalFace = 0; LocalFace < NumLocal; ++LocalFace)
		{
			const int32 Side = (Sides[LocalFace] >= 0) ? Sides[LocalFace] : 0;
			FaceLabel[LocalFace] |= (Side << Gen);
		}
	}

	return Genus;
}

static int32 FarthestVertexBfs(const JOULE::FMesh& Mesh, int32 Src, std::vector<int32>& OutParent)
{
	OutParent.assign(Mesh.NumVerts(), -2);
	OutParent[Src] = -1;

	std::vector<int32> Queue{Src};
	size_t Head = 0;
	int32 Last = Src;

	while (Head < Queue.size())
	{
		const int32 Vert = Queue[Head++];
		Last = Vert;

		for (int32 Neighbor : Mesh.VNeighbor[Vert])
		{
			if (OutParent[Neighbor] == -2)
			{
				OutParent[Neighbor] = Vert;
				Queue.push_back(Neighbor);
			}
		}
	}

	return Last;
}

static std::vector<int32> SeamPath(const JOULE::FMesh& Mesh)
{
	if (Mesh.NumVerts() < 2 || Mesh.NumFaces() == 0)
	{
		return {};
	}

	// Start on a referenced vertex: a derived mesh can keep unreferenced ones, vertex 0 included
	std::vector<int32> Scratch;
	const int32 A = FarthestVertexBfs(Mesh, Mesh.F(0, 0), Scratch);
	std::vector<int32> Parent;
	const int32 B = FarthestVertexBfs(Mesh, A, Parent);

	std::vector<int32> Path;
	for (int32 Vert = B; Vert != -1; Vert = Parent[Vert])
	{
		Path.push_back(Vert);
	}

	// A slit needs an interior vertex: a tiny piece's diameter can be one edge, so extend by a face's third vertex
	if (Path.size() == GMinSeamVerts - 1)
	{
		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			int32 OnPath = 0;
			int32 Other = -1;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Vert = Mesh.F(Tri, Corner);
				if (Vert == Path[0] || Vert == Path[1])
				{
					++OnPath;
				}
				else
				{
					Other = Vert;
				}
			}

			if (OnPath == 2 && Other >= 0)
			{
				Path.push_back(Other);
				break;
			}
		}
	}

	return Path;
}

static std::vector<int32> AllFacesOf(const JOULE::FMesh& Mesh)
{
	std::vector<int32> AllFaces(Mesh.NumFaces());
	for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
	{
		AllFaces[Tri] = Tri;
	}

	return AllFaces;
}

std::vector<JOULE::FChart> JOULE::PartitionGenusMeshSpace(const FBuildContext& Ctx, const FChart& Chart)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::PartitionCharts);

	const FMesh& Mesh = Chart.Mesh;
	std::vector<FConnectedFaceGroup> Comps = ConnectedFaceGroups(Mesh, AllFacesOf(Mesh));

	// Final per-chart GLOBAL face lists (each edge-connected).
	std::vector<FConnectedFaceGroup> ChartFaces;
	int32 TotalGenus = 0;
	int32 HandleCut  = 0;
	for (const FConnectedFaceGroup& Comp : Comps)
	{
		std::vector<int32> Label;
		const int32 Genus = GenusCut(Ctx, Mesh, Comp.Faces, Label);
		if (Genus > 0)
		{
			TotalGenus += Genus;
		}

		std::unordered_map<int32, std::vector<int32>> ByLabel;
		for (int32 LocalFace = 0; LocalFace < static_cast<int32>(Comp.Faces.size()); ++LocalFace)
		{
			ByLabel[Label[LocalFace]].push_back(Comp.Faces[LocalFace]);
		}

		if (ByLabel.size() > 1)
		{
			++HandleCut;
		}

		for (const auto& [SideLabel, LabelFaces] : ByLabel)
		{
			for (FConnectedFaceGroup& Sub : ConnectedFaceGroups(Mesh, LabelFaces))
			{
				ChartFaces.push_back(std::move(Sub));
			}
		}
	}

	std::vector<FChart> Charts;
	int32 Opened = 0;
	for (const FConnectedFaceGroup& ChartGroup : ChartFaces)
	{
		if (ChartGroup.Faces.empty())
		{
			continue;
		}

		FChart Piece;
		if (Chart.Derive(ChartGroup.Faces, Piece) != EMeshFeatures::Ok)
		{
			JOULE_LOG(Warning, Partition, "Chart group with a degenerate rest triangle skipped (%zu faces)", ChartGroup.Faces.size());
			continue;
		}

		// Closed -> slit open along a long seam path (real boundary, not a pinhole).
		if (!AnyBoundaryEdge(Piece.Mesh))
		{
			const std::vector<int32> Seam = SeamPath(Piece.Mesh);
			if (Seam.size() >= GMinSeamVerts)
			{
				CutOpenAlongPath(Piece, Seam);
				++Opened;
			}
		}

		Charts.push_back(std::move(Piece));
	}

	JOULE_LOG(Display, Partition, "%zu component(s), total genus %d, %d handle-cut, %d seam-opened -> %zu charts",
	         Comps.size(), TotalGenus, HandleCut, Opened, Charts.size());

	return Charts;
}

bool JOULE::PartitionGenusSharedSpace(const FBuildContext& Ctx, FChart& Chart, FVizSink* Sink)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::ReduceToDiskOnGrid);

	// After some thinking I've decided to order it as: Open -> Cut -> Seam.
	// The trouble with opening the mesh after either two is that they prioritize the shortest walk,
	// for an opening this may result in near ill-conditioning for Tutte and its H.

	FMesh& Mesh = Chart.Mesh;
	int32 GenusGuard = 0;
	int32 GridCut    = 0;

	// Open the mesh if needed
	if (!AnyBoundaryEdge(Mesh))
	{
		GridSeamOpen(Ctx, Chart, Sink);

		// Arrangement could not open it? Slit in mesh space
		if (!AnyBoundaryEdge(Mesh))
		{
			const std::vector<int32> Seam = SeamPath(Mesh);
			if (Seam.size() >= GMinSeamVerts)
			{
				CutOpenAlongPath(Chart, Seam);
			}

			JOULE_LOG(Display, RecutOpen, "Mesh-space slit: %d verts / %d faces, seam %d verts -> %hs", Mesh.NumVerts(), Mesh.NumFaces(),
			          static_cast<int32>(Seam.size()), AnyBoundaryEdge(Mesh) ? "opened" : "still closed");
		}

		JOULE_LOG(Display, RecutOpen, "Genus %d: %hs", GenusOf(Mesh),
		          AnyBoundaryEdge(Mesh) ? "opened" : "FAILED (still closed, falling through to cuts)");
	}
	else
	{
		JOULE_LOG(Display, RecutOpen, "Genus %d: %hs", GenusOf(Mesh), "already has boundary -> skip");
	}

	JOULE_LOG(Display, RecutCut, "Genus %d: %hs", GenusOf(Mesh), GenusOf(Mesh) > 0 ? "reducing handles" : "nothing to cut -> skip");

	// Keep cutting until we reach a genus of 0, i.e., no handles
	const double ShortLimit = Ctx.Config.Partition.MeshHandleMaxCells * SolveEntryFrameOf(Ctx, Chart).CellWidth;
	bool bMergedForHandles = false;
	bool bBulkProgress = false;
	bool bShortProgress = false;
	while (GenusOf(Mesh) > 0 && GenusGuard++ < GMaxGenusCutAttempts)
	{
		// Many handles, or bulk cuts still paying off: one cut graph in mesh space, a handle per round would take a full basis each
		if (GenusOf(Mesh) > GBulkGenusAbove || bBulkProgress)
		{
			const std::vector<FHandleCycle> AllLoops = FindGenusReducingLoopsSorted(Mesh);
			bBulkProgress = BulkMeshGenusCut(Ctx, Chart, AllLoops);
			if (bBulkProgress)
			{
				GridCut += static_cast<int32>(AllLoops.size());
				continue;
			}
		}

		// Rank the loops and build the ledger alongside, unless the last cut was short and the next likely is too
		std::vector<FHandleCycle> Loops;
		FGenusLedgerPrep Prep;
		if (bShortProgress)
		{
			Loops = FindGenusReducingLoopsSorted(Mesh);
		}

		else
		{
			ParallelFor(2, [&](int32 Task)
			{
				if (Task == 0)
				{
					Loops = FindGenusReducingLoopsSorted(Mesh);
				}
				else
				{
					Prep = PrepareGenusLedger(Ctx, Chart, Sink);
				}
			});
		}

		// Stalled with several boundary loops? Merge them once, on one loop every basis loop is a handle
		if (Loops.empty() && !bMergedForHandles && BoundaryLoopCount(Mesh) > 1)
		{
			bMergedForHandles = true;
			GridSeamOpen(Ctx, Chart, Sink);
			continue;
		}

		if (Loops.empty())
		{
			break;
		}

		// A handle a few finest cells across is cut in mesh space on its shortest loop: the field loses little, the cut stays local
		bShortProgress = ShortMeshGenusCut(Ctx, Chart, Loops, ShortLimit);
		if (bShortProgress)
		{
			++GridCut;
			continue;
		}

		if (!Prep.bPrepared)
		{
			Prep = PrepareGenusLedger(Ctx, Chart, Sink);
		}

		// Try to cut
		const int32 Committed = GridGenusCut(Ctx, Chart, Loops, Prep, Sink);
		if (Committed == 0 && BulkMeshGenusCut(Ctx, Chart, Loops))
		{
			GridCut += static_cast<int32>(Loops.size());
			continue;
		}

		if (Committed == 0 && !bMergedForHandles && BoundaryLoopCount(Mesh) > 1)
		{
			bMergedForHandles = true;
			GridSeamOpen(Ctx, Chart, Sink);
			continue;
		}

		if (Committed == 0)
		{
			JOULE_LOG(Display, GenusGrid, "No candidate committed on the arrangement -> component left at genus %d", GenusOf(Mesh));
			break;
		}

		GridCut += Committed;
	}

	JOULE_LOG(Display, RecutCut, "Genus %d: %d cut(s) committed", GenusOf(Mesh), GridCut);

	// Interior loops either stay as holes the solve scaffold-fills, or are seamed out to a single boundary loop
	const bool bSeamHoles = Ctx.Config.Partition.bSeamHolesToBoundary;
	bool bSeam = true;
	if (bSeamHoles)
	{
		JOULE_LOG(Display, RecutSeam, "Genus %d: merging boundary loops", GenusOf(Mesh));
		bSeam = GridSeamOpen(Ctx, Chart, Sink);
	}

	if (const int32 PinchSplit = MakeManifold(Mesh, Chart.Topology); PinchSplit > 0)
	{
		JOULE_LOG(Display, SeamOpen, "Pinch-split: %d junction vert(s) -> pinch-free boundary", PinchSplit);
	}

	// Must be planar at this point, and a disk when the holes were seamed out
	const bool bDisk = bSeamHoles ? SurfaceVerdict(Mesh).IsDiskStrict() : IsPlanarChart(Mesh);
	JOULE_LOG(Display, GenusGrid, "%d grid-cut, %d boundary loop(s)%hs -> %hs %hs (genus %d)",
	          GridCut, BoundaryLoopCount(Mesh), bSeamHoles ? (bSeam ? ", seam-open ok" : ", seam-open incomplete") : "",
	          bSeamHoles ? "disk" : "planar", bDisk ? "yes" : "NO", GenusOf(Mesh));

	return bDisk;
}

std::vector<JOULE::FChart> JOULE::PartitionGenus(const FBuildContext& Ctx, const FChart& Chart, FVizSink* Sink)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::PartitionChartsRecut);

	std::vector<FChart> DiskComponents;
	int32 Valid = 0;

	FChart Component;
	if (Chart.Derive(AllFacesOf(Chart.Mesh), Component) != EMeshFeatures::Ok)
	{
		JOULE_LOG(Warning, PartitionGenus, "Component has a degenerate rest triangle -> falling back to bitmask partition");
		return PartitionGenusMeshSpace(Ctx, Chart);
	}

	// Pinches split first: the genus count holds for one piece at a time
	if (const int32 EntrySplit = MakeManifold(Component.Mesh, Component.Topology); EntrySplit > 0)
	{
		JOULE_LOG(Display, SeamOpen, "Entry pinch-split: %d junction vert(s)", EntrySplit);
	}

	std::vector<FChart> Pending;
	if (NumComponents(Component.Mesh) > 1)
	{
		JOULE_LOG(Display, PartitionGenus, "Pinch-split severed the component into %d pieces -> reduce each", NumComponents(Component.Mesh));
		DeriveComponents(Component, Pending);
	}

	else
	{
		Pending.push_back(std::move(Component));
	}

	for (FChart& Piece : Pending)
	{
		// Reduce the connected piece to a planar chart
		if (PartitionGenusSharedSpace(Ctx, Piece, Sink))
		{
			++Valid;
		}

		// If for any reason the reduce severed the mesh, we need to split it into its respective components
		if (NumComponents(Piece.Mesh) > 1)
		{
			JOULE_LOG(Display, PartitionGenus, "Component SEVERED into %d pieces during reduce -> split (forest invariant broke upstream)",
			         NumComponents(Piece.Mesh));

			// Add the components, any missing boundary loops is a failure, nothing we can do
			std::vector<FChart> Severed;
			DeriveComponents(Piece, Severed);
			for (FChart& SeveredPiece : Severed)
			{
				if (BoundaryLoops(SeveredPiece.Mesh).empty())
				{
					JOULE_LOG(Display, PartitionGenus, "Severed piece still CLOSED -> skipped (unopenable)");
					continue;
				}

				DiskComponents.push_back(std::move(SeveredPiece));
			}
		}

		// We cannot represent closed surfaces at this point
		else if (BoundaryLoops(Piece.Mesh).empty())
		{
			JOULE_LOG(Display, PartitionGenus, "Component still CLOSED after reduce -> skipped (unopenable)");
		}

		else
		{
			DiskComponents.push_back(std::move(Piece));
		}
	}

	// TODO: Remove this
	if (DiskComponents.empty())
	{
		JOULE_LOG(Display, PartitionGenus, "Produced no charts -> falling back to bitmask partition");
		return PartitionGenusMeshSpace(Ctx, Chart);
	}

	JOULE_LOG(Display, PartitionGenus, "Single component -> %zu chart(s) (%d planar)",
	         DiskComponents.size(), Valid);

	return DiskComponents;
}
