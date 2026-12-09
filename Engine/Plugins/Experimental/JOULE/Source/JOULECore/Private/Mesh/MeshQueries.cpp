// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/ParallelSort.h"
#include "JOULECore/Internal/JOULE/Core/UnionFind.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

bool JOULE::FSurfaceCensus::AnyBoundary() const
{
	for (const auto& [Edge, Count] : EdgeFaceCount)
	{
		if (Count == 1)
		{
			return true;
		}
	}

	return false;
}

std::unordered_map<uint64, int32> JOULE::UndirectedEdgeCounts(const FMesh& Mesh)
{
	std::unordered_map<uint64, int32> EdgeCount;

	for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 A = Mesh.F(Tri, Corner);
			const int32 B = Mesh.F(Tri, (Corner + 1) % 3);
			++EdgeCount[PackUndirectedEdge(A, B)];
		}
	}

	return EdgeCount;
}

bool JOULE::AnyBoundaryEdge(const FMesh& Mesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AnyBoundaryEdge);

	for (const auto& [Edge, FaceCount] : UndirectedEdgeCounts(Mesh))
	{
		if (FaceCount == 1)
		{
			return true;
		}
	}

	return false;
}

int32 JOULE::BoundaryLoopCount(const std::unordered_map<uint64, int32>& EdgeFaceCount, std::map<int32, int32>* OutLabel)
{
	// Adjacency over boundary edges only
	std::map<int32, std::vector<int32>> BAdj;
	for (const auto& [Edge, FaceCount] : EdgeFaceCount)
	{
		if (FaceCount == 1)
		{
			const int32 A = UnpackEdgeLo(Edge);
			const int32 B = UnpackEdgeHi(Edge);
			BAdj[A].push_back(B);
			BAdj[B].push_back(A);
		}
	}

	if (OutLabel)
	{
		OutLabel->clear();
	}

	// Flood each boundary component
	std::set<int32> Seen;
	int32 Loops = 0;
	for (const auto& [Vert, Neighbors] : BAdj)
	{
		if (Seen.count(Vert))
		{
			continue;
		}

		const int32 Comp = Loops++;
		std::vector<int32> Stack{Vert};
		Seen.insert(Vert);

		if (OutLabel)
		{
			(*OutLabel)[Vert] = Comp;
		}

		while (!Stack.empty())
		{
			const int32 W = Stack.back();
			Stack.pop_back();

			for (int32 Nb : BAdj[W])
			{
				if (Seen.insert(Nb).second)
				{
					if (OutLabel)
					{
						(*OutLabel)[Nb] = Comp;
					}

					Stack.push_back(Nb);
				}
			}
		}
	}

	return Loops;
}

static int32 BoundaryUnion(const JOULE::FMesh& Mesh, JOULE::FUnionFind& Loops, std::vector<char>& OnBoundary)
{
	const int32 NumF = Mesh.NumFaces();
	std::vector<uint64> Edges(3 * static_cast<size_t>(NumF));
	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Edges[3 * Tri + Corner] = JOULE::PackUndirectedEdge(Mesh.F(Tri, Corner), Mesh.F(Tri, (Corner + 1) % 3));
		}
	}

	JOULE::ParallelSort(Edges);

	for (size_t Begin = 0; Begin < Edges.size();)
	{
		size_t End = Begin + 1;
		while (End < Edges.size() && Edges[End] == Edges[Begin])
		{
			++End;
		}

		if (End - Begin == 1)
		{
			const int32 Lo = JOULE::UnpackEdgeLo(Edges[Begin]);
			const int32 Hi = JOULE::UnpackEdgeHi(Edges[Begin]);
			Loops.Union(Lo, Hi);
			OnBoundary[Lo] = 1;
			OnBoundary[Hi] = 1;
		}

		Begin = End;
	}

	int32 LoopCount = 0;
	for (int32 Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
	{
		LoopCount += OnBoundary[Vert] && Loops.Find(Vert) == Vert ? 1 : 0;
	}

	return LoopCount;
}

