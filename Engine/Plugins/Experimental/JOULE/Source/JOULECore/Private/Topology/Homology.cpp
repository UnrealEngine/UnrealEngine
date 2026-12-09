// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Topology/Homology.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/ParallelSort.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cstddef>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace JOULE
{
	static int32 FindCapRoot(std::unordered_map<int32, int32>& Parent, int32 Vert)
	{
		while (Parent[Vert] != Vert)
		{
			Parent[Vert] = Parent[Parent[Vert]];
			Vert = Parent[Vert];
		}

		return Vert;
	}

	int32 FHomologyBasis::EdgeIndex(uint64 Edge) const
	{
		const auto It = std::lower_bound(Edges.begin(), Edges.end(), Edge);

		return It != Edges.end() && *It == Edge ? static_cast<int32>(It - Edges.begin()) : -1;
	}

	void FHomologyBasis::BuildAdjacency(const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal)
	{
		const int32 NumV = Mesh.NumVerts();

		// Undirected edge and local face per corner, grouped by edge in face order
		std::vector<FEdgeFaceSlot> Slots(3 * static_cast<size_t>(NumLocal));
		for (int32 LocalFace = 0; LocalFace < NumLocal; ++LocalFace)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 A = FaceVert(Mesh, Faces, LocalFace, Corner);
				const int32 B = FaceVert(Mesh, Faces, LocalFace, (Corner + 1) % 3);
				Slots[3 * LocalFace + Corner] = {PackUndirectedEdge(A, B), LocalFace};
			}
		}

		ParallelSort(Slots);
		Slots.erase(std::unique(Slots.begin(), Slots.end()), Slots.end());

		Edges.clear();
		EdgeFaceStart.clear();
		EdgeFaces.resize(Slots.size());
		for (size_t i = 0; i < Slots.size(); ++i)
		{
			if (i == 0 || Slots[i].Edge != Slots[i - 1].Edge)
			{
				Edges.push_back(Slots[i].Edge);
				EdgeFaceStart.push_back(static_cast<int32>(i));
			}

			EdgeFaces[i] = Slots[i].Face;
		}

		EdgeFaceStart.push_back(static_cast<int32>(Slots.size()));

		// Neighbours per vertex, sorted
		AdjStart.assign(NumV + 1, 0);
		for (const uint64 Edge : Edges)
		{
			++AdjStart[UnpackEdgeLo(Edge) + 1];
			++AdjStart[UnpackEdgeHi(Edge) + 1];
		}

		for (int32 Vert = 0; Vert < NumV; ++Vert)
		{
			AdjStart[Vert + 1] += AdjStart[Vert];
		}

		Adj.resize(AdjStart[NumV]);
		std::vector<int32> Cursor(AdjStart.begin(), AdjStart.end() - 1);
		for (const uint64 Edge : Edges)
		{
			Adj[Cursor[UnpackEdgeLo(Edge)]++] = UnpackEdgeHi(Edge);
			Adj[Cursor[UnpackEdgeHi(Edge)]++] = UnpackEdgeLo(Edge);
		}

		for (int32 Vert = 0; Vert < NumV; ++Vert)
		{
			std::sort(Adj.begin() + AdjStart[Vert], Adj.begin() + AdjStart[Vert + 1]);
		}
	}

	void FHomologyBasis::BuildTreesAndGenerators(const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal)
	{
		const int32 EdgeCount = static_cast<int32>(Edges.size());

		// Each boundary loop is capped by a virtual dual node, so the leftover edges are the 2g handle generators of
		// the closed surface; without caps the boundary takes b - 1 of them and drops handles at random
		std::unordered_map<int32, int32> CapParent;
		for (int32 Index = 0; Index < EdgeCount; ++Index)
		{
			if (EdgeFaceStart[Index + 1] - EdgeFaceStart[Index] == 1)
			{
				CapParent.emplace(UnpackEdgeLo(Edges[Index]), UnpackEdgeLo(Edges[Index]));
				CapParent.emplace(UnpackEdgeHi(Edges[Index]), UnpackEdgeHi(Edges[Index]));
			}
		}

		for (int32 Index = 0; Index < EdgeCount; ++Index)
		{
			if (EdgeFaceStart[Index + 1] - EdgeFaceStart[Index] == 1)
			{
				const int32 RootA = FindCapRoot(CapParent, UnpackEdgeLo(Edges[Index]));
				const int32 RootB = FindCapRoot(CapParent, UnpackEdgeHi(Edges[Index]));
				CapParent[RootA] = RootB;
			}
		}

		std::unordered_map<int32, int32> CapOfRoot;
		for (const auto& Entry : CapParent)
		{
			CapOfRoot.emplace(FindCapRoot(CapParent, Entry.first), NumLocal + static_cast<int32>(CapOfRoot.size()));
		}

		const int32 NumNodes = NumLocal + static_cast<int32>(CapOfRoot.size());
		std::vector<std::vector<FDualArc>> FaceAdj(NumNodes);
		for (int32 Index = 0; Index < EdgeCount; ++Index)
		{
			if (EdgeFaceStart[Index + 1] - EdgeFaceStart[Index] == 2)
			{
				const int32 FaceA = EdgeFaces[EdgeFaceStart[Index]];
				const int32 FaceB = EdgeFaces[EdgeFaceStart[Index] + 1];
				FaceAdj[FaceA].push_back({FaceB, Edges[Index]});
				FaceAdj[FaceB].push_back({FaceA, Edges[Index]});
			}
			else if (EdgeFaceStart[Index + 1] - EdgeFaceStart[Index] == 1)
			{
				const int32 Face = EdgeFaces[EdgeFaceStart[Index]];
				const int32 Cap = CapOfRoot[FindCapRoot(CapParent, UnpackEdgeLo(Edges[Index]))];
				FaceAdj[Face].push_back({Cap, Edges[Index]});
				FaceAdj[Cap].push_back({Face, Edges[Index]});
			}
		}

		std::vector<int32> FaceDepth(NumNodes, -1);
		FaceDepth[0] = 0;

		std::vector<int32> FaceQueue{0};
		size_t FaceHead = 0;

		// Build the co-tree
		std::vector<char> bCotree(EdgeCount, 0);
		while (FaceHead < FaceQueue.size())
		{
			const int32 Face = FaceQueue[FaceHead++];

			// Append unvisited adj faces
			for (const FDualArc& Arc : FaceAdj[Face])
			{
				if (FaceDepth[Arc.Face] == -1)
				{
					FaceDepth[Arc.Face] = FaceDepth[Face] + 1;

					bCotree[EdgeIndex(Arc.Edge)] = 1;
					FaceQueue.push_back(Arc.Face);
				}
			}
		}

		std::vector<char> bPrimal(EdgeCount, 0);

		// Root vertex
		const int32 Start = FaceVert(Mesh, Faces, 0, 0);
		VParent.assign(Mesh.NumVerts(), -1);
		VDepth.assign(Mesh.NumVerts(), -1);
		VDepth[Start] = 0;

		std::vector<int32> VertQueue{Start};

		// Build depth tree
		size_t VertHead = 0;
		while (VertHead < VertQueue.size())
		{
			const int32 Vert = VertQueue[VertHead++];

			// Traverse to all adj vertices
			for (int32 Slot = AdjStart[Vert]; Slot < AdjStart[Vert + 1]; ++Slot)
			{
				const int32 Neighbor = Adj[Slot];

				// Already visited?
				if (VDepth[Neighbor] >= 0)
				{
					continue;
				}

				// No co-tree traversal
				const int32 Index = EdgeIndex(PackUndirectedEdge(Vert, Neighbor));
				if (bCotree[Index])
				{
					continue;
				}

				// Advance depth and mark
				VDepth[Neighbor] = VDepth[Vert] + 1;
				VParent[Neighbor] = Vert;

				bPrimal[Index] = 1;
				VertQueue.push_back(Neighbor);
			}
		}

		// Finally, discover the generators
		for (int32 Index = 0; Index < EdgeCount; ++Index)
		{
			// Must not be tracked in either
			if (bPrimal[Index] || bCotree[Index])
			{
				continue;
			}

			// Non-manifold edges carry no cycle; a boundary edge may close a handle loop when the tree skips several of its loop's edges
			if (EdgeFaceStart[Index + 1] - EdgeFaceStart[Index] > 2)
			{
				continue;
			}

			// Must be reachable
			const uint64 E = Edges[Index];
			if (VDepth[UnpackEdgeLo(E)] < 0 || VDepth[UnpackEdgeHi(E)] < 0)
			{
				continue;
			}

			// Great!
			Homology.push_back(E);
		}
	}

	std::vector<int32> FHomologyBasis::ExtractTreeCycle(uint64 HomologyEdge)
	{
		int32 A = UnpackEdgeLo(HomologyEdge);
		int32 B = UnpackEdgeHi(HomologyEdge);

		std::vector<int32> PathA;
		std::vector<int32> PathB;

		// Keep traversing from the largest depth backwards
		while (A != B)
		{
			if (VDepth[A] > VDepth[B])
			{
				PathA.push_back(A);
				A = VParent[A];
			}
			else
			{
				PathB.push_back(B);
				B = VParent[B];
			}
		}

		// Reverse, so push root now
		PathA.push_back(A);

		std::vector<int32> Cycle = PathA;

		// Now, connect the midpoint out to B
		for (int32 i = static_cast<int32>(PathB.size()) - 1; i >= 0; --i)
		{
			Cycle.push_back(PathB[i]);
		}

		return Cycle;
	}

	std::vector<int32> FHomologyBasis::ClassifyCycleSides(
	            const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal,
	                const std::vector<int32>& Cycle
	            ) const
	{
		const int32 Size = static_cast<int32>(Cycle.size());

		// To edge collection
		std::vector<char> bCycleEdge(Edges.size(), 0);
		for (int32 i = 0; i < Size; ++i)
		{
			const int32 Index = EdgeIndex(PackUndirectedEdge(Cycle[i], Cycle[(i + 1) % Size]));
			if (Index >= 0)
			{
				bCycleEdge[Index] = 1;
			}
		}

		// TODO: Terrible packing
		// For each face we have a given side, no matter what
		std::vector<int32> Side(NumLocal, -1);

		// Seed the fan at each cycle vertex: outgoing to incoming cycle edge sweeps the left wedge, the rest is right;
		// a flood from both sides alone wraps around a small handle and hands the other side's faces over
		std::unordered_map<uint64, int32> FaceOfDirected;
		std::unordered_map<int32, std::vector<int32>> FacesAt;
		std::unordered_set<int32> OnCycle(Cycle.begin(), Cycle.end());
		for (int32 Face = 0; Face < NumLocal; ++Face)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 A = FaceVert(Mesh, Faces, Face, Corner);
				const int32 B = FaceVert(Mesh, Faces, Face, (Corner + 1) % 3);
				FaceOfDirected[PackDirectedEdge(A, B)] = Face;
				if (OnCycle.count(A))
				{
					FacesAt[A].push_back(Face);
				}
			}
		}

		std::unordered_set<int32> Left;
		for (int32 CycleIdx = 0; CycleIdx < Size; ++CycleIdx)
		{
			const int32 Prev = Cycle[(CycleIdx + Size - 1) % Size];
			const int32 Vert = Cycle[CycleIdx];
			const int32 Next = Cycle[(CycleIdx + 1) % Size];
			const std::vector<int32>& Fan = FacesAt[Vert];

			Left.clear();
			auto Found = FaceOfDirected.find(PackDirectedEdge(Vert, Next));
			for (size_t Step = 0; Found != FaceOfDirected.end() && Step <= Fan.size(); ++Step)
			{
				const int32 Face = Found->second;
				if (!Left.insert(Face).second)
				{
					break;
				}

				int32 Across = -1;
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					if (FaceVert(Mesh, Faces, Face, Corner) == Vert)
					{
						Across = FaceVert(Mesh, Faces, Face, (Corner + 2) % 3);
					}
				}

				if (Across < 0 || Across == Prev)
				{
					break;
				}

				Found = FaceOfDirected.find(PackDirectedEdge(Vert, Across));
			}

			for (const int32 Face : Fan)
			{
				if (Side[Face] == -1)
				{
					Side[Face] = Left.count(Face) ? 0 : 1;
				}
			}
		}

		// Walk the cycle
		for (int32 CycleIdx = 0; CycleIdx < Size; ++CycleIdx)
		{
			const int32 CycleA = Cycle[CycleIdx];
			const int32 CycleB = Cycle[(CycleIdx + 1) % Size];

			// Get face adj
			const int32 Index = EdgeIndex(PackUndirectedEdge(CycleA, CycleB));

			// Ignore non-2-manifold
			if (Index < 0 || EdgeFaceStart[Index + 1] - EdgeFaceStart[Index] != 2)
			{
				continue;
			}

			// Allocate sides
			for (int32 Slot = EdgeFaceStart[Index]; Slot < EdgeFaceStart[Index + 1]; ++Slot)
			{
				const int32 Face = EdgeFaces[Slot];
				if (Side[Face] != -1)
				{
					continue;
				}

				int32 IdxA = -1;
				int32 IdxB = -1;

				// Classify which two tri-local indices are on the cycle
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					if (FaceVert(Mesh, Faces, Face, Corner) == CycleA)
					{
						IdxA = Corner;
					}

					if (FaceVert(Mesh, Faces, Face, Corner) == CycleB)
					{
						IdxB = Corner;
					}
				}

				// If not both (will hit this on co-incident), ignore
				if (IdxA == -1 || IdxB == -1)
				{
					continue;
				}

				// With consistent winding this is a faithful way to check directionality
				// However, it's nasty to debug!
				Side[Face] = ((IdxA + 1) % 3 == IdxB) ? 0 : 1;
			}
		}

		std::vector<std::vector<int32>> FaceAdj(NumLocal);

		// Build non-cycle face adj
		for (int32 Index = 0; Index < static_cast<int32>(Edges.size()); ++Index)
		{
			if (bCycleEdge[Index] || EdgeFaceStart[Index + 1] - EdgeFaceStart[Index] != 2)
			{
				continue;
			}

			const int32 FaceA = EdgeFaces[EdgeFaceStart[Index]];
			const int32 FaceB = EdgeFaces[EdgeFaceStart[Index] + 1];
			FaceAdj[FaceA].push_back(FaceB);
			FaceAdj[FaceB].push_back(FaceA);
		}

		// Build cycle edge queue
		std::vector<int32> Queue;
		for (int32 Face = 0; Face < NumLocal; ++Face)
		{
			if (Side[Face] != -1)
			{
				Queue.push_back(Face);
			}
		}

		// Classify adj faces too
		size_t Head = 0;
		while (Head < Queue.size())
		{
			const int32 Face = Queue[Head++];

			for (int32 Neighbor : FaceAdj[Face])
			{
				if (Side[Neighbor] == -1)
				{
					Side[Neighbor] = Side[Face];
					Queue.push_back(Neighbor);
				}
			}
		}

		return Side;
	}

	int32 GenusWithStencil(
	const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal,
	const std::vector<int32>& Cycle, const std::vector<int32>& Sides, int32 FirstDupId
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GenusAfterVirtualDup);

		std::unordered_map<int32, int32> Dup;
		int32 NextVert = FirstDupId;

		// Allocate new vertices for the handle along its stencil (only need one side)
		for (int32 Vert : Cycle)
		{
			Dup[Vert] = NextVert++;
		}

		FSurfaceCensus Census;
		for (int32 LocalFace = 0; LocalFace < NumLocal; ++LocalFace)
		{
			int32 V0 = FaceVert(Mesh, Faces, LocalFace, 0);
			int32 V1 = FaceVert(Mesh, Faces, LocalFace, 1);
			int32 V2 = FaceVert(Mesh, Faces, LocalFace, 2);

			// Is this on the RHS of the handle?
			if (Sides[LocalFace] == 1)
			{
				// Find stencil vertices, replace as is
				if (const auto D0 = Dup.find(V0); D0 != Dup.end())
				{
					V0 = D0->second;
				}

				if (const auto D1 = Dup.find(V1); D1 != Dup.end())
				{
					V1 = D1->second;
				}

				if (const auto D2 = Dup.find(V2); D2 != Dup.end())
				{
					V2 = D2->second;
				}
			}

			Census.EdgeFaceCount[PackUndirectedEdge(V0, V1)]++;
			Census.EdgeFaceCount[PackUndirectedEdge(V1, V2)]++;
			Census.EdgeFaceCount[PackUndirectedEdge(V2, V0)]++;

			Census.Vertices.insert(V0);
			Census.Vertices.insert(V1);
			Census.Vertices.insert(V2);

			Census.NumFaces++;
		}

		return GenusOf(Census);
	}

	std::vector<FHandleCycle> FindGenusReducingLoopsSorted(const FMesh& Mesh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FindGenusReducingLoopsSorted);

		std::vector<FHandleCycle> Out;
		const int32 NumFaces = Mesh.NumFaces();
		if (NumFaces < 3)
		{
			return Out;
		}

		// Fine already?
		const int32 Genus = GenusOf(Mesh);
		if (Genus <= 0)
		{
			return Out;
		}

		// Analyze the mesh
		FHomologyBasis Basis;
		Basis.BuildAdjacency(Mesh, nullptr, NumFaces);
		Basis.BuildTreesAndGenerators(Mesh, nullptr, NumFaces);

		// Fine already?
		if (Basis.Homology.empty())
		{
			return Out;
		}

		// Virtual duplicate ids start past the largest referenced vertex id.
		int32 FirstDupId = 0;
		for (int32 Tri = 0; Tri < NumFaces; ++Tri)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				FirstDupId = std::max(FirstDupId, Mesh.F(Tri, Corner));
			}
		}

		FirstDupId++;

		const int32 CycleCount = static_cast<int32>(Basis.Homology.size());
		std::vector<std::vector<int32>> Cycles(CycleCount);
		for (int32 i = 0; i < CycleCount; ++i)
		{
			Cycles[i] = Basis.ExtractTreeCycle(Basis.Homology[i]);
		}

		// Will this actually reduce genus? Each cycle is tested on its own; with one boundary loop every generator does
		std::vector<char> bReduces(CycleCount, 0);
		const bool bSingleLoop = BoundaryLoopCount(Mesh) == 1;
		ParallelFor(CycleCount, [&](int32 i)
		{
			if (bSingleLoop)
			{
				bReduces[i] = 1;
				return;
			}

			const std::vector<int32> Sides = Basis.ClassifyCycleSides(Mesh, nullptr, NumFaces, Cycles[i]);
			bReduces[i] = GenusWithStencil(Mesh, nullptr, NumFaces, Cycles[i], Sides, FirstDupId) < Genus ? 1 : 0;
		});

		for (int32 i = 0; i < CycleCount; ++i)
		{
			if (bReduces[i])
			{
				Out.push_back({std::move(Cycles[i])});
			}
		}

		// Sort by size, smallest first
		std::stable_sort(Out.begin(), Out.end(), [](const FHandleCycle& A, const FHandleCycle& B)
		{
			return A.Verts.size() < B.Verts.size();
		});

		return Out;
	}
}
