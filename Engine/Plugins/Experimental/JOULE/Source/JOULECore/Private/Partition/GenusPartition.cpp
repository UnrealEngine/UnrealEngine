// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Partition/GenusPartition.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Cuts/GenusCut.h"
#include "JOULECore/Internal/JOULE/Cuts/SeamOpen.h"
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
#include "HAL/Platform.h"

#include <cstddef>
#include <unordered_map>
#include <utility>
#include <vector>

static constexpr int32 GMaxGenusCutAttempts = 256;
static constexpr int32 GVirtualDupIdStride = 1000000;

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

	std::unordered_map<int32, std::vector<int32>> Groups;
	for (int32 LocalFace = 0; LocalFace < NumLocal; ++LocalFace)
	{
		Groups[JOULE::FindRoot(Parent, LocalFace)].push_back(Faces[LocalFace]);
	}

	std::vector<FConnectedFaceGroup> Out;
	Out.reserve(Groups.size());
	for (auto& [GroupRoot, GroupFaces] : Groups)
	{
		Out.push_back({std::move(GroupFaces)});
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
	if (Mesh.NumVerts() < 2)
	{
		return {};
	}

	std::vector<int32> Scratch;
	const int32 A = FarthestVertexBfs(Mesh, 0, Scratch);
	std::vector<int32> Parent;
	const int32 B = FarthestVertexBfs(Mesh, A, Parent);

	std::vector<int32> Path;
	for (int32 Vert = B; Vert != -1; Vert = Parent[Vert])
	{
		Path.push_back(Vert);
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
			if (Seam.size() >= 2)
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
		JOULE_LOG(Display, RecutOpen, "Genus %d: %hs", GenusOf(Mesh),
		          AnyBoundaryEdge(Mesh) ? "opened" : "FAILED (still closed, falling through to cuts)");
	}
	else
	{
		JOULE_LOG(Display, RecutOpen, "Genus %d: %hs", GenusOf(Mesh), "already has boundary -> skip");
	}

	JOULE_LOG(Display, RecutCut, "Genus %d: %hs", GenusOf(Mesh), GenusOf(Mesh) > 0 ? "reducing handles" : "nothing to cut -> skip");

	// Keep cutting until we reach a genus of 0, i.e., no handles.
	while (GenusOf(Mesh) > 0 && GenusGuard++ < GMaxGenusCutAttempts)
	{
		// Rank and sort the relevant loops
		const std::vector<FHandleCycle> Loops = FindGenusReducingLoopsSorted(Mesh);

		if (Loops.empty())
		{
			break;
		}

		// Try to cut
		// TODO: If failed, keep trying others?
		if (!GridGenusCut(Ctx, Chart, Loops[0].Verts, Sink))
		{
			JOULE_LOG(Display, GenusGrid, "No candidate committed on the arrangement -> component left at genus %d", GenusOf(Mesh));
			break;
		}

		++GridCut;
	}

	JOULE_LOG(Display, RecutCut, "Genus %d: %d cut(s) committed", GenusOf(Mesh), GridCut);
	JOULE_LOG(Display, RecutSeam, "Genus %d: merging boundary loops", GenusOf(Mesh));

	// Now, create the relevant seams so that we end up with a single boundary loop
	const bool bSeam = GridSeamOpen(Ctx, Chart, Sink);

	// Boundary connection can leave some degenerate geometry, try to repair
	if (const int32 PinchSplit = MakeManifold(Mesh, Chart.Topology); PinchSplit > 0)
	{
		JOULE_LOG(Display, SeamOpen, "Pinch-split: %d junction vert(s) -> pinch-free boundary", PinchSplit);
	}

	// Must be disk at this point
	const bool bDisk = SurfaceVerdict(Mesh).IsDiskStrict();
	JOULE_LOG(Display, GenusGrid, "%d grid-cut, seam-open %hs -> disk %hs (genus %d)",
	          GridCut, bSeam ? "ok" : "incomplete", bDisk ? "yes" : "NO", GenusOf(Mesh));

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

	// Reduce the connected component to a disk
	if (PartitionGenusSharedSpace(Ctx, Component, Sink))
	{
		++Valid;
	}

	// If for any reason the reduce severed the mesh, we need to split it into its respective components
	// Valid bijective initialization requires a single boundary loop. Technically we could do multiple,
	// but let's not for now.
	if (NumComponents(Component.Mesh) > 1)
	{
		JOULE_LOG(Display, PartitionGenus, "Component SEVERED into %d pieces during reduce -> split (forest invariant broke upstream)",
		         NumComponents(Component.Mesh));

		// Add the components, any missing boundary loops is a failure, nothing we can do
		std::vector<FChart> Pieces;
		DeriveComponents(Component, Pieces);
		for (FChart& Piece : Pieces)
		{
			if (BoundaryLoops(Piece.Mesh).empty())
			{
				JOULE_LOG(Display, PartitionGenus, "Severed piece still CLOSED -> skipped (unopenable)");
				continue;
			}

			DiskComponents.push_back(std::move(Piece));
		}
	}
	else if (BoundaryLoops(Component.Mesh).empty())
	{
		// We cannot represent closed surfaces at this point
		JOULE_LOG(Display, PartitionGenus, "Component still CLOSED after reduce -> skipped (unopenable)");
	}
	else
	{
		DiskComponents.push_back(std::move(Component));
	}

	// TODO: Remove this
	if (DiskComponents.empty())
	{
		JOULE_LOG(Display, PartitionGenus, "Produced no charts -> falling back to bitmask partition");
		return PartitionGenusMeshSpace(Ctx, Chart);
	}

	JOULE_LOG(Display, PartitionGenus, "Single component -> %zu disk chart(s) (%d/1 pass strict disk gate)",
	         DiskComponents.size(), Valid);

	return DiskComponents;
}