int32 JOULE::BoundaryLoopCount(const FMesh& Mesh)
{
	FUnionFind Loops(Mesh.NumVerts());
	std::vector<char> OnBoundary(Mesh.NumVerts(), 0);

	return BoundaryUnion(Mesh, Loops, OnBoundary);
}

int32 JOULE::BoundaryLoopLabels(const FMesh& Mesh, std::map<int32, int32>& OutLabel)
{
	FUnionFind Loops(Mesh.NumVerts());
	std::vector<char> OnBoundary(Mesh.NumVerts(), 0);
	const int32 LoopCount = BoundaryUnion(Mesh, Loops, OnBoundary);

	// A component takes the next label at its lowest vertex
	OutLabel.clear();
	std::vector<int32> LabelOfRoot(Mesh.NumVerts(), -1);
	int32 NextLabel = 0;
	for (int32 Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
	{
		if (!OnBoundary[Vert])
		{
			continue;
		}

		int32& Label = LabelOfRoot[Loops.Find(Vert)];
		if (Label < 0)
		{
			Label = NextLabel++;
		}

		OutLabel.emplace_hint(OutLabel.end(), Vert, Label);
	}

	return LoopCount;
}

double JOULE::RestBoundaryLen(const FMesh& Mesh)
{
	std::unordered_map<uint64, int32> UseCount = UndirectedEdgeCounts(Mesh);

	// A boundary edge occupies exactly one (Tri, Corner) slot, so it is counted once.
	double Length = 0.0;
	for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 A = Mesh.F(Tri, Corner);
			const int32 B = Mesh.F(Tri, (Corner + 1) % 3);
			if (UseCount[PackUndirectedEdge(A, B)] == 1)
			{
				Length += (Mesh.VRest.row(A) - Mesh.VRest.row(B)).norm();
			}
		}
	}

	return Length;
}

int32 JOULE::NumComponents(const FMesh& Mesh)
{
	FUnionFind Sets(Mesh.NumVerts());

	for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
	{
		// Unioning (a,b) and (b,c) already connects all three corners.
		Sets.Union(Mesh.F(Tri, 0), Mesh.F(Tri, 1));
		Sets.Union(Mesh.F(Tri, 1), Mesh.F(Tri, 2));
	}

	int32 RootCount = 0;
	for (int32 i = 0; i < Mesh.NumVerts(); ++i)
	{
		RootCount += Sets.Find(i) == i ? 1 : 0;
	}

	return RootCount;
}

std::vector<JOULE::FBoundaryLoop> JOULE::BoundaryLoops(const FMesh& Mesh)
{
	std::vector<uint64> Directed;
	Directed.reserve(Mesh.Edge2Tri.size());

	for (const auto& [Edge, Tri] : Mesh.Edge2Tri)
	{
		Directed.push_back(PackDirectedEdge(Edge.U, Edge.V));
	}

	// Boundary successor per vertex; the last boundary edge out of a vertex wins
	std::vector<int32> NextVert(Mesh.NumVerts(), -1);
	for (const auto& [Edge, Tri] : Mesh.Edge2Tri)
	{
		const int32 VertU = Edge.U;
		const int32 VertV = Edge.V;
		const uint64 Reverse = PackDirectedEdge(VertV, VertU);
		if (!std::binary_search(Directed.begin(), Directed.end(), Reverse))
		{
			NextVert[VertU] = VertV;
		}
	}

	std::vector<FBoundaryLoop> Loops;
	std::vector<char> Visited(Mesh.NumVerts(), 0);

	for (int32 Start = 0; Start < Mesh.NumVerts(); ++Start)
	{
		if (NextVert[Start] < 0 || Visited[Start])
		{
			continue;
		}

		std::vector<int32> Loop{Start};
		Visited[Start] = 1;

		int32 Cur = NextVert[Start];
		while (Cur != Start && NextVert[Cur] >= 0 && !Visited[Cur])
		{
			Loop.push_back(Cur);
			Visited[Cur] = 1;
			Cur = NextVert[Cur];
		}

		Loops.push_back({std::move(Loop)});
	}

	return Loops;
}

