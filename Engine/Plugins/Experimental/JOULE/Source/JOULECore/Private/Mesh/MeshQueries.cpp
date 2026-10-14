// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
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

int32 JOULE::BoundaryLoopCount(const FMesh& Mesh)
{
	return BoundaryLoopCount(UndirectedEdgeCounts(Mesh));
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

	std::set<int32> Roots;
	for (int32 i = 0; i < Mesh.NumVerts(); ++i)
	{
		Roots.insert(Sets.Find(i));
	}

	return static_cast<int32>(Roots.size());
}

std::vector<JOULE::FBoundaryLoop> JOULE::BoundaryLoops(const FMesh& Mesh)
{
	std::vector<uint64> Directed;
	Directed.reserve(Mesh.Edge2Tri.size());

	for (const auto& [Edge, Tri] : Mesh.Edge2Tri)
	{
		Directed.push_back(PackDirectedEdge(Edge.U, Edge.V));
	}

	std::map<int32, int32> NextVert;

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
	std::set<int32> Visited;

	for (const auto& [Start, Next] : NextVert)
	{
		if (Visited.count(Start))
		{
			continue;
		}

		std::vector<int32> Loop{Start};
		Visited.insert(Start);

		int32 Cur = NextVert[Start];
		while (Cur != Start && NextVert.count(Cur) && !Visited.count(Cur))
		{
			Loop.push_back(Cur);
			Visited.insert(Cur);
			Cur = NextVert[Cur];
		}

		Loops.push_back({std::move(Loop)});
	}

	return Loops;
}

bool JOULE::IsManifoldBoundary(const FMesh& Mesh)
{
	std::map<int32, int32> OutgoingCount;

	for (const auto& [Edge, Tri] : Mesh.Edge2Tri)
	{
		if (!Mesh.Edge2Tri.count({Edge.V, Edge.U}))
		{
			++OutgoingCount[Edge.U];
		}
	}

	for (const auto& [Vert, Outgoing] : OutgoingCount)
	{
		if (Outgoing > 1)
		{
			return false;
		}
	}

	return true;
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
	return GenusOf(BuildSurfaceCensus(Mesh));
}

int32 JOULE::UndirectedGenusOf(const FMesh& Mesh, bool* bOutManifold)
{
	const FSurfaceCensus Census = BuildSurfaceCensus(Mesh);

	if (bOutManifold)
	{
		*bOutManifold = true;

		// Validate it's 2-manifold
		for (const auto& [Edge, FaceCount] : Census.EdgeFaceCount)
		{
			if (FaceCount > 2)
			{
				*bOutManifold = false;
				break;
			}
		}
	}

	return (2 * NumComponents(Mesh) - Census.Chi() - BoundaryLoopCount(Census.EdgeFaceCount)) / 2;
}
