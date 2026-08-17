// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"

#include <map>
#include <set>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	inline uint64 PackDirectedEdge(int32 U, int32 V)
	{
		return (static_cast<uint64>(static_cast<uint32>(U)) << 32) | static_cast<uint32>(V);
	}

	inline std::unordered_map<uint64, int32> UndirectedEdgeCounts(const FMesh& Mesh)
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

	inline bool AnyBoundaryEdge(const FMesh& Mesh)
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

	inline int32 BoundaryLoopCount(const std::unordered_map<uint64, int32>& EdgeFaceCount,
	                               std::map<int32, int32>* OutLabel = nullptr)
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

	inline int32 BoundaryLoopCount(const FMesh& Mesh)
	{
		return BoundaryLoopCount(UndirectedEdgeCounts(Mesh));
	}

	inline double RestBoundaryLen(const FMesh& Mesh)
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

	inline int32 FindComponentRoot(std::vector<int32>& Parents, int32 Vert)
	{
		while (Parents[Vert] != Vert)
		{
			Parents[Vert] = Parents[Parents[Vert]];
			Vert = Parents[Vert];
		}

		return Vert;
	}

	inline int32 NumComponents(const FMesh& Mesh)
	{
		std::vector<int32> Parents(Mesh.NumVerts());
		for (int32 i = 0; i < Mesh.NumVerts(); ++i)
		{
			Parents[i] = i;
		}

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			const int32 VertA = Mesh.F(Tri, 0);
			const int32 VertB = Mesh.F(Tri, 1);
			const int32 VertC = Mesh.F(Tri, 2);

			// Unioning (a,b) and (b,c) already connects all three corners.
			for (const FEdge& Edge : {FEdge{VertA, VertB}, FEdge{VertB, VertC}})
			{
				const int32 RootU = FindComponentRoot(Parents, Edge.U);
				const int32 RootV = FindComponentRoot(Parents, Edge.V);
				if (RootU != RootV)
				{
					Parents[RootU] = RootV;
				}
			}
		}

		std::set<int32> Roots;
		for (int32 i = 0; i < Mesh.NumVerts(); ++i)
		{
			Roots.insert(FindComponentRoot(Parents, i));
		}

		return static_cast<int32>(Roots.size());
	}

	struct FBoundaryLoop
	{
		std::vector<int32> Verts;
	};

	/** Boundary loops (cycle-guarded) */
	inline std::vector<FBoundaryLoop> BoundaryLoops(const FMesh& Mesh)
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

	inline bool IsManifoldBoundary(const FMesh& Mesh)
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
}