bool JOULE::IsManifoldBoundary(const FMesh& Mesh)
{
	// A boundary edge leaves a boundary vertex; any other vertex skips the reverse lookup
	std::vector<int32> OutgoingCount(Mesh.NumVerts(), 0);
	const bool bFlags = static_cast<int32>(Mesh.BoundaryVert.size()) == Mesh.NumVerts();
	for (const auto& [Edge, Tri] : Mesh.Edge2Tri)
	{
		if (bFlags && !Mesh.BoundaryVert[Edge.U])
		{
			continue;
		}

		if (!Mesh.Edge2Tri.count({Edge.V, Edge.U}) && ++OutgoingCount[Edge.U] > 1)
		{
			return false;
		}
	}

	return true;
}

bool JOULE::IsPlanarChart(const FMesh& Mesh)
{
	if (Mesh.NumFaces() == 0 || !IsManifoldBoundary(Mesh))
	{
		return false;
	}

	const int32 Loops = static_cast<int32>(BoundaryLoops(Mesh).size());
	if (Loops == 0)
	{
		return false;
	}

	// One component over the vertices the faces use
	FUnionFind Sets(Mesh.NumVerts());
	std::vector<char> Used(Mesh.NumVerts(), 0);
	for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
	{
		Sets.Union(Mesh.F(Tri, 0), Mesh.F(Tri, 1));
		Sets.Union(Mesh.F(Tri, 1), Mesh.F(Tri, 2));
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Used[Mesh.F(Tri, Corner)] = 1;
		}
	}

	int32 Roots = 0;
	for (int32 Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
	{
		Roots += Used[Vert] && Sets.Find(Vert) == Vert ? 1 : 0;
	}

	if (Roots != 1)
	{
		return false;
	}

	// Euler characteristic of a genus zero surface with Loops holes is 2 - Loops
	int64 BoundaryHalfEdges = 0;
	for (const auto& [Edge, Tri] : Mesh.Edge2Tri)
	{
		BoundaryHalfEdges += Mesh.Edge2Tri.count({Edge.V, Edge.U}) ? 0 : 1;
	}

	const int64 Edges = (static_cast<int64>(Mesh.Edge2Tri.size()) + BoundaryHalfEdges) / 2;
	const int64 Chi = std::count(Used.begin(), Used.end(), 1) - Edges + Mesh.NumFaces();

	return Chi + Loops == 2;
}

std::vector<std::array<JOULE::Vec3, 2>> JOULE::BoundaryEdgePositions(const FMesh& Mesh)
{
	std::map<FUEdge, int32> Count;
	for (int32 Face = 0; Face < Mesh.NumFaces(); ++Face)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			++Count[MakeUEdge(Mesh.F(Face, Corner), Mesh.F(Face, (Corner + 1) % 3))];
		}
	}

	std::vector<std::array<Vec3, 2>> Out;
	for (const std::pair<const FUEdge, int32>& Entry : Count)
	{
		if (Entry.second == 1)
		{
			Out.push_back({Mesh.VRest.row(Entry.first.U).transpose(), Mesh.VRest.row(Entry.first.V).transpose()});
		}
	}

	return Out;
}

JOULE::FSurfaceCensus JOULE::BuildSurfaceCensus(const FMesh& Mesh)
{
	FSurfaceCensus Census;
	Census.NumFaces = Mesh.NumFaces();

	for (int32 Tri = 0; Tri < Mesh.NumFaces(); Tri++)
	{
		// Build face counts
		for (int32 Corner = 0; Corner < 3; Corner++)
		{
			Census.EdgeFaceCount[PackUndirectedEdge(
				Mesh.F(Tri, Corner),
				Mesh.F(Tri, (Corner + 1) % 3)
			)]++;
		}

		// Add unique vertices
		Census.Vertices.insert(Mesh.F(Tri, 0));
		Census.Vertices.insert(Mesh.F(Tri, 1));
		Census.Vertices.insert(Mesh.F(Tri, 2));
	}

	return Census;
}

