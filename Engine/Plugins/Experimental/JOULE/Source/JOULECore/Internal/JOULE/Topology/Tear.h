// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Topology/Dijkstra.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace JOULE
{
	inline constexpr double GLipSeedStep = 0.2;
	inline constexpr double GLipClampFrac = 0.5;

	struct FCutComponent
	{
		/** The component's vertices */
		std::set<int32> Verts;

		/** The cut edges belonging to it */
		std::set<FUEdge> Edges;
	};

	struct FFanComponent
	{
		/** The arc's triangles */
		std::vector<int32> Tris;
	};

	inline void SeparateLips(FMesh& Mesh, const std::map<int32, int32>& CopyOf)
	{
		if (CopyOf.empty())
		{
			return;
		}

		const int32 VertCount = Mesh.NumVerts();
		MatX NeighborSum = MatX::Zero(VertCount, 2);
		VecX NeighborCount = VecX::Zero(VertCount);

		// Shortest incident edge per vertex
		VecX MinEdge = VecX::Constant(VertCount, std::numeric_limits<double>::infinity());

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 VertA = Mesh.F(Tri, Corner);
				const int32 VertB = Mesh.F(Tri, (Corner + 1) % 3);
				const int32 VertC = Mesh.F(Tri, (Corner + 2) % 3);
				NeighborSum.row(VertA) += Mesh.V.row(VertB) + Mesh.V.row(VertC);
				NeighborCount(VertA) += 2.0;

				const double EdgeLen = std::min((Mesh.V.row(VertA) - Mesh.V.row(VertB)).norm(),
				                                (Mesh.V.row(VertA) - Mesh.V.row(VertC)).norm());
				if (EdgeLen < MinEdge(VertA))
				{
					MinEdge(VertA) = EdgeLen;
				}
			}
		}

		for (const auto& [Orig, Copy] : CopyOf)
		{
			for (int32 Vert : {Orig, Copy})
			{
				if (NeighborCount(Vert) > 0)
				{
					Vec2 Displacement = GLipSeedStep * (NeighborSum.row(Vert) / NeighborCount(Vert) - Mesh.V.row(Vert)).transpose();
					const double Cap = GLipClampFrac * (std::isfinite(MinEdge(Vert)) ? MinEdge(Vert) : 0.0);
					const double Len = Displacement.norm();

					if (Len > Cap && Len > 0.0)
					{
						Displacement *= Cap / Len;
					}

					Mesh.V.row(Vert) += Displacement.transpose();
				}
			}
		}
	}

	inline std::set<FUEdge> SeamEdgesOf(const FMesh& Mesh)
	{
		// Canonical origin-vertex pair -> the boundary edges that map onto it
		std::map<FUEdge, std::vector<FUEdge>> Groups;
		for (const auto& [Edge, Tri] : Mesh.Edge2Tri)
		{
			const int32 VertU = Edge.U;
			const int32 VertV = Edge.V;

			if (Mesh.Edge2Tri.count({VertV, VertU}))
			{
				// Interior edge
				continue;
			}

			Groups[MakeUEdge(Mesh.Origin(VertU), Mesh.Origin(VertV))].push_back(MakeUEdge(VertU, VertV));
		}

		std::set<FUEdge> Seams;
		for (const auto& [OriginPair, BoundaryEdges] : Groups)
		{
			if (BoundaryEdges.size() >= 2)
			{
				for (const FUEdge& Edge : BoundaryEdges)
				{
					Seams.insert(Edge);
				}
			}
		}

		return Seams;
	}

	/** Undirected adjacency of a cut-edge set */
	inline std::map<int32, std::set<int32>> CutAdj(const std::set<FUEdge>& Edges)
	{
		std::map<int32, std::set<int32>> Adj;
		for (const FUEdge& Edge : Edges)
		{
			Adj[Edge.U].insert(Edge.V);
			Adj[Edge.V].insert(Edge.U);
		}

		return Adj;
	}

	/** Split a cut-edge set into its connected components */
	inline std::vector<FCutComponent> CutComponents(const std::set<FUEdge>& Edges)
	{
		std::map<int32, std::set<int32>> Adj = CutAdj(Edges);
		std::set<int32> Seen;
		std::vector<FCutComponent> Components;

		for (const auto& [StartVert, Neighbors] : Adj)
		{
			if (Seen.count(StartVert))
			{
				continue;
			}

			std::set<int32> Verts;
			std::vector<int32> Stack{StartVert};
			while (!Stack.empty())
			{
				const int32 Vert = Stack.back();
				Stack.pop_back();
				if (Seen.count(Vert))
				{
					continue;
				}

				Seen.insert(Vert);
				Verts.insert(Vert);

				for (int32 Neighbor : Adj[Vert])
				{
					if (!Seen.count(Neighbor))
					{
						Stack.push_back(Neighbor);
					}
				}
			}

			std::set<FUEdge> ComponentEdges;
			for (const FUEdge& Edge : Edges)
			{
				if (Verts.count(Edge.U))
				{
					ComponentEdges.insert(Edge);
				}
			}

			Components.push_back({std::move(Verts), std::move(ComponentEdges)});
		}

		return Components;
	}

	inline std::optional<std::set<FUEdge>>
	ConnectToBoundaryImpl(const FBuildContext& Ctx, const FMesh& Mesh, const std::set<FUEdge>& ArcEdges,
	                      const std::set<FUEdge>& SeamEdges, const MatX* OnFaceQ,
	                      const FOnFaceEdgePredicate* OnFacePred, bool bAvoidPriorSeams)
	{
		std::set<FUEdge> Cut = ArcEdges;

		const bool bClosest = bAvoidPriorSeams;

		std::set<int32> Targets;
		for (int32 Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
		{
			if (Mesh.BoundaryVert[Vert])
			{
				Targets.insert(Vert);
			}
		}

		if (bClosest)
		{
			std::map<int32, int32> SeamDegree;
			for (const FUEdge& Edge : SeamEdges)
			{
				++SeamDegree[Edge.U];
				++SeamDegree[Edge.V];
			}

			for (const auto& [Vert, Degree] : SeamDegree)
			{
				if (Degree == 1)
				{
					Targets.insert(Vert);
				}
			}
		}
		else
		{
			for (const FUEdge& Edge : SeamEdges)
			{
				Targets.insert(Edge.U);
				Targets.insert(Edge.V);
			}
		}

		std::set<int32> SeamInteriorBlock;
		if (bAvoidPriorSeams)
		{
			std::map<int32, int32> SeamDegree;
			for (const FUEdge& Edge : SeamEdges)
			{
				++SeamDegree[Edge.U];
				++SeamDegree[Edge.V];
			}

			for (const auto& [Vert, Degree] : SeamDegree)
			{
				if (Degree >= 2)
				{
					SeamInteriorBlock.insert(Vert);
				}
			}
		}

		for (const FCutComponent& Component : CutComponents(ArcEdges))
		{
			const std::set<int32>& Verts = Component.Verts;

			bool bRooted = false;
			for (int32 Vert : Verts)
			{
				if (Targets.count(Vert))
				{
					bRooted = true;
					break;
				}
			}

			if (bRooted)
			{
				// Already boundary/seam-rooted
				continue;
			}

			std::map<int32, int32> Degree;
			for (const FUEdge& Edge : Component.Edges)
			{
				++Degree[Edge.U];
				++Degree[Edge.V];
			}

			std::vector<int32> Tips;
			for (const auto& [Vert, VertDegree] : Degree)
			{
				if (VertDegree == 1)
				{
					Tips.push_back(Vert);
				}
			}

			if (Tips.empty())
			{
				Tips.assign(Verts.begin(), Verts.end());
			}

			std::set<FUEdge> Forbid = SeamEdges;

			// Don't cross prior connectors
			Forbid.insert(Cut.begin(), Cut.end());

			std::set<int32> Blocked;
			if (Ctx.Config.Lattice.bConnectorBlockArc)
			{
				for (const FUEdge& Edge : Cut)
				{
					Blocked.insert(Edge.U);
					Blocked.insert(Edge.V);
				}
				for (int32 Tip : Tips)
				{
					Blocked.erase(Tip);
				}
			}

			Blocked.insert(SeamInteriorBlock.begin(), SeamInteriorBlock.end());

			const std::vector<int32> Path = DijkstraPath(Mesh, Tips, Targets, Forbid, OnFaceQ, OnFacePred,
			                                             Blocked.empty() ? nullptr : &Blocked);
			if (Path.empty())
			{
				// Walled off
				return std::nullopt;
			}

			for (size_t i = 0; i + 1 < Path.size(); ++i)
			{
				Cut.insert(MakeUEdge(Path[i], Path[i + 1]));
			}
		}

		return Cut;
	}

	inline int32 FindRootInMap(std::map<int32, int32>& Parents, int32 X)
	{
		while (Parents[X] != X)
		{
			Parents[X] = Parents[Parents[X]];
			X = Parents[X];
		}

		return X;
	}

	inline bool FanComponentLess(const FFanComponent& A, const FFanComponent& B)
	{
		return *std::min_element(A.Tris.begin(), A.Tris.end()) < *std::min_element(B.Tris.begin(), B.Tris.end());
	}

	inline std::vector<FFanComponent>
	FanComponents(const FMesh& Mesh, int32 V, const std::vector<int32>& Tris, const std::set<FUEdge>& CutEdges)
	{
		std::map<int32, int32> Parents;
		for (int32 Tri : Tris)
		{
			Parents[Tri] = Tri;
		}

		std::map<FUEdge, std::vector<int32>> EdgeTris;
		for (int32 Tri : Tris)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 Neighbor = Mesh.F(Tri, k);
				if (Neighbor != V)
				{
					EdgeTris[MakeUEdge(V, Neighbor)].push_back(Tri);
				}
			}
		}

		for (const auto& [Spoke, SpokeTris] : EdgeTris)
		{
			if (CutEdges.count(Spoke))
			{
				continue;
			}

			for (size_t i = 1; i < SpokeTris.size(); ++i)
			{
				Parents[FindRootInMap(Parents, SpokeTris[i])] = FindRootInMap(Parents, SpokeTris[0]);
			}
		}

		std::map<int32, std::vector<int32>> Groups;
		for (int32 Tri : Tris)
		{
			Groups[FindRootInMap(Parents, Tri)].push_back(Tri);
		}

		std::vector<FFanComponent> Components;
		for (auto& [Root, GroupTris] : Groups)
		{
			Components.push_back({std::move(GroupTris)});
		}

		std::sort(Components.begin(), Components.end(), FanComponentLess);

		return Components;
	}

	inline std::map<int32, std::set<int32>> KeepSide(const FMesh& Mesh, const std::set<FUEdge>& CutEdges)
	{
		std::map<int32, std::set<int32>> Adj = CutAdj(CutEdges);
		std::map<int32, std::set<int32>> Keep;
		std::set<int32> Seen;

		for (const auto& [StartVert, Neighbors] : Adj)
		{
			if (Seen.count(StartVert))
			{
				continue;
			}

			std::set<int32> Component;
			std::vector<int32> Stack{StartVert};
			while (!Stack.empty())
			{
				const int32 Vert = Stack.back();
				Stack.pop_back();
				if (Component.count(Vert))
				{
					continue;
				}

				Component.insert(Vert);

				for (int32 Neighbor : Adj[Vert])
				{
					if (!Component.count(Neighbor))
					{
						Stack.push_back(Neighbor);
					}
				}
			}

			for (int32 Vert : Component)
			{
				Seen.insert(Vert);
			}

			// Component is sorted (std::set), so the root choice is deterministic.
			int32 Root = -1;
			for (int32 Vert : Component)
			{
				if (Mesh.BoundaryVert[Vert])
				{
					Root = Vert;
					break;
				}
			}

			if (Root < 0)
			{
				for (int32 Vert : Component)
				{
					if (static_cast<int32>(Adj[Vert].size()) == 1)
					{
						Root = Vert;
						break;
					}
				}
			}

			if (Root < 0)
			{
				Root = *Component.begin();
			}

			std::map<int32, int32> Parent;
			Parent[Root] = -1;
			std::deque<int32> Deque{Root};
			while (!Deque.empty())
			{
				const int32 Vert = Deque.front();
				Deque.pop_front();

				for (int32 Neighbor : Adj[Vert])
				{
					if (!Parent.count(Neighbor))
					{
						Parent[Neighbor] = Vert;
						Deque.push_back(Neighbor);
					}
				}
			}

			for (const auto& [Child, ParentVert] : Parent)
			{
				if (ParentVert < 0)
				{
					continue;
				}

				// The LEFT triangle of the directed edge root->tip.
				const auto Found = Mesh.Edge2Tri.find({ParentVert, Child});
				if (Found != Mesh.Edge2Tri.end())
				{
					Keep[ParentVert].insert(Found->second);
					Keep[Child].insert(Found->second);
				}
			}
		}

		return Keep;
	}

	inline void CarrySourceBoundary(FMesh& Piece, const FMesh& Source)
	{
		Piece.Field.SourceBoundaryEdges = Source.Field.SourceBoundaryEdges;
	}

	inline std::vector<std::array<Vec3, 2>> BoundaryEdgePositions(const FMesh& Mesh)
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

	inline void GenusTearAlongArc(FMesh& Mesh, const std::set<FUEdge>& Cut, const MatXi& Vc, std::map<int32, int32>* OutCopyOf = nullptr)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GenusTearAlongArc);

		if (Cut.empty())
		{
			return;
		}

		const int32 VertCountBeforeTear = Mesh.NumVerts();
		std::map<int32, std::array<int32, 3>> Override = Mesh.Field.VoxOverride;
		std::vector<std::array<double, 3>> AddRest;
		std::vector<std::array<double, 2>> AddUv;
		std::vector<int32> AddOrigin;
		std::map<int32, int32> CopyOf;
		MatXi Faces = Mesh.F;

		const std::map<int32, std::set<int32>> Keep = KeepSide(Mesh, Cut);

		std::map<int32, std::vector<int32>> VertTris;
		for (int32 Tri = 0; Tri < Faces.rows(); ++Tri)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				VertTris[Faces(Tri, k)].push_back(Tri);
			}
		}

		std::map<int32, int32> Degree;
		for (const FUEdge& Edge : Cut)
		{
			++Degree[Edge.U];
			++Degree[Edge.V];
		}

		std::set<int32> InteriorTips;
		for (const auto& [Vert, VertDegree] : Degree)
		{
			if (VertDegree == 1 && !Mesh.BoundaryVert[Vert])
			{
				InteriorTips.insert(Vert);
			}
		}

		for (const auto& [Vert, TearDegree] : Degree)
		{
			if (InteriorTips.count(Vert))
			{
				const int32 AnyTri = VertTris[Vert][0];
				Override[Vert] = {Vc(AnyTri, 0), Vc(AnyTri, 1), Vc(AnyTri, 2)};
				continue;
			}

			const std::vector<FFanComponent> Components = FanComponents(Mesh, Vert, VertTris[Vert], Cut);
			if (Components.size() < 2)
			{
				const int32 AnyTri = VertTris[Vert][0];
				Override[Vert] = {Vc(AnyTri, 0), Vc(AnyTri, 1), Vc(AnyTri, 2)};
				continue;
			}

			const auto FoundKeep = Keep.find(Vert);
			const std::set<int32> KeepSet = (FoundKeep != Keep.end()) ? FoundKeep->second : std::set<int32>{};
			int32 KeepIndex = 0;

			for (size_t i = 0; i < Components.size(); ++i)
			{
				bool bHasKeep = false;
				for (int32 Tri : Components[i].Tris)
				{
					if (KeepSet.count(Tri))
					{
						bHasKeep = true;
						break;
					}
				}
				if (bHasKeep)
				{
					KeepIndex = static_cast<int32>(i);
					break;
				}
			}

			int32 LipTri = Components[KeepIndex].Tris[0];
			for (int32 Tri : Components[KeepIndex].Tris)
			{
				if (KeepSet.count(Tri))
				{
					LipTri = Tri;
					break;
				}
			}

			const int32 Copy = VertCountBeforeTear + static_cast<int32>(AddRest.size());
			CopyOf[Vert] = Copy;
			AddRest.push_back({Mesh.VRest(Vert, 0), Mesh.VRest(Vert, 1), Mesh.VRest(Vert, 2)});
			AddUv.push_back({Mesh.V(Vert, 0), Mesh.V(Vert, 1)});
			AddOrigin.push_back(Mesh.Origin(Vert));

			{
				int32 OtherTri = Components[(KeepIndex + 1) % Components.size()].Tris[0];
				for (size_t i = 0; i < Components.size(); ++i)
				{
					if (static_cast<int32>(i) != KeepIndex)
					{
						OtherTri = Components[i].Tris[0];
						break;
					}
				}

				Override[Vert] = {Vc(LipTri, 0), Vc(LipTri, 1), Vc(LipTri, 2)};
				Override[Copy] = {Vc(OtherTri, 0), Vc(OtherTri, 1), Vc(OtherTri, 2)};
			}

			for (size_t i = 0; i < Components.size(); ++i)
			{
				if (static_cast<int32>(i) == KeepIndex)
				{
					continue;
				}
				for (int32 Tri : Components[i].Tris)
				{
					for (int32 k = 0; k < 3; ++k)
					{
						if (Faces(Tri, k) == Vert)
						{
							Faces(Tri, k) = Copy;
						}
					}
				}
			}
		}

		const int32 AddCount = static_cast<int32>(AddRest.size());
		if (AddCount)
		{
			MatX NewRest(VertCountBeforeTear + AddCount, 3);
			MatX NewUv(VertCountBeforeTear + AddCount, 2);
			VecXi NewOrigin(VertCountBeforeTear + AddCount);

			NewRest.topRows(VertCountBeforeTear) = Mesh.VRest;
			NewUv.topRows(VertCountBeforeTear) = Mesh.V;
			NewOrigin.head(VertCountBeforeTear) = Mesh.Origin;

			for (int32 i = 0; i < AddCount; ++i)
			{
				NewRest.row(VertCountBeforeTear + i) << AddRest[i][0], AddRest[i][1], AddRest[i][2];
				NewUv.row(VertCountBeforeTear + i) << AddUv[i][0], AddUv[i][1];
				NewOrigin(VertCountBeforeTear + i) = AddOrigin[i];
			}

			Mesh.VRest = NewRest;
			Mesh.V = NewUv;
			Mesh.Origin = NewOrigin;
		}

		Mesh.F = Faces;
		SeparateLips(Mesh, CopyOf);
		Mesh.Field.VoxOverride = Override;
		Mesh.Field.Invalidate(EFieldInvalidate::CutsChanged);
		Mesh.ComputeFeatures();

		if (OutCopyOf)
		{
			*OutCopyOf = std::move(CopyOf);
		}
	}

	inline int32 FindRoot(std::vector<int32>& Parent, int32 Node)
	{
		while (Parent[Node] != Node)
		{
			Parent[Node] = Parent[Parent[Node]];
			Node = Parent[Node];
		}

		return Node;
	}

	inline void SplitFanAtVertex(const FMesh& Mesh, MatXi& F, const std::vector<std::vector<int32>>& VertTris,
	                             const std::unordered_set<uint64>& CutEdges, int32 Vert, int32 Prev, std::vector<int32>& DupSrc)
	{
		const std::vector<int32>& Tris = VertTris[Vert];
		const int32 NumTris = static_cast<int32>(Tris.size());
		std::vector<int32> Parent(NumTris);
		for (int32 j = 0; j < NumTris; ++j)
		{
			Parent[j] = j;
		}

		// Other-vert w -> local tris sharing edge (Vert, w)
		std::unordered_map<int32, std::vector<int32>> Spoke;
		for (int32 LocalTri = 0; LocalTri < NumTris; ++LocalTri)
		{
			const int32 Tri = Tris[LocalTri];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				if (F(Tri, Corner) == Vert)
				{
					Spoke[F(Tri, (Corner + 1) % 3)].push_back(LocalTri);
					Spoke[F(Tri, (Corner + 2) % 3)].push_back(LocalTri);
				}
			}
		}

		for (auto& [OtherVert, SpokeTris] : Spoke)
		{
			// Fan-adjacent across NON-cut spokes only
			if (CutEdges.count(PackUndirectedEdge(Vert, OtherVert)))
			{
				continue;
			}

			const std::vector<int32>& Incident = SpokeTris;
			for (size_t j = 1; j < Incident.size(); ++j)
			{
				const int32 RootA = FindRoot(Parent, Incident[0]);
				const int32 RootB = FindRoot(Parent, Incident[j]);
				if (RootA != RootB)
				{
					Parent[RootA] = RootB;
				}
			}
		}

		std::unordered_map<int32, std::vector<int32>> Arcs;
		for (int32 LocalTri = 0; LocalTri < NumTris; ++LocalTri)
		{
			Arcs[FindRoot(Parent, LocalTri)].push_back(LocalTri);
		}

		// Fan not separated (endpoint-like) -> pinch
		if (Arcs.size() < 2)
		{
			return;
		}

		// The arc holding the face with directed edge (Prev -> Vert) = LEFT
		int32 KeepRoot = -1;
		for (int32 LocalTri = 0; LocalTri < NumTris && KeepRoot < 0; ++LocalTri)
		{
			const int32 Tri = Tris[LocalTri];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				if (F(Tri, Corner) == Prev && F(Tri, (Corner + 1) % 3) == Vert)
				{
					KeepRoot = FindRoot(Parent, LocalTri);
					break;
				}
			}
		}

		// Fallback
		if (KeepRoot < 0)
		{
			KeepRoot = Arcs.begin()->first;
		}

		for (auto& [ArcRoot, ArcTris] : Arcs)
		{
			if (ArcRoot == KeepRoot)
			{
				continue;
			}

			const int32 Copy = Mesh.NumVerts() + static_cast<int32>(DupSrc.size());
			DupSrc.push_back(Vert);

			for (int32 LocalTri : ArcTris)
			{
				const int32 Tri = Tris[LocalTri];
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					if (F(Tri, Corner) == Vert)
					{
						F(Tri, Corner) = Copy;
					}
				}
			}
		}
	}

	inline void AppendDuplicates(FMesh& Mesh, MatXi&& F, const std::vector<int32>& DupSrc)
	{
		const int32 NumV0 = Mesh.NumVerts();
		const int32 NumAdd = static_cast<int32>(DupSrc.size());
		MatX NewRest(NumV0 + NumAdd, 3);
		VecXi NewOrigin(NumV0 + NumAdd);

		NewRest.topRows(NumV0) = Mesh.VRest;
		NewOrigin.head(NumV0) = Mesh.Origin;

		for (int32 i = 0; i < NumAdd; ++i)
		{
			NewRest.row(NumV0 + i) = Mesh.VRest.row(DupSrc[i]);
			NewOrigin(NumV0 + i) = Mesh.Origin(DupSrc[i]);
		}

		Mesh.VRest = std::move(NewRest);
		Mesh.V = MatX::Zero(NumV0 + NumAdd, 2);
		Mesh.Origin = std::move(NewOrigin);
		Mesh.F = std::move(F);

		Mesh.FixedVerts = {0};
		Mesh.Field.Invalidate(EFieldInvalidate::TopologyChanged);
		Mesh.ComputeFeatures();
	}

	inline void CutOpenAlongPath(FMesh& Mesh, const std::vector<int32>& Path)
	{
		const int32 NumPath = static_cast<int32>(Path.size());

		if (NumPath < 2)
		{
			return;
		}

		std::unordered_set<uint64> CutEdges;
		for (int32 i = 0; i + 1 < NumPath; ++i)
		{
			CutEdges.insert(PackUndirectedEdge(Path[i], Path[i + 1]));
		}

		std::vector<std::vector<int32>> VertTris(Mesh.NumVerts());
		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				VertTris[Mesh.F(Tri, Corner)].push_back(Tri);
			}
		}

		MatXi F = Mesh.F;

		// New vertex -> original it copies
		std::vector<int32> DupSrc;

		// Interior path verts only; the endpoints stay pinched
		for (int32 i = 1; i + 1 < NumPath; ++i)
		{
			SplitFanAtVertex(Mesh, F, VertTris, CutEdges, Path[i], Path[i - 1], DupSrc);
		}

		if (DupSrc.empty())
		{
			return;
		}

		AppendDuplicates(Mesh, std::move(F), DupSrc);
	}
}
