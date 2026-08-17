// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Topology/SurfaceTopology.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
	struct FDualArc
	{
		/** Local face index on the far side */
		int32 Face;

		/** Packed undirected edge crossed */
		uint64 Edge;
	};

	/** Tree-co/tree for homological operations */
	struct FHomologyBasis
	{
		/** Build all immediate adjacency */
		void BuildAdjacency(const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal)
		{
			for (int32 LocalFace = 0; LocalFace < NumLocal; ++LocalFace)
			{
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 A = FaceVert(Mesh, Faces, LocalFace, Corner);
					const int32 B = FaceVert(Mesh, Faces, LocalFace, (Corner + 1) % 3);

					// Add edge
					const uint64 E = PackUndirectedEdge(A, B);
					AllEdges.insert(E);

					// Add all incidents
					std::vector<int32>& Incident = EdgeToFace[E];
					if (std::find(Incident.begin(), Incident.end(), LocalFace) == Incident.end())
					{
						Incident.push_back(LocalFace);
					}

					VertAdj[A].insert(B);
					VertAdj[B].insert(A);
				}
			}
		}

		/** Build all trees and their find generators */
		void BuildTreesAndGenerators(const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal)
		{
			std::vector<std::vector<FDualArc>> FaceAdj(NumLocal);

			// Collect all 2-manifold edges
			for (const auto& [Edge, IncidentFaces] : EdgeToFace)
			{
				if (IncidentFaces.size() == 2)
				{
					FaceAdj[IncidentFaces[0]].push_back({IncidentFaces[1], Edge});
					FaceAdj[IncidentFaces[1]].push_back({IncidentFaces[0], Edge});
				}
			}

			std::vector<int32> FaceDepth(NumLocal, -1);
			FaceDepth[0] = 0;

			std::vector<int32> FaceQueue{0};
			size_t FaceHead = 0;

			// Build the co-tree
			std::unordered_set<uint64> Cotree;
			while (FaceHead < FaceQueue.size())
			{
				const int32 Face = FaceQueue[FaceHead++];

				// Append unvisited adj faces
				for (const FDualArc& Arc : FaceAdj[Face])
				{
					if (FaceDepth[Arc.Face] == -1)
					{
						FaceDepth[Arc.Face] = FaceDepth[Face] + 1;

						Cotree.insert(Arc.Edge);
						FaceQueue.push_back(Arc.Face);
					}
				}
			}

			std::unordered_set<uint64> Primal;

			// Root vertex
			const int32 Start = FaceVert(Mesh, Faces, 0, 0);
			VParent[Start] = -1;
			VDepth[Start] = 0;

			std::vector<int32> VertQueue{Start};

			// Build depth tree
			size_t VertHead = 0;
			while (VertHead < VertQueue.size())
			{
				const int32 Vert = VertQueue[VertHead++];

				const auto AdjIt = VertAdj.find(Vert);
				if (AdjIt == VertAdj.end())
				{
					continue;
				}

				// Traverse to all adj vertices
				for (int32 Neighbor : AdjIt->second)
				{
					// Already visited?
					if (VDepth.find(Neighbor) != VDepth.end())
					{
						continue;
					}

					// No co-tree traversal
					const uint64 E = PackUndirectedEdge(Vert, Neighbor);
					if (Cotree.find(E) != Cotree.end())
					{
						continue;
					}

					// Advance depth and mark
					VDepth[Neighbor] = VDepth[Vert] + 1;
					VParent[Neighbor] = Vert;

					Primal.insert(E);
					VertQueue.push_back(Neighbor);
				}
			}

			// Finally, discover the generators
			for (uint64 E : AllEdges)
			{
				// Must not be tracked in either
				if (Primal.find(E) != Primal.end() || Cotree.find(E) != Cotree.end())
				{
					continue;
				}

				// If not 2-manifold, ignore (no boundary!)
				const auto FaceIt = EdgeToFace.find(E);
				if (FaceIt == EdgeToFace.end() || FaceIt->second.size() != 2)
				{
					continue;
				}

				// Must be reachable
				if (VDepth.find(UnpackEdgeLo(E)) == VDepth.end() ||
					VDepth.find(UnpackEdgeHi(E)) == VDepth.end())
				{
					continue;
				}

				// Great!
				Homology.push_back(E);
			}
		}

		/** Get the tree for a given homology edge */
		std::vector<int32> ExtractTreeCycle(uint64 HomologyEdge)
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

		/** From a given cycle classify which "side" we're on */
		std::vector<int32> ClassifyCycleSides(
			const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal,
		    const std::vector<int32>& Cycle
		) const
		{
			const int32 Size = static_cast<int32>(Cycle.size());

			// To edge collection
			std::unordered_set<uint64> CycleEdges;
			for (int32 i = 0; i < Size; ++i)
			{
				CycleEdges.insert(PackUndirectedEdge(Cycle[i], Cycle[(i + 1) % Size]));
			}

			// TODO: Terrible packing
			// For each face we have a given side, no matter what
			std::vector<int32> Side(NumLocal, -1);

			// Walk the cycle
			for (int32 CycleIdx = 0; CycleIdx < Size; ++CycleIdx)
			{
				const int32 CycleA = Cycle[CycleIdx];
				const int32 CycleB = Cycle[(CycleIdx + 1) % Size];

				// Get face adj
				const uint64 E = PackUndirectedEdge(CycleA, CycleB);
				const auto FaceIt = EdgeToFace.find(E);

				// Ignore non-2-manifold
				if (FaceIt == EdgeToFace.end() || FaceIt->second.size() != 2)
				{
					continue;
				}

				// Allocate sides
				for (int32 Face : FaceIt->second)
				{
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
			for (const auto& [Edge, IncidentFaces] : EdgeToFace)
			{
				if (CycleEdges.find(Edge) != CycleEdges.end())
				{
					continue;
				}

				if (IncidentFaces.size() == 2)
				{
					FaceAdj[IncidentFaces[0]].push_back(IncidentFaces[1]);
					FaceAdj[IncidentFaces[1]].push_back(IncidentFaces[0]);
				}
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

		/** Every undirected edge seen while building adjacency */
		std::unordered_set<uint64> AllEdges;

		/** Primal-tree parent of each vertex */
		std::unordered_map<int32, int32> VParent;

		/** Primal-tree depth of each vertex */
		std::unordered_map<int32, int32> VDepth;

		/** Association from an undirected edge to the local faces incident on it */
		std::unordered_map<uint64, std::vector<int32>>       EdgeToFace;

		/** Association from a vertex to its adjacent vertices */
		std::unordered_map<int32, std::unordered_set<int32>> VertAdj;

		/** Generators, edges which don't exist in any tree */
		std::vector<uint64> Homology;
	};

	/** Evaluate the genus count with a stencil separator */
	inline int32 GenusWithStencil(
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

	/** One genus-reducing handle cycle, as its vertex loop */
	struct FHandleCycle
	{
		std::vector<int32> Verts;
	};

	/** Find all loops that will reduce the genus count */
	inline std::vector<FHandleCycle> FindGenusReducingLoopsSorted(const FMesh& Mesh)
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

		for (uint64 HomologyEdge : Basis.Homology)
		{
			std::vector<int32> Cycle = Basis.ExtractTreeCycle(HomologyEdge);

			const std::vector<int32> Sides = Basis.ClassifyCycleSides(Mesh, nullptr, NumFaces, Cycle);

			// Will this actually reduce genus?
			if (GenusWithStencil(Mesh, nullptr, NumFaces, Cycle, Sides, FirstDupId) < Genus)
			{
				Out.push_back({std::move(Cycle)});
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