JOULE::FSurfaceCensus JOULE::BuildSurfaceCensus(const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal)
{
	FSurfaceCensus Census;
	Census.NumFaces = NumLocal;

	for (int32 LocalFace = 0; LocalFace < NumLocal; ++LocalFace)
	{
		// Build face counts
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 A = FaceVert(Mesh, Faces, LocalFace, Corner);
			const int32 B = FaceVert(Mesh, Faces, LocalFace, (Corner + 1) % 3);
			Census.EdgeFaceCount[PackUndirectedEdge(A, B)]++;
		}

		// Add unique vertices
		Census.Vertices.insert(FaceVert(Mesh, Faces, LocalFace, 0));
		Census.Vertices.insert(FaceVert(Mesh, Faces, LocalFace, 1));
		Census.Vertices.insert(FaceVert(Mesh, Faces, LocalFace, 2));
	}

	return Census;
}

int32 JOULE::GenusOf(const FSurfaceCensus& Census)
{
	return GenusOf(
		static_cast<int32>(Census.Vertices.size()),
		static_cast<int32>(Census.EdgeFaceCount.size()),
		Census.NumFaces,
		BoundaryLoopCount(Census.EdgeFaceCount)
	);
}

int32 JOULE::GenusOf(const FMesh& Mesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(GenusOf);

	const FUndirectedCounts Counts = CountUndirected(Mesh);

	return GenusOf(Counts.UsedVerts, Counts.Edges, Mesh.NumFaces(), Counts.Loops);
}

JOULE::FUndirectedCounts JOULE::CountUndirected(const FMesh& Mesh)
{
	const int32 NumF = Mesh.NumFaces();
	const int32 NumV = Mesh.NumVerts();

	std::vector<uint64> Edges(3 * static_cast<size_t>(NumF));
	std::vector<char> Used(NumV, 0);
	FUnionFind Comps(NumV);
	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Edges[3 * Tri + Corner] = PackUndirectedEdge(Mesh.F(Tri, Corner), Mesh.F(Tri, (Corner + 1) % 3));
			Used[Mesh.F(Tri, Corner)] = 1;
		}

		Comps.Union(Mesh.F(Tri, 0), Mesh.F(Tri, 1));
		Comps.Union(Mesh.F(Tri, 1), Mesh.F(Tri, 2));
	}

	// Face count per undirected edge; boundary edges chain into loops
	JOULE::ParallelSort(Edges);
	FUnionFind Loops(NumV);
	std::vector<char> OnBoundary(NumV, 0);
	int32 EdgeCount = 0;
	bool bManifold = true;
	for (size_t Begin = 0; Begin < Edges.size();)
	{
		size_t End = Begin + 1;
		while (End < Edges.size() && Edges[End] == Edges[Begin])
		{
			++End;
		}

		++EdgeCount;
		bManifold = bManifold && End - Begin <= 2;
		if (End - Begin == 1)
		{
			const int32 Lo = UnpackEdgeLo(Edges[Begin]);
			const int32 Hi = UnpackEdgeHi(Edges[Begin]);
			Loops.Union(Lo, Hi);
			OnBoundary[Lo] = 1;
			OnBoundary[Hi] = 1;
		}

		Begin = End;
	}

	FUndirectedCounts Counts;
	Counts.Edges = EdgeCount;
	Counts.bManifold = bManifold;
	for (int32 Vert = 0; Vert < NumV; ++Vert)
	{
		Counts.Components += Comps.Find(Vert) == Vert ? 1 : 0;
		Counts.Loops += OnBoundary[Vert] && Loops.Find(Vert) == Vert ? 1 : 0;
		Counts.UsedVerts += Used[Vert];
	}

	return Counts;
}

int32 JOULE::UndirectedGenusOf(const FMesh& Mesh, bool* bOutManifold)
{
	const FUndirectedCounts Counts = CountUndirected(Mesh);
	if (bOutManifold)
	{
		*bOutManifold = Counts.bManifold;
	}

	const int32 Chi = Counts.UsedVerts - Counts.Edges + Mesh.NumFaces();

	return (2 * Counts.Components - Chi - Counts.Loops) / 2;
}
