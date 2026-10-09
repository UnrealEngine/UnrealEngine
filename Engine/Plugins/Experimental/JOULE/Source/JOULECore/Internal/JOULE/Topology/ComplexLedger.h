// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Topology/Dijkstra.h"
#include "JOULECore/Internal/JOULE/Topology/Edge.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"

#include "Async/ParallelFor.h"
#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
	static constexpr double GArrParamEps = 1e-9;
	static constexpr double GArrOnEdgeRelTol2 = 1e-16;
	static constexpr double GArrDegenerateNormal = 1e-30;
	static constexpr double GArrVertexSnapT = 1e-7;
	static constexpr double GArrInPlaneEps = 1e-12;
	static constexpr double GArrMergeBucketScale = 1e6;
	inline constexpr double GComplexDegenerateNormal = 1e-12;
	inline constexpr int32 GMaxLedgerClasses = 64;
	inline constexpr int32 GTightenEdgeBudget = 200000;
	inline constexpr int32 GTightenSourcesSmall = 150;
	inline constexpr int32 GTightenSourcesLarge = 60;
	inline constexpr int32 GTightenLogLimit = 8;
	inline constexpr uint64 GArrNodeHashSeed = 0x9E3779B97F4A7C15ull;

	struct FArrEdge
	{
		int32 A = -1;
		int32 B = -1;

		/** the voxel face this segment lies on (the curtain face if the route picks it) */
		FCutFace Face;

		/** source mesh triangle (energy weighting) */
		int32 Tri = -1;

		/** fine-lattice length (Dijkstra base cost; uniform scale of world length) */
		double Length = 0.0;
	};

	struct FNodeIncidence
	{
		std::vector<int32> Edges;
	};

	struct FSurfaceFaceGraph
	{
		/** node positions in fine-lattice (vox) coords */
		std::vector<Vec3> NodePos;

		/** node lies on a mesh-boundary edge (a route target) */
		std::vector<char> NodeOnBoundary;

		/**
		 * The ORIGINAL mesh edge the node lies on ({-1,-1} = triangle-interior, a voxel-edge crossing).
		 * The embed step splits that edge in BOTH incident triangles through one shared vertex, so the
		 * provenance -- not a geometric re-test -- is what rules out T-junctions.
		 */
		std::vector<FUEdge> NodeMeshEdge;

		/** Every arrangement segment, one per canonical node pair */
		std::vector<FArrEdge> Edges;

		/** node -> incident edge indices */
		std::vector<FNodeIncidence> Incident;
	};

	struct FComplexShadowData
	{
		/** canonical node: 0 = mesh vertex, 1 = edge crossing, 2 = tri interior */
		std::vector<int8> NodeKind;

		/** kind-0 node -> its mesh vertex, else -1 */
		std::vector<int32> NodeVert;

		/** kind-1 node -> the mesh edge in its identity key, else {-1,-1} */
		std::vector<FUEdge> NodeEdgeKey;

		/** mesh vertex -> canonical node (when the vertex is a complex node) */
		std::map<int32, int32> VertNode;

		/** (tri, node A, node B): segment registration per crossed triangle */
		std::vector<std::array<int32, 3>> TriSegs;
	};

	struct FComplexLedger
	{
		struct FGenerator
		{
			/** Tightened loop length in fine-lattice units */
			double Len = 0.0;

			/** The loop is a consistent closed chain of SEGMENTS only (arcs are structure, not knife material) */
			bool bCuttable = false;

			/** Arrangement edge indices of the loop (filled only when cuttable) */
			std::vector<int32> SegEdges;
		};

		/** AUDIT-1 passed (chi of the fine complex == chi of the mesh); the ledger is withheld otherwise */
		bool bAuditOk = false;

		/** Tree-cotree handle classes on the capped complex (2g of what the grid can represent) */
		int32 HandleClasses = 0;

		/** Tightened class representatives in greedy shortest-first order */
		std::vector<FGenerator> Tightened;

		static FComplexLedger Build(
			const FBuildContext& Ctx, const FMesh& Mesh, const FSurfaceFaceGraph& G,
			const FComplexShadowData& Shadow, const Vec3& PMin,
			double Scale, int32 Res, int32 LatDepth, const char* Tag);
	};

	struct FEdgeNode
	{
		double T = 0.0;
		int32 Node = -1;

		/** Lexicographic, matching the std::pair ordering this replaced (std::sort order) */
		friend bool operator<(const FEdgeNode& A, const FEdgeNode& B)
		{
			return A.T != B.T ? A.T < B.T : A.Node < B.Node;
		}
	};

	struct FPlanarEdge
	{
		int64 A = 0;
		int64 B = 0;

		/** Lexicographic, matching the std::pair ordering this replaced (map/set iteration order) */
		friend bool operator<(const FPlanarEdge& X, const FPlanarEdge& Y)
		{
			return X.A != Y.A ? X.A < Y.A : X.B < Y.B;
		}

		/** Both keys equal */
		friend bool operator==(const FPlanarEdge& X, const FPlanarEdge& Y)
		{
			return X.A == Y.A && X.B == Y.B;
		}
	};

	struct FEdgeNodeReg
	{
		FUEdge Edge;
		int32 Node = -1;

		/** Lexicographic, matching the std::pair ordering this replaced (set iteration order) */
		friend bool operator<(const FEdgeNodeReg& A, const FEdgeNodeReg& B)
		{
			return A.Edge == B.Edge ? A.Node < B.Node : A.Edge < B.Edge;
		}
	};

	struct FTriSeg
	{
		int32 NodeA = -1;
		int32 NodeB = -1;
	};

	struct FFaceUse
	{
		FPlanarEdge PEdge;
		int32 Subface = -1;
	};

	struct FLoopEvent
	{
		char Kind = 0;
		int32 Id = -1;
	};

	struct FCEdgeEnds
	{
		int32 A = -1;
		int32 B = -1;
	};

	struct FNodeStep
	{
		int32 Node = -1;
		int32 Edge = -1;
	};

	struct FComplexAuditCounts
	{
		int32 ChiFine   = 0;
		int32 ChiMesh   = 0;
		int32 NonDisk   = 0;
		int32 Defect    = 0;
		int32 MeshGenus = 0;
	};

	inline int32 FindRootOf(std::vector<int32>& Parents, int32 X)
	{
		while (Parents[X] != X)
		{
			X = Parents[X] = Parents[Parents[X]];
		}

		return X;
	}

	inline void EmitComplexVizEvent(const FSurfaceFaceGraph& G, const std::vector<FUEdge>& Arcs,
	                                const FComplexLedger& Ledger, const FComplexAuditCounts& Audit,
	                                const Vec3& PMin, double Scale, int32 Res, int32 LatDepth,
	                                const char* Tag)
	{
		FVizSink* Snk = AmbientVizSink();
		if (!Snk)
		{
			return;
		}

		static std::atomic<int32> GComplexSeq{0};
		const double FineW = static_cast<double>(Res) / (Scale * static_cast<double>(1 << LatDepth));

		std::ostringstream Ev;
		Ev << std::setprecision(9);
		Ev << "{\"t\":\"complex\",\"tag\":\"" << Tag << "\",\"seq\":" << GComplexSeq.fetch_add(1)
		   << ",\"pmin\":[" << PMin(0) << ',' << PMin(1) << ',' << PMin(2) << "],\"finew\":" << FineW
		   << ",\"audit1\":" << (Audit.ChiFine == Audit.ChiMesh ? "true" : "false")
		   << ",\"chi_fine\":" << Audit.ChiFine << ",\"chi_mesh\":" << Audit.ChiMesh
		   << ",\"nondisk\":" << Audit.NonDisk << ",\"defect\":" << Audit.Defect
		   << ",\"genus\":" << Audit.MeshGenus << ",\"nodes\":[";

		for (size_t i = 0; i < G.NodePos.size(); ++i)
		{
			Ev << (i ? "," : "") << G.NodePos[i](0) << ',' << G.NodePos[i](1) << ',' << G.NodePos[i](2);
		}

		Ev << "],\"segs\":[";
		for (size_t i = 0; i < G.Edges.size(); ++i)
		{
			Ev << (i ? "," : "") << G.Edges[i].A << ',' << G.Edges[i].B;
		}

		Ev << "],\"arcs\":[";
		for (size_t i = 0; i < Arcs.size(); ++i)
		{
			Ev << (i ? "," : "") << Arcs[i].U << ',' << Arcs[i].V;
		}

		Ev << "],\"gens\":[";
		for (size_t i = 0; i < Ledger.Tightened.size(); ++i)
		{
			const FComplexLedger::FGenerator& Gen = Ledger.Tightened[i];
			Ev << (i ? "," : "") << "{\"len\":" << Gen.Len
			   << ",\"cuttable\":" << (Gen.bCuttable ? "true" : "false") << ",\"edges\":[";
			for (size_t k = 0; k < Gen.SegEdges.size(); ++k)
			{
				Ev << (k ? "," : "") << Gen.SegEdges[k];
			}
			Ev << "]}";
		}

		Ev << "]}";
		Snk->Emit(Ev.str());
	}

	struct FArrNodeKeyHash
	{
		size_t operator()(const std::array<int64, 4>& Key) const
		{
			uint64 Hash = GArrNodeHashSeed;
			for (int64 Field : Key)
			{
				Hash ^= static_cast<uint64>(Field) + GArrNodeHashSeed + (Hash << 6) + (Hash >> 2);
			}

			return static_cast<size_t>(Hash);
		}
	};

	struct FArrSplit
	{
		/** Parameter along the plane chord, 0 and 1 at the triangle edges */
		double S;

		/** The crossing lies on a boundary edge */
		bool bBoundary;

		/** Mesh edge the crossing lies on, (-1, -1) for a crossing inside the triangle */
		FUEdge MeshEdge;

		/** Arrangement node key of the crossing */
		std::array<int64, 4> Key;

		/** Context token of the crossed edge */
		int64 CtxEdge;
	};

	inline FSurfaceFaceGraph BuildSurfaceFaceArrangement(
		const FBuildContext& Ctx, const FMesh& Mesh,
		const Vec3& PMin, double Scale, int32 Res,
		int32 LatDepth,
		FComplexShadowData* OutShadow = nullptr)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::BuildSurfaceFaceArrangement);

		FSurfaceFaceGraph G;
		const int32 NV = Mesh.NumVerts();

		if (NV == 0 || Mesh.NumFaces() == 0)
		{
			return G;
		}

		const double FineToVox = static_cast<double>(1 << LatDepth) / Res;
		const int32 MaxCell = (1 << LatDepth) - 1;

		// Vertices in fine-lattice coords (the grid planes are the integers here).
		std::vector<Vec3> Q(NV);
		for (int32 Vert = 0; Vert < NV; ++Vert)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Q[Vert](k) = (Mesh.VRest(Vert, k) - PMin(k)) * Scale * FineToVox;
			}
		}

		std::unordered_set<uint64> BoundaryEdges;
		for (const FBoundaryLoop& Loop : BoundaryLoops(Mesh))
		{
			const size_t N = Loop.Verts.size();
			for (size_t i = 0; i < N; ++i)
			{
				BoundaryEdges.insert(PackUndirectedEdge(Loop.Verts[i], Loop.Verts[(i + 1) % N]));
			}
		}

		const auto PlanePack = [](int32 Ax, int32 K)
		{
			return (static_cast<int64>(Ax) << 32) | static_cast<uint32>(K);
		};
		
		using FNodeKey = std::array<int64, 4>;
		
		std::unordered_map<FNodeKey, int32, FArrNodeKeyHash> NodeOfKey;
		std::vector<int8> NodeKind;
		std::vector<FNodeKey> RawKeys;
		std::vector<std::vector<int64>> NodeCtx;

		auto NodeByKey = [&](const FNodeKey& Key, const Vec3& P, bool bBoundary, const FUEdge& MeshEdge,
		                     int64 CtxA, int64 CtxB) -> int32
		{
			const auto Found = NodeOfKey.find(Key);
			int32 Id;
			if (Found != NodeOfKey.end())
			{
				Id = Found->second;
				if (bBoundary) { G.NodeOnBoundary[Id] = 1; }
				if (MeshEdge.U >= 0 && G.NodeMeshEdge[Id].U < 0)
				{
					G.NodeMeshEdge[Id] = MeshEdge;
				}
			}
			else
			{
				Id = static_cast<int32>(G.NodePos.size());
				NodeOfKey.emplace(Key, Id);
				G.NodePos.push_back(P);
				G.NodeOnBoundary.push_back(bBoundary ? 1 : 0);
				G.NodeMeshEdge.push_back(MeshEdge);
				NodeKind.push_back(static_cast<int8>(Key[0]));
				RawKeys.push_back(Key);
				NodeCtx.emplace_back();
			}
			std::vector<int64>& Ctx = NodeCtx[Id];
			for (int64 Token : {CtxA, CtxB})
			{
				if (Token != 0 && std::find(Ctx.begin(), Ctx.end(), Token) == Ctx.end())
				{
					Ctx.push_back(Token);
				}
			}
			return Id;
		};
		
		const auto EdgeToken = [](const FUEdge& E)
		{
			return static_cast<int64>(PackDirectedEdge(E.U, E.V));
		};
		
		const auto TriToken = [](int32 Tri)
		{
			return (static_cast<int64>(1) << 62) | Tri;
		};

		struct FPendingEdge
		{
			int32 A   = -1;
			int32 B   = -1;
			int32 Tri = -1;
			FCutFace Face;
		};
		
		std::vector<FPendingEdge> Pending;

		const double TangencyCutoff = Ctx.Config.Partition.ArrTangencyCutoff;
		std::vector<FArrSplit> Splits;

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			const int32 Vi[3] = {Mesh.F(Tri, 0), Mesh.F(Tri, 1), Mesh.F(Tri, 2)};
			const Vec3 P[3] = {Q[Vi[0]], Q[Vi[1]], Q[Vi[2]]};
			
			const bool EdgeBnd[3] = {
				BoundaryEdges.count(PackUndirectedEdge(Vi[0], Vi[1])) != 0,
				BoundaryEdges.count(PackUndirectedEdge(Vi[1], Vi[2])) != 0,
				BoundaryEdges.count(PackUndirectedEdge(Vi[2], Vi[0])) != 0
			};

			Vec3 TriNormal = (P[1] - P[0]).cross(P[2] - P[0]);
			
			const double TriNormalLen = TriNormal.norm();
			if (TriNormalLen > GArrDegenerateNormal)
			{
				TriNormal /= TriNormalLen;
			}

			for (int32 Ax = 0; Ax < 3; ++Ax)
			{
				// Test against cutoff
				if (TriNormalLen > GArrDegenerateNormal && std::abs(TriNormal(Ax)) > TangencyCutoff)
				{
					continue;
				}

				const int32 B1 = (Ax + 1) % 3;
				const int32 B2 = (Ax + 2) % 3;
				const double Lo = std::min({P[0](Ax), P[1](Ax), P[2](Ax)});
				const double Hi = std::max({P[0](Ax), P[1](Ax), P[2](Ax)});
				const int32 KStart = static_cast<int32>(std::floor(Lo)) + 1;

				const int32 KEnd = static_cast<int32>(std::floor(Hi));

				for (int32 K = KStart; K <= KEnd; ++K)
				{
					Vec3 Cross[2];
					bool CrossBnd[2] = {false, false};
					FUEdge CrossEdge[2] = {{-1, -1}, {-1, -1}};
					FNodeKey CrossKey[2];
					int32 NumCross = 0;

					for (int32 TriEdge = 0; TriEdge < 3 && NumCross < 2; ++TriEdge)
					{
						const double Da = P[TriEdge](Ax) - static_cast<double>(K);
						const double Db = P[(TriEdge + 1) % 3](Ax) - static_cast<double>(K);

						if ((Da < 0.0) != (Db < 0.0))
						{
							const double T = std::clamp(Da / (Da - Db), 0.0, 1.0);
							const FUEdge Edge = MakeUEdge(Vi[TriEdge], Vi[(TriEdge + 1) % 3]);

							if (T < GArrVertexSnapT)
							{
								CrossKey[NumCross] = {0, Vi[TriEdge], 0, 0};
								Cross[NumCross] = P[TriEdge];
								CrossBnd[NumCross] = EdgeBnd[TriEdge] || Mesh.BoundaryVert[Vi[TriEdge]];
							}
							else if (T > 1.0 - GArrVertexSnapT)
							{
								CrossKey[NumCross] = {0, Vi[(TriEdge + 1) % 3], 0, 0};
								Cross[NumCross] = P[(TriEdge + 1) % 3];
								CrossBnd[NumCross] = EdgeBnd[TriEdge] || Mesh.BoundaryVert[Vi[(TriEdge + 1) % 3]];
							}
							else
							{
								CrossKey[NumCross] = {1, EdgeToken(Edge), PlanePack(Ax, K), 0};
								Cross[NumCross] = P[TriEdge] + T * (P[(TriEdge + 1) % 3] - P[TriEdge]);
								CrossBnd[NumCross] = EdgeBnd[TriEdge];
							}

							CrossEdge[NumCross] = Edge;
							++NumCross;
						}
					}

					if (NumCross != 2)
					{
						continue;
					}

					const bool bAlongEdge = CrossEdge[0] == CrossEdge[1];

					Splits.clear();
					Splits.push_back({0.0, CrossBnd[0], CrossEdge[0], CrossKey[0], EdgeToken(CrossEdge[0])});
					Splits.push_back({1.0, CrossBnd[1], CrossEdge[1], CrossKey[1], EdgeToken(CrossEdge[1])});

					const Vec3 D = Cross[1] - Cross[0];

					for (const int32 Bx : {B1, B2})
					{
						const double V0 = Cross[0](Bx);
						const double V1 = Cross[1](Bx);

						if (std::abs(V1 - V0) < GArrInPlaneEps)
						{
							continue;
						}

						const int32 MLo = static_cast<int32>(std::floor(std::min(V0, V1))) + 1;
						const int32 MHi = static_cast<int32>(std::ceil(std::max(V0, V1))) - 1;

						for (int32 M = MLo; M <= MHi; ++M)
						{
							const double S = (static_cast<double>(M) - V0) / (V1 - V0);
							if (S > GArrParamEps && S < 1.0 - GArrParamEps)
							{
								if (bAlongEdge)
								{
									Splits.push_back({S, false, {-1, -1},
									                  {1, EdgeToken(CrossEdge[0]), PlanePack(Bx, M), 0},
									                  EdgeToken(CrossEdge[0])});
								}
								else
								{
									const int64 PlaneA = PlanePack(Ax, K);
									const int64 PlaneB = PlanePack(Bx, M);
									Splits.push_back({S, false, {-1, -1},
									                  {2, Tri, std::min(PlaneA, PlaneB), std::max(PlaneA, PlaneB)},
									                  0});
								}
							}
						}
					}

					std::sort(Splits.begin(), Splits.end(), [](const FArrSplit& A, const FArrSplit& B)
		            {
			            return A.S < B.S;
		            });

					for (size_t i = 0; i + 1 < Splits.size(); ++i)
					{
						const double S0 = Splits[i].S;
						const double S1 = Splits[i + 1].S;

						if (S1 - S0 < GArrParamEps)
						{
							continue;
						}

						const Vec3 Y0 = Cross[0] + S0 * D;
						const Vec3 Y1 = Cross[0] + S1 * D;
						const Vec3 Mid = Cross[0] + (0.5 * (S0 + S1)) * D;

						FCutFace Face;
						Face.Depth = LatDepth;
						Face.Axis = Ax;
						Face.I[Ax] = K;
						Face.I[B1] = std::max(0, std::min(MaxCell, static_cast<int32>(std::floor(Mid(B1)))));
						Face.I[B2] = std::max(0, std::min(MaxCell, static_cast<int32>(std::floor(Mid(B2)))));

						const int32 NA = NodeByKey(Splits[i].Key, Y0, Splits[i].bBoundary, Splits[i].MeshEdge, Splits[i].CtxEdge, TriToken(Tri));
						const int32 NB = NodeByKey(Splits[i + 1].Key, Y1, Splits[i + 1].bBoundary, Splits[i + 1].MeshEdge, Splits[i + 1].CtxEdge, TriToken(Tri));

						if (NA != NB)
						{
							Pending.push_back({NA, NB, Tri, Face});
						}
					}
				}
			}
		}

		const int32 RawCount = static_cast<int32>(G.NodePos.size());
		std::vector<int32> Parent(RawCount);
		for (int32 i = 0; i < RawCount; ++i)
		{
			Parent[i] = i;
		}

		auto FindRoot = [&Parent](int32 X)
		{
			return FindRootOf(Parent, X);
		};

		// Write parents
		{
			std::map<std::array<int64, 3>, std::vector<int32>> Buckets;
			
			for (int32 i = 0; i < RawCount; ++i)
			{
				Buckets[{std::llround(G.NodePos[i](0) * GArrMergeBucketScale),
				         std::llround(G.NodePos[i](1) * GArrMergeBucketScale),
				         std::llround(G.NodePos[i](2) * GArrMergeBucketScale)}].push_back(i);
			}

			auto SharesCtx = [&](int32 A, int32 B)
			{
				for (int64 TokenA : NodeCtx[A])
				{
					for (int64 TokenB : NodeCtx[B])
					{
						if (TokenA == TokenB)
						{
							return true;
						}
					}
				}
					
				return false;
			};

			for (const auto& [BucketKey, Ids] : Buckets)
			{
				for (size_t i = 0; i < Ids.size(); ++i)
				{
					for (size_t j = i + 1; j < Ids.size(); ++j)
					{
						if (SharesCtx(Ids[i], Ids[j]))
						{
							const int32 Ra = FindRoot(Ids[i]);
							const int32 Rb = FindRoot(Ids[j]);
							if (Ra != Rb)
							{
								Parent[Ra] = Rb;
							}
						}
					}
				}
			}
		}

		std::vector<int32> RootRep(RawCount, -1);
		for (int32 i = 0; i < RawCount; ++i)
		{
			const int32 Root = FindRoot(i);
			if (RootRep[Root] < 0 || NodeKind[i] < NodeKind[RootRep[Root]] || (NodeKind[i] == NodeKind[RootRep[Root]] && i < RootRep[Root]))
			{
				RootRep[Root] = i;
			}
		}

		for (int32 i = 0; i < RawCount; ++i)
		{
			const int32 Rep = RootRep[FindRoot(i)];
			if (i == Rep)
			{
				continue;
			}
			
			G.NodeOnBoundary[Rep] = G.NodeOnBoundary[Rep] || G.NodeOnBoundary[i];
			
			if (G.NodeMeshEdge[Rep].U < 0 && G.NodeMeshEdge[i].U >= 0)
			{
				G.NodeMeshEdge[Rep] = G.NodeMeshEdge[i];
			}
		}

		std::vector<int32> NewId(RawCount, -1);
		std::vector<Vec3> NewPos;
		std::vector<uint8> NewBoundary;
		std::vector<FUEdge> NewMeshEdge;

		for (int32 i = 0; i < RawCount; ++i)
		{
			const int32 Rep = RootRep[FindRoot(i)];
			if (NewId[Rep] < 0)
			{
				NewId[Rep] = static_cast<int32>(NewPos.size());
				NewPos.push_back(G.NodePos[Rep]);
				NewBoundary.push_back(G.NodeOnBoundary[Rep]);
				NewMeshEdge.push_back(G.NodeMeshEdge[Rep]);
			}
			NewId[i] = NewId[Rep];
		}

		G.NodePos = std::move(NewPos);
		G.NodeOnBoundary.assign(NewBoundary.begin(), NewBoundary.end());
		G.NodeMeshEdge = std::move(NewMeshEdge);
		G.Incident.assign(G.NodePos.size(), FNodeIncidence());

		std::set<FUEdge> EdgeSeen;
		for (const FPendingEdge& PendingEdge : Pending)
		{
			const int32 A = NewId[PendingEdge.A];
			const int32 B = NewId[PendingEdge.B];

			if (A == B)
			{
				continue;
			}

			const double Length = (G.NodePos[A] - G.NodePos[B]).norm();
			if (Length <= GArrParamEps)
			{
				continue;
			}

			if (!EdgeSeen.insert(MakeUEdge(A, B)).second)
			{
				continue;
			}

			const int32 Ei = static_cast<int32>(G.Edges.size());
			FArrEdge E;
			E.A = A;
			E.B = B;
			E.Face = PendingEdge.Face;
			E.Tri = PendingEdge.Tri;
			E.Length = Length;

			G.Edges.push_back(E);
			G.Incident[A].Edges.push_back(Ei);
			G.Incident[B].Edges.push_back(Ei);
		}

		if (OutShadow)
		{
			const int32 CanonCount = static_cast<int32>(G.NodePos.size());
			OutShadow->NodeKind.assign(CanonCount, 2);
			OutShadow->NodeVert.assign(CanonCount, -1);
			OutShadow->NodeEdgeKey.assign(CanonCount, FUEdge{-1, -1});

			for (int32 i = 0; i < RawCount; ++i)
			{
				if (RootRep[FindRoot(i)] != i)
				{
					continue;
				}

				const int32 Id = NewId[i];
				OutShadow->NodeKind[Id] = NodeKind[i];

				if (NodeKind[i] == 0)
				{
					OutShadow->NodeVert[Id] = static_cast<int32>(RawKeys[i][1]);
				}
				else if (NodeKind[i] == 1)
				{
					OutShadow->NodeEdgeKey[Id] = {static_cast<int32>(RawKeys[i][1] >> 32),
					                              static_cast<int32>(RawKeys[i][1] & 0xffffffff)};
				}
			}

			for (const auto& [NodeKey, RawNode] : NodeOfKey)
			{
				if (NodeKey[0] == 0)
				{
					OutShadow->VertNode[static_cast<int32>(NodeKey[1])] =
					    NewId[RootRep[FindRoot(RawNode)]];
				}
			}

			std::set<std::array<int32, 3>> TriSegSeen;
			for (const FPendingEdge& PendingEdge : Pending)
			{
				const int32 A = NewId[PendingEdge.A];
				const int32 B = NewId[PendingEdge.B];

				if (A == B || (G.NodePos[A] - G.NodePos[B]).norm() <= GArrParamEps)
				{
					continue;
				}

				const FUEdge Pair = MakeUEdge(A, B);
				if (TriSegSeen.insert({PendingEdge.Tri, Pair.U, Pair.V}).second)
				{
					OutShadow->TriSegs.push_back({PendingEdge.Tri, Pair.U, Pair.V});
				}
			}
		}

		return G;
	}

	struct FComplexBuildScratch
	{
		/** undirected mesh edge -> {tri0, tri1, use count} */
		std::map<FUEdge, std::array<int32, 3>> EdgeTris;

		std::vector<FBoundaryLoop> Loops;
		int32 MeshComps = 0;
		int32 MeshB     = 0;
		int32 MeshChi   = 0;
		int32 MeshGenus = 0;

		// Canonical node registry.
		std::map<FUEdge, std::vector<FEdgeNode>> NodeOnEdge;
		std::set<FUEdge> SegSeen;
		std::map<FPlanarEdge, FUEdge> SegPrOf;
		std::map<int32, std::vector<FTriSeg>> TriSegsOf;

		// Per-triangle planar subdivision.
		int32 SubfaceCount = 0;
		int32 DegenTris    = 0;
		int32 BadEulerTris = 0;

		/** subface union-find (regions) */
		std::vector<int32> RParent;

		/** {tri, ka, kb} -> subface */
		std::map<std::array<int64, 3>, int32> IntervalFace;

		/** (pedge, subface) per orbit edge */
		std::vector<FFaceUse> FaceUse;

		/** segment node pair -> flanking subfaces */
		std::map<FUEdge, std::vector<int32>> SegFlank;

		// Mesh-edge interval glue.
		int32 GlueCount  = 0;
		int32 LookupFail = 0;

		// Boundary arcs.
		std::vector<FUEdge> Arcs;

		/** arc -> visible-loop index (its hole face in the dual) */
		std::vector<int32> ArcLoop;

		/** arc -> flanking region root (the other dual side) */
		std::vector<int32> ArcRegion;

		/** lip-stretch segment -> visible-loop index */
		std::map<FUEdge, int32> LipHole;

		int32 VisLoops       = 0;
		int32 InvisibleLoops = 0;

		// Fine inventory and audits.
		std::map<int32, int32> RegionFaces;
		int32 RCount  = 0;
		int32 ChiFine = 0;
		FComplexAuditCounts Audit;

		// Tree-cotree ledger.
		int32 NodeCount  = 0;
		int32 SegCount   = 0;
		int32 CEdgeCount = 0;
		std::vector<double> CEdgeLen;
		std::map<int32, int32> RegIx;
		int32 NDual = 0;
		std::vector<int32> Generators;
		std::vector<int32> Cotree;
	};

	inline int64 VKey(int32 Vert) { return static_cast<int64>(Vert); }
	inline int64 NKey(int32 Node) { return (static_cast<int64>(1) << 40) | Node; }

	inline FPlanarEdge SortedPEdge(int64 A, int64 B)
	{
		return A < B ? FPlanarEdge{A, B} : FPlanarEdge{B, A};
	}

	inline void BuildMeshReference(const FMesh& Mesh, int32 NV, int32 NF, FComplexBuildScratch& S)
	{
		std::set<int32> UsedVerts;
		for (int32 Tri = 0; Tri < NF; ++Tri)
		{
			for (int32 TriEdge = 0; TriEdge < 3; ++TriEdge)
			{
				const int32 A = Mesh.F(Tri, TriEdge);
				const int32 B = Mesh.F(Tri, (TriEdge + 1) % 3);
				UsedVerts.insert(A);

				std::array<int32, 3>& Use = S.EdgeTris.try_emplace(MakeUEdge(A, B), std::array<int32, 3>{-1, -1, 0}).first->second;
				if (Use[2] < 2)
				{
					Use[Use[2]] = Tri;
				}
				++Use[2];
			}
		}

		std::vector<int32> VParent(NV);
		for (int32 i = 0; i < NV; ++i)
		{
			VParent[i] = i;
		}
		auto FindV = [&VParent](int32 X) { return FindRootOf(VParent, X); };

		for (const auto& [MeshEdge, TriUse] : S.EdgeTris)
		{
			const int32 Ra = FindV(MeshEdge.U);
			const int32 Rb = FindV(MeshEdge.V);
			if (Ra != Rb)
			{
				VParent[Ra] = Rb;
			}
		}

		std::set<int32> CompRoots;
		for (int32 Tri = 0; Tri < NF; ++Tri)
		{
			CompRoots.insert(FindV(Mesh.F(Tri, 0)));
		}

		S.Loops = BoundaryLoops(Mesh);
		S.MeshComps = static_cast<int32>(CompRoots.size());
		S.MeshB = static_cast<int32>(S.Loops.size());
		S.MeshChi = static_cast<int32>(UsedVerts.size()) - static_cast<int32>(S.EdgeTris.size()) + NF;
		S.MeshGenus = (2 * S.MeshComps - S.MeshChi - S.MeshB) / 2;
	}

	inline void BuildNodeRegistry(const FMesh& Mesh, const FSurfaceFaceGraph& G,
	                              const FComplexShadowData& Shadow, const std::vector<Vec3>& Q,
	                              FComplexBuildScratch& S)
	{
		for (int32 Node = 0; Node < static_cast<int32>(G.NodePos.size()); ++Node)
		{
			if (Shadow.NodeKind[Node] != 1 || Shadow.NodeEdgeKey[Node].U < 0)
			{
				continue;
			}

			const FUEdge E = Shadow.NodeEdgeKey[Node];
			const Vec3 D = Q[E.V] - Q[E.U];
			const double L2 = D.squaredNorm();
			const double T = L2 > 0.0 ? (G.NodePos[Node] - Q[E.U]).dot(D) / L2 : 0.0;

			S.NodeOnEdge[E].push_back({T, Node});
		}

		for (auto& [MeshEdge, EdgeNodes] : S.NodeOnEdge)
		{
			std::sort(EdgeNodes.begin(), EdgeNodes.end());
		}

		const auto PKeyOf = [&Shadow](int32 Node)
		{
			return Shadow.NodeKind[Node] == 0 ? VKey(Shadow.NodeVert[Node]) : NKey(Node);
		};

		for (const FArrEdge& ArrEdge : G.Edges)
		{
			S.SegSeen.insert(MakeUEdge(ArrEdge.A, ArrEdge.B));

			const int64 Ka = PKeyOf(ArrEdge.A);
			const int64 Kb = PKeyOf(ArrEdge.B);
			if (Ka != Kb)
			{
				S.SegPrOf.emplace(SortedPEdge(Ka, Kb), MakeUEdge(ArrEdge.A, ArrEdge.B));
			}
		}

		for (const std::array<int32, 3>& TriSeg : Shadow.TriSegs)
		{
			S.TriSegsOf[TriSeg[0]].push_back({TriSeg[1], TriSeg[2]});
		}

		{
			std::set<FEdgeNodeReg> Registered;
			for (const auto& [MeshEdge, EdgeNodes] : S.NodeOnEdge)
			{
				for (const FEdgeNode& TN : EdgeNodes)
				{
					Registered.insert({MeshEdge, TN.Node});
				}
			}

			for (const auto& [Tri, Segs] : S.TriSegsOf)
			{
				for (const FTriSeg& Seg : Segs)
				{
					for (const int32 Node : {Seg.NodeA, Seg.NodeB})
					{
						if (Shadow.NodeKind[Node] == 0)
						{
							// corner-keyed: already a chain endpoint
							continue;
						}

						const Vec3& P = G.NodePos[Node];

						for (int32 TriEdge = 0; TriEdge < 3; ++TriEdge)
						{
							const FUEdge Me = MakeUEdge(Mesh.F(Tri, TriEdge),
							                            Mesh.F(Tri, (TriEdge + 1) % 3));
							if (Registered.count({Me, Node}))
							{
								continue;
							}

							const Vec3 D = Q[Me.V] - Q[Me.U];
							const double L2 = D.squaredNorm();
							if (L2 <= 0.0)
							{
								continue;
							}

							const double T = (P - Q[Me.U]).dot(D) / L2;
							if (T < -GArrParamEps || T > 1.0 + GArrParamEps)
							{
								continue;
							}

							const Vec3 Perp = (P - Q[Me.U]) - T * D;
							if (Perp.squaredNorm() > GArrOnEdgeRelTol2 * L2)
							{
								continue;
							}

							S.NodeOnEdge[Me].push_back({T, Node});
							Registered.insert({Me, Node});
						}
					}
				}
			}

			for (auto& [MeshEdge, EdgeNodes] : S.NodeOnEdge)
			{
				std::sort(EdgeNodes.begin(), EdgeNodes.end());
			}
		}
	}

	inline void TracePlanarSubfaces(const FMesh& Mesh, const FSurfaceFaceGraph& G,
	                                const FComplexShadowData& Shadow, const std::vector<Vec3>& Q,
	                                int32 NF, FComplexBuildScratch& S)
	{
		const auto PKeyOf = [&Shadow](int32 Node)
		{
			return Shadow.NodeKind[Node] == 0 ? VKey(Shadow.NodeVert[Node]) : NKey(Node);
		};

		auto FindR = [&RParent = S.RParent](int32 X) { return FindRootOf(RParent, X); };

		for (int32 Tri = 0; Tri < NF; ++Tri)
		{
			const int32 Vi[3] = {Mesh.F(Tri, 0), Mesh.F(Tri, 1), Mesh.F(Tri, 2)};
			const Vec3 P0 = Q[Vi[0]];
			const Vec3 E1 = Q[Vi[1]] - P0;
			const Vec3 E2 = Q[Vi[2]] - P0;
			const Vec3 Nrm = E1.cross(E2);

			if (Nrm.norm() < GComplexDegenerateNormal)
			{
				++S.DegenTris;
				continue;
			}

			const Vec3 U = E1 / E1.norm();
			Vec3 W = Nrm.cross(U);
			W /= W.norm();
			auto To2 = [&P0, &U, &W](const Vec3& P)
			{
				const Vec3 D = P - P0;
				return std::array<double, 2>{D.dot(U), D.dot(W)};
			};

			std::map<int64, std::array<double, 2>> Pos2;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				Pos2[VKey(Vi[Corner])] = To2(Q[Vi[Corner]]);
			}

			std::set<FPlanarEdge> Pedges;
			std::array<std::vector<int64>, 3> SideChains;
			for (int32 TriEdge = 0; TriEdge < 3; ++TriEdge)
			{
				const int32 A = Vi[TriEdge];
				const int32 B = Vi[(TriEdge + 1) % 3];
				const FUEdge Me = MakeUEdge(A, B);

				std::vector<int64>& Keys = SideChains[TriEdge];
				Keys.push_back(VKey(A));

				const auto OnEdge = S.NodeOnEdge.find(Me);
				if (OnEdge != S.NodeOnEdge.end())
				{
					const std::vector<FEdgeNode>& Lst = OnEdge->second;
					if (A == Me.U)
					{
						for (const FEdgeNode& TN : Lst)
						{
							Keys.push_back(NKey(TN.Node));
							Pos2[NKey(TN.Node)] = To2(G.NodePos[TN.Node]);
						}
					}
					else
					{
						for (auto It = Lst.rbegin(); It != Lst.rend(); ++It)
						{
							Keys.push_back(NKey(It->Node));
							Pos2[NKey(It->Node)] = To2(G.NodePos[It->Node]);
						}
					}
				}

				Keys.push_back(VKey(B));

				for (size_t i = 0; i + 1 < Keys.size(); ++i)
				{
					if (Keys[i] != Keys[i + 1])
					{
						Pedges.insert(SortedPEdge(Keys[i], Keys[i + 1]));
					}
				}
			}

			const auto TriSegList = S.TriSegsOf.find(Tri);
			if (TriSegList != S.TriSegsOf.end())
			{
				for (const FTriSeg& Seg : TriSegList->second)
				{
					const int64 Ka = PKeyOf(Seg.NodeA);
					const int64 Kb = PKeyOf(Seg.NodeB);
					if (Ka == Kb)
					{
						continue;
					}

					if (!Pos2.count(Ka))
					{
						Pos2[Ka] = To2(G.NodePos[Seg.NodeA]);
					}
					if (!Pos2.count(Kb))
					{
						Pos2[Kb] = To2(G.NodePos[Seg.NodeB]);
					}

					bool bPlaced = false;
					for (const std::vector<int64>& Chain : SideChains)
					{
						const auto ItA = std::find(Chain.begin(), Chain.end(), Ka);
						const auto ItB = std::find(Chain.begin(), Chain.end(), Kb);
						if (ItA == Chain.end() || ItB == Chain.end())
						{
							continue;
						}

						int32 Ia = static_cast<int32>(ItA - Chain.begin());
						int32 Ib = static_cast<int32>(ItB - Chain.begin());
						if (Ia > Ib)
						{
							std::swap(Ia, Ib);
						}

						for (int32 i = Ia; i < Ib; ++i)
						{
							if (Chain[i] == Chain[i + 1])
							{
								continue;
							}
							const FPlanarEdge Sub = SortedPEdge(Chain[i], Chain[i + 1]);
							Pedges.insert(Sub);
							S.SegPrOf.emplace(Sub, MakeUEdge(Seg.NodeA, Seg.NodeB));
						}

						bPlaced = true;
						break;
					}

					if (!bPlaced)
					{
						Pedges.insert(SortedPEdge(Ka, Kb));
					}
				}
			}

			const std::array<double, 2> A2 = Pos2[VKey(Vi[0])];
			const std::array<double, 2> B2 = Pos2[VKey(Vi[1])];
			const std::array<double, 2> C2 = Pos2[VKey(Vi[2])];
			if ((B2[0] - A2[0]) * (C2[1] - A2[1]) - (B2[1] - A2[1]) * (C2[0] - A2[0]) < 0.0)
			{
				for (auto& [PKey, Point] : Pos2)
				{
					Point[1] = -Point[1];
				}
			}

			std::map<int64, std::vector<int64>> Adj;
			for (const FPlanarEdge& Pedge : Pedges)
			{
				Adj[Pedge.A].push_back(Pedge.B);
				Adj[Pedge.B].push_back(Pedge.A);
			}

			std::map<FPlanarEdge, FPlanarEdge> NextHE;
			for (auto& [CenterKey, Neighbors] : Adj)
			{
				const std::array<double, 2> C = Pos2[CenterKey];
				std::sort(Neighbors.begin(), Neighbors.end(),
				          [&Pos2, &C](int64 Ma, int64 Mb)
				          {
				          	const std::array<double, 2>& Pa = Pos2[Ma];
				          	const std::array<double, 2>& Pb = Pos2[Mb];
				          	return std::atan2(Pa[1] - C[1], Pa[0] - C[0]) < std::atan2(Pb[1] - C[1], Pb[0] - C[0]);
				          });

				const int32 Deg = static_cast<int32>(Neighbors.size());
				for (int32 i = 0; i < Deg; ++i)
				{
					// Next half-edge after arriving m->k: leave along the CW-previous neighbor of m.
					NextHE[{Neighbors[i], CenterKey}] = {CenterKey, Neighbors[(i - 1 + Deg) % Deg]};
				}
			}

			std::set<FPlanarEdge> Visited;
			int32 NOrbits = 0;
			for (const auto& [StartHE, NextOfStart] : NextHE)
			{
				if (Visited.count(StartHE))
				{
					continue;
				}

				std::vector<FPlanarEdge> Orbit;
				FPlanarEdge H = StartHE;

				while (!Visited.count(H))
				{
					Visited.insert(H);
					Orbit.push_back(H);
					H = NextHE[H];
				}

				++NOrbits;

				double Sa = 0.0;
				for (size_t i = 0; i < Orbit.size(); ++i)
				{
					const std::array<double, 2>& Pa = Pos2[Orbit[i].A];
					const std::array<double, 2>& Pb = Pos2[Orbit[(i + 1) % Orbit.size()].A];
					Sa += Pa[0] * Pb[1] - Pb[0] * Pa[1];
				}

				if (Sa <= 0.0)
				{
					// outer face
					continue;
				}

				const int32 Fid = S.SubfaceCount++;
				S.RParent.push_back(Fid);

				for (const FPlanarEdge& He : Orbit)
				{
					const FPlanarEdge Pr = SortedPEdge(He.A, He.B);
					S.FaceUse.push_back({Pr, Fid});
					S.IntervalFace[{Tri, Pr.A, Pr.B}] = Fid;

					const auto SegPr = S.SegPrOf.find(Pr);
					if (SegPr != S.SegPrOf.end())
					{
						S.SegFlank[SegPr->second].push_back(Fid);
					}
				}
			}

			if (static_cast<int32>(Adj.size()) - static_cast<int32>(Pedges.size()) + NOrbits != 2)
			{
				++S.BadEulerTris;
			}
		}
	}

	inline void GlueRegions(FComplexBuildScratch& S)
	{
		auto FindR = [&RParent = S.RParent](int32 X) { return FindRootOf(RParent, X); };

		for (const auto& [MeshEdge, TriUse] : S.EdgeTris)
		{
			if (TriUse[2] != 2)
			{
				continue;
			}

			const FUEdge Me = MeshEdge;
			std::vector<int64> Keys;
			Keys.push_back(VKey(Me.U));

			const auto OnEdge = S.NodeOnEdge.find(Me);
			if (OnEdge != S.NodeOnEdge.end())
			{
				for (const FEdgeNode& TN : OnEdge->second)
				{
					Keys.push_back(NKey(TN.Node));
				}
			}

			Keys.push_back(VKey(Me.V));

			for (size_t i = 0; i + 1 < Keys.size(); ++i)
			{
				if (Keys[i] == Keys[i + 1])
				{
					continue;
				}

				const FPlanarEdge Pr = SortedPEdge(Keys[i], Keys[i + 1]);
				if (S.SegPrOf.count(Pr))
				{
					continue;
				}

				const auto F1 = S.IntervalFace.find({TriUse[0], Pr.A, Pr.B});
				const auto F2 = S.IntervalFace.find({TriUse[1], Pr.A, Pr.B});
				if (F1 == S.IntervalFace.end() || F2 == S.IntervalFace.end())
				{
					++S.LookupFail;
					continue;
				}

				++S.GlueCount;

				const int32 R1 = FindR(F1->second);
				const int32 R2 = FindR(F2->second);

				if (R1 != R2)
				{
					S.RParent[R1] = R2;
				}
			}
		}
	}

	inline void WalkBoundaryArcs(const FComplexShadowData& Shadow, FComplexBuildScratch& S)
	{
		auto FindR = [&RParent = S.RParent](int32 X) { return FindRootOf(RParent, X); };
		const auto PKeyOf = [&Shadow](int32 Node)
		{
			return Shadow.NodeKind[Node] == 0 ? VKey(Shadow.NodeVert[Node]) : NKey(Node);
		};

		for (const FBoundaryLoop& Loop : S.Loops)
		{
			const size_t N = Loop.Verts.size();
			std::vector<FLoopEvent> Events;
			for (size_t i = 0; i < N; ++i)
			{
				const int32 A = Loop.Verts[i];
				const int32 B = Loop.Verts[(i + 1) % N];

				const auto AtVert = Shadow.VertNode.find(A);
				if (AtVert != Shadow.VertNode.end())
				{
					Events.push_back({'n', AtVert->second});
				}

				const FUEdge Me = MakeUEdge(A, B);
				const auto EdgeUse = S.EdgeTris.find(Me);
				if (EdgeUse == S.EdgeTris.end())
				{
					continue;
				}

				const int32 Tri = EdgeUse->second[0];

				std::vector<int64> Keys;
				std::vector<int32> Ids;
				Keys.push_back(VKey(A));
				Ids.push_back(-1);

				const auto OnEdge = S.NodeOnEdge.find(Me);
				if (OnEdge != S.NodeOnEdge.end())
				{
					const std::vector<FEdgeNode>& Lst = OnEdge->second;
					if (A == Me.U)
					{
						for (const FEdgeNode& TN : Lst)
						{
							Keys.push_back(PKeyOf(TN.Node));
							Ids.push_back(TN.Node);
						}
					}
					else
					{
						for (auto It = Lst.rbegin(); It != Lst.rend(); ++It)
						{
							Keys.push_back(PKeyOf(It->Node));
							Ids.push_back(It->Node);
						}
					}
				}

				Keys.push_back(VKey(B));
				Ids.push_back(-1);

				for (size_t k = 0; k + 1 < Keys.size(); ++k)
				{
					if (Keys[k] != Keys[k + 1])
					{
						const FPlanarEdge Pr = SortedPEdge(Keys[k], Keys[k + 1]);
						const auto Fid = S.IntervalFace.find({Tri, Pr.A, Pr.B});
						if (Fid != S.IntervalFace.end())
						{
							Events.push_back({'r', FindR(Fid->second)});
						}
					}

					if (Ids[k + 1] >= 0)
					{
						Events.push_back({'n', Ids[k + 1]});
					}
				}
			}

			std::vector<int32> NodeEvents;
			for (int32 i = 0; i < static_cast<int32>(Events.size()); ++i)
			{
				if (Events[i].Kind == 'n')
				{
					NodeEvents.push_back(i);
				}
			}

			if (NodeEvents.empty())
			{
				++S.InvisibleLoops;
				continue;
			}

			const int32 Li = S.VisLoops++;
			std::set<FUEdge> SeenArc;
			const int32 M = static_cast<int32>(Events.size());

			for (size_t j = 0; j < NodeEvents.size(); ++j)
			{
				const int32 I0 = NodeEvents[j];
				const int32 I1 = NodeEvents[(j + 1) % NodeEvents.size()];
				const int32 A = Events[I0].Id;
				const int32 B = Events[I1].Id;

				int32 Reg = -1;
				for (int32 k = (I0 + 1) % M; k != I1 && Reg < 0; k = (k + 1) % M)
				{
					if (Events[k].Kind == 'r')
					{
						Reg = Events[k].Id;
					}
				}

				if (A == B || Reg < 0)
				{
					continue;
				}

				const FUEdge Pr = MakeUEdge(A, B);

				if (S.SegSeen.count(Pr))
				{
					S.LipHole.emplace(Pr, Li);
					continue;
				}

				if (SeenArc.insert(Pr).second)
				{
					S.Arcs.push_back(Pr);
					S.ArcLoop.push_back(Li);
					S.ArcRegion.push_back(Reg);
				}
			}
		}
	}

	/** The complex viz event over the build's own state (fired from every ledger exit) */
	inline void EmitLedgerViz(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S,
	                          const FComplexLedger& Ledger, const Vec3& PMin, double Scale,
	                          int32 Res, int32 LatDepth, const char* Tag)
	{
		EmitComplexVizEvent(G, S.Arcs, Ledger, S.Audit, PMin, Scale, Res, LatDepth, Tag);
	}

	/** Fine inventory and the two audits */
	inline bool AuditComplex(const FSurfaceFaceGraph& G, FComplexBuildScratch& S, FComplexLedger& Ledger,
	                         const Vec3& PMin, double Scale, int32 Res, int32 LatDepth,
	                         const char* Tag)
	{
		auto FindR = [&RParent = S.RParent](int32 X) { return FindRootOf(RParent, X); };

		std::set<FPlanarEdge> FineEdges;
		std::set<int64> FineVerts;
		std::map<int32, std::set<FPlanarEdge>> RegionEdges;
		std::map<int32, std::set<int64>> RegionVerts;

		for (const FFaceUse& Use : S.FaceUse)
		{
			FineEdges.insert(Use.PEdge);
			FineVerts.insert(Use.PEdge.A);
			FineVerts.insert(Use.PEdge.B);

			const int32 R = FindR(Use.Subface);
			RegionEdges[R].insert(Use.PEdge);
			RegionVerts[R].insert(Use.PEdge.A);
			RegionVerts[R].insert(Use.PEdge.B);
		}

		for (int32 Subface = 0; Subface < S.SubfaceCount; ++Subface)
		{
			++S.RegionFaces[FindR(Subface)];
		}

		S.RCount = static_cast<int32>(S.RegionFaces.size());

		int32 NonDisk     = 0;
		int32 TotalDefect = 0;
		for (const auto& [RegionRoot, FaceCount] : S.RegionFaces)
		{
			const int32 RegionChi = static_cast<int32>(RegionVerts[RegionRoot].size())
			    - static_cast<int32>(RegionEdges[RegionRoot].size()) + FaceCount;

			if (RegionChi != 1)
			{
				++NonDisk;
				TotalDefect += 1 - RegionChi;
			}
		}

		S.ChiFine = static_cast<int32>(FineVerts.size()) - static_cast<int32>(FineEdges.size()) + S.SubfaceCount;

		std::set<int32> UsedNodes;
		for (const FArrEdge& ArrEdge : G.Edges)
		{
			UsedNodes.insert(ArrEdge.A);
			UsedNodes.insert(ArrEdge.B);
		}

		for (const FUEdge& Arc : S.Arcs)
		{
			UsedNodes.insert(Arc.U);
			UsedNodes.insert(Arc.V);
		}

		const int32 Ec = static_cast<int32>(G.Edges.size()) + static_cast<int32>(S.Arcs.size());
		const int32 ChiCoarse = static_cast<int32>(UsedNodes.size()) - Ec + S.RCount;

		JOULE_LOG(Display, Cuts, "%hs shadow-complex: mesh chi %d g %d B %d C %d | %d subfaces -> %d regions (%d glue, %d fail) | %d arcs on %d/%d loops (%d invisible, %d lip-stretch) | %d degen, %d bad-euler tris",
		          Tag, S.MeshChi, S.MeshGenus, S.MeshB, S.MeshComps, S.SubfaceCount, S.RCount, S.GlueCount, S.LookupFail,
		          static_cast<int32>(S.Arcs.size()), S.VisLoops, S.MeshB, S.InvisibleLoops,
		          static_cast<int32>(S.LipHole.size()), S.DegenTris, S.BadEulerTris);
		JOULE_LOG(Display, Cuts, "%hs AUDIT-1 fine chi %d vs mesh %d -> %hs | AUDIT-2 coarse V %d E %d R %d chi %d | non-disk regions %d (defect %d)",
		          Tag, S.ChiFine, S.MeshChi, S.ChiFine == S.MeshChi ? "OK" : "CONSTRUCTION DEFECT",
		          static_cast<int32>(UsedNodes.size()), Ec, S.RCount, ChiCoarse, NonDisk, TotalDefect);

		S.Audit = FComplexAuditCounts{S.ChiFine, S.MeshChi, NonDisk, TotalDefect, S.MeshGenus};

		Ledger.bAuditOk = S.ChiFine == S.MeshChi;

		if (!Ledger.bAuditOk)
		{
			JOULE_LOG(Display, Cuts, "%hs ledger withheld: AUDIT-1 construction defect", Tag);
			EmitLedgerViz(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag);
			return false;
		}

		return true;
	}

	inline bool DualSides(const FSurfaceFaceGraph& G, FComplexBuildScratch& S, int32 Ei, int32& OutA,
	                      int32& OutB)
	{
		auto FindR = [&RParent = S.RParent](int32 X) { return FindRootOf(RParent, X); };

		if (Ei >= S.SegCount)
		{
			const int32 Ai = Ei - S.SegCount;
			OutA = S.RegIx.at(S.ArcRegion[Ai]);
			OutB = S.RCount + S.ArcLoop[Ai];
			return true;
		}

		const FUEdge Pr = MakeUEdge(G.Edges[Ei].A, G.Edges[Ei].B);
		const auto Flank = S.SegFlank.find(Pr);
		if (Flank == S.SegFlank.end())
		{
			return false;
		}

		std::set<int32> Roots;
		for (int32 F : Flank->second)
		{
			Roots.insert(FindR(F));
		}

		if (Roots.size() == 2)
		{
			OutA = S.RegIx.at(*Roots.begin());
			OutB = S.RegIx.at(*std::next(Roots.begin()));
			return true;
		}

		if (Roots.size() == 1)
		{
			const auto Hole = S.LipHole.find(Pr);
			if (Hole != S.LipHole.end())
			{
				OutA = S.RegIx.at(*Roots.begin());
				OutB = S.RCount + Hole->second;
				return true;
			}
		}

		return false;
	}

	inline bool BuildTreeCotreeLedger(const FSurfaceFaceGraph& G, FComplexBuildScratch& S,
	                                  FComplexLedger& Ledger, const Vec3& PMin, double Scale,
	                                  int32 Res, int32 LatDepth, const char* Tag)
	{
		S.NodeCount = static_cast<int32>(G.NodePos.size());
		S.SegCount = static_cast<int32>(G.Edges.size());
		S.CEdgeCount = S.SegCount + static_cast<int32>(S.Arcs.size());

		const auto CEdgeEnds = [&G, &Arcs = S.Arcs, SegCount = S.SegCount](int32 Ei) -> FCEdgeEnds
		{
			return Ei < SegCount ? FCEdgeEnds{G.Edges[Ei].A, G.Edges[Ei].B}
			                     : FCEdgeEnds{Arcs[Ei - SegCount].U, Arcs[Ei - SegCount].V};
		};

		S.CEdgeLen.resize(S.CEdgeCount);
		for (int32 Ei = 0; Ei < S.CEdgeCount; ++Ei)
		{
			const FCEdgeEnds E = CEdgeEnds(Ei);
			S.CEdgeLen[Ei] = (G.NodePos[E.A] - G.NodePos[E.B]).norm();
		}

		for (const auto& [RegionRoot, FaceCount] : S.RegionFaces)
		{
			S.RegIx.emplace(RegionRoot, static_cast<int32>(S.RegIx.size()));
		}

		std::vector<int32> NParent(S.NodeCount);
		for (int32 i = 0; i < S.NodeCount; ++i)
		{
			NParent[i] = i;
		}
		auto FindN = [&NParent](int32 X) { return FindRootOf(NParent, X); };

		std::vector<std::vector<FNodeStep>> TreeAdj(S.NodeCount);
		std::vector<int32> Rest;

		for (int32 Ei = 0; Ei < S.CEdgeCount; ++Ei)
		{
			const FCEdgeEnds E = CEdgeEnds(Ei);
			const int32 Ra = FindN(E.A);
			const int32 Rb = FindN(E.B);
			if (Ra != Rb)
			{
				NParent[Ra] = Rb;
				TreeAdj[E.A].push_back({E.B, Ei});
				TreeAdj[E.B].push_back({E.A, Ei});
			}
			else
			{
				Rest.push_back(Ei);
			}
		}

		S.NDual = S.RCount + S.VisLoops;
		std::vector<int32> DualParent(S.NDual);
		for (int32 i = 0; i < S.NDual; ++i)
		{
			DualParent[i] = i;
		}
		auto FindD = [&DualParent](int32 X) { return FindRootOf(DualParent, X); };

		for (int32 Ei : Rest)
		{
			int32 Da = -1;
			int32 Db = -1;

			if (DualSides(G, S, Ei, Da, Db))
			{
				const int32 Ra = FindD(Da);
				const int32 Rb = FindD(Db);
				if (Ra != Rb)
				{
					DualParent[Ra] = Rb;
					S.Cotree.push_back(Ei);
					continue;
				}
			}

			S.Generators.push_back(Ei);
		}

		Ledger.HandleClasses = static_cast<int32>(S.Generators.size());

		JOULE_LOG(Display, Cuts, "%hs ledger: %d handle generators (mesh 2g %hs%d) | seam: %d visible + %d invisible loops",
		          Tag, static_cast<int32>(S.Generators.size()), S.MeshComps == 1 ? "" : "per-comp unknown, total ",
		          2 * S.MeshGenus, S.VisLoops, S.InvisibleLoops);

		if (S.Generators.empty())
		{
			EmitLedgerViz(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag);
			return false;
		}

		if (S.Generators.size() > GMaxLedgerClasses)
		{
			JOULE_LOG(Display, Cuts, "%hs tighten skipped: ledger wider than 64 classes (%d)", Tag,
			          static_cast<int32>(S.Generators.size()));
			EmitLedgerViz(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag);
			return false;
		}

		return true;
	}

	struct FTightenTree
	{
		/** Shortest distance from the root per node */
		std::vector<double> Dist;

		/** Previous node on the shortest path per node */
		std::vector<int32> PrevNode;

		/** C-edge into each node on its shortest path */
		std::vector<int32> PrevEdge;

		/** Class annotation xor along the shortest path per node */
		std::vector<uint64> Pot;
	};

	struct FTightenClassBest
	{
		/** Loop length through the source */
		double Len = 0.0;

		/** Source node of the tree that found it */
		int32 Source = -1;

		/** Closing C-edge of the loop */
		int32 Edge = -1;
	};

	inline FCEdgeEnds TightenCEdgeEnds(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S, int32 Ei)
	{
		return Ei < S.SegCount ? FCEdgeEnds{G.Edges[Ei].A, G.Edges[Ei].B}
		                       : FCEdgeEnds{S.Arcs[Ei - S.SegCount].U, S.Arcs[Ei - S.SegCount].V};
	}

	inline void BuildTightenTree(const std::vector<std::vector<FNodeStep>>& NodeAdj, const std::vector<double>& CEdgeLen,
	                             const std::vector<uint64>& Ann, int32 NodeCount, int32 Root, FTightenTree& Tree)
	{
		Tree.Dist.assign(NodeCount, std::numeric_limits<double>::infinity());
		Tree.PrevNode.assign(NodeCount, -1);
		Tree.PrevEdge.assign(NodeCount, -1);
		Tree.Pot.assign(NodeCount, 0);

		std::priority_queue<FDistNode, std::vector<FDistNode>, std::greater<FDistNode>> PQ;
		Tree.Dist[Root] = 0.0;
		PQ.push({0.0, Root});

		while (!PQ.empty())
		{
			const double D = PQ.top().Dist;
			const int32 U = PQ.top().Node;
			PQ.pop();

			if (D > Tree.Dist[U])
			{
				continue;
			}

			for (const FNodeStep& Step : NodeAdj[U])
			{
				const double Nd = D + CEdgeLen[Step.Edge];
				if (Nd < Tree.Dist[Step.Node])
				{
					Tree.Dist[Step.Node] = Nd;
					Tree.PrevNode[Step.Node] = U;
					Tree.PrevEdge[Step.Node] = Step.Edge;
					Tree.Pot[Step.Node] = Tree.Pot[U] ^ Ann[Step.Edge];
					PQ.push({Nd, Step.Node});
				}
			}
		}
	}

	inline std::map<uint64, FTightenClassBest> TightenBestFromSource(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S,
	                                                                  const std::vector<std::vector<FNodeStep>>& NodeAdj,
	                                                                  const std::vector<uint64>& Ann, int32 Root)
	{
		FTightenTree Tree;
		BuildTightenTree(NodeAdj, S.CEdgeLen, Ann, S.NodeCount, Root, Tree);

		std::map<uint64, FTightenClassBest> Best;
		for (int32 Ei = 0; Ei < S.CEdgeCount; ++Ei)
		{
			const FCEdgeEnds E = TightenCEdgeEnds(G, S, Ei);

			if (std::isinf(Tree.Dist[E.A]) || std::isinf(Tree.Dist[E.B]))
			{
				continue;
			}
			if (Tree.PrevEdge[E.A] == Ei || Tree.PrevEdge[E.B] == Ei)
			{
				continue;
			}

			const uint64 Cls = Tree.Pot[E.A] ^ Tree.Pot[E.B] ^ Ann[Ei];
			if (!Cls)
			{
				continue;
			}

			const double L = Tree.Dist[E.A] + Tree.Dist[E.B] + S.CEdgeLen[Ei];
			const auto Cur = Best.find(Cls);
			if (Cur == Best.end() || L < Cur->second.Len)
			{
				Best[Cls] = {L, Root, Ei};
			}
		}

		return Best;
	}

	inline void TightenGenerators(const FSurfaceFaceGraph& G, FComplexBuildScratch& S,
	                              FComplexLedger& Ledger, const Vec3& PMin, double Scale,
	                              int32 Res, int32 LatDepth, const char* Tag)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::TightenGenerators);

		const auto CEdgeEnds = [&G, &Arcs = S.Arcs, SegCount = S.SegCount](int32 Ei) -> FCEdgeEnds
		{
			return Ei < SegCount ? FCEdgeEnds{G.Edges[Ei].A, G.Edges[Ei].B}
			                     : FCEdgeEnds{Arcs[Ei - SegCount].U, Arcs[Ei - SegCount].V};
		};

		std::vector<uint64> Ann(S.CEdgeCount, 0);
		for (size_t k = 0; k < S.Generators.size(); ++k)
		{
			Ann[S.Generators[k]] = 1ull << k;
		}

		{
			std::vector<std::vector<int32>> FaceEdges(S.NDual);
			for (int32 Ei = 0; Ei < S.CEdgeCount; ++Ei)
			{
				int32 Da = -1;
				int32 Db = -1;
				if (DualSides(G, S, Ei, Da, Db))
				{
					FaceEdges[Da].push_back(Ei);
					FaceEdges[Db].push_back(Ei);
				}
			}

			std::vector<char> Unknown(S.CEdgeCount, 0);
			int32 UnknownCount = 0;
			for (int32 Ei : S.Cotree)
			{
				if (!Unknown[Ei])
				{
					Unknown[Ei] = 1;
					++UnknownCount;
				}
			}

			bool bChanged = true;

			while (bChanged && UnknownCount > 0)
			{
				bChanged = false;

				for (int32 DualFace = 0; DualFace < S.NDual; ++DualFace)
				{
					int32 UnkEdge  = -1;
					int32 UnkCount = 0;

					for (int32 Ei : FaceEdges[DualFace])
					{
						if (Unknown[Ei])
						{
							UnkEdge = Ei;
							if (++UnkCount > 1)
							{
								break;
							}
						}
					}

					if (UnkCount == 1)
					{
						uint64 X = 0;
						for (int32 Ei : FaceEdges[DualFace])
						{
							if (Ei != UnkEdge)
							{
								X ^= Ann[Ei];
							}
						}

						Ann[UnkEdge] = X;
						Unknown[UnkEdge] = 0;
						--UnknownCount;
						bChanged = true;
					}
				}
			}
		}

		std::vector<std::vector<FNodeStep>> NodeAdj(S.NodeCount);
		for (int32 Ei = 0; Ei < S.CEdgeCount; ++Ei)
		{
			const FCEdgeEnds E = CEdgeEnds(Ei);
			NodeAdj[E.A].push_back({E.B, Ei});
			NodeAdj[E.B].push_back({E.A, Ei});
		}

		std::vector<int32> LiveNodes;
		for (int32 n = 0; n < S.NodeCount; ++n)
		{
			if (!NodeAdj[n].empty())
			{
				LiveNodes.push_back(n);
			}
		}

		const int32 NSrc = S.CEdgeCount < GTightenEdgeBudget ? GTightenSourcesSmall : GTightenSourcesLarge;
		const size_t Stride = std::max<size_t>(1, LiveNodes.size() / NSrc);

		std::set<int32> Sources;
		for (size_t i = 0; i < LiveNodes.size(); i += Stride)
		{
			Sources.insert(LiveNodes[i]);
		}

		for (int32 Ei : S.Generators)
		{
			Sources.insert(CEdgeEnds(Ei).A);
			Sources.insert(CEdgeEnds(Ei).B);
		}

		// One shortest-path tree per source, independent work
		const std::vector<int32> SourceList(Sources.begin(), Sources.end());
		std::vector<std::map<uint64, FTightenClassBest>> BestBySource(SourceList.size());

		ParallelFor(static_cast<int32>(SourceList.size()), [&G, &S, &NodeAdj, &Ann, &SourceList, &BestBySource](int32 SourceIndex)
		{
			BestBySource[SourceIndex] = TightenBestFromSource(G, S, NodeAdj, Ann, SourceList[SourceIndex]);
		});

		// Merge in source order so ties resolve as the serial sweep did
		std::map<uint64, FTightenClassBest> BestByClass;
		for (const std::map<uint64, FTightenClassBest>& Best : BestBySource)
		{
			for (const auto& [Cls, Cand] : Best)
			{
				const auto Cur = BestByClass.find(Cls);
				if (Cur == BestByClass.end() || Cand.Len < Cur->second.Len)
				{
					BestByClass[Cls] = Cand;
				}
			}
		}

		struct FTightCand
		{
			double Len = 0.0;
			uint64 Cls = 0;
			std::vector<int32> Edges;
		};
		std::vector<FTightCand> Cands;
		FTightenTree Tree;
		int32 LastRoot = -1;

		for (const auto& [ClassBits, Best] : BestByClass)
		{
			if (Best.Source != LastRoot)
			{
				BuildTightenTree(NodeAdj, S.CEdgeLen, Ann, S.NodeCount, Best.Source, Tree);
				LastRoot = Best.Source;
			}

			const FCEdgeEnds E = CEdgeEnds(Best.Edge);

			std::vector<int32> Pa;
			std::vector<int32> Pb;
			bool bBroken = false;

			for (int32 X = E.A; X != Best.Source;)
			{
				if (Tree.PrevNode[X] < 0)
				{
					bBroken = true;
					break;
				}
				Pa.push_back(Tree.PrevEdge[X]);
				X = Tree.PrevNode[X];
			}

			for (int32 X = E.B; !bBroken && X != Best.Source;)
			{
				if (Tree.PrevNode[X] < 0)
				{
					bBroken = true;
					break;
				}
				Pb.push_back(Tree.PrevEdge[X]);
				X = Tree.PrevNode[X];
			}

			if (bBroken)
			{
				continue;
			}

			const std::set<int32> PaSet(Pa.begin(), Pa.end());
			bool bShared = false;
			for (int32 Ei : Pb)
			{
				if (PaSet.count(Ei))
				{
					bShared = true;
					break;
				}
			}

			if (bShared)
			{
				// non-simple loop; another class representative will cover it
				continue;
			}

			FTightCand Cand;
			Cand.Len = Best.Len;
			Cand.Cls = ClassBits;
			Cand.Edges.assign(Pa.rbegin(), Pa.rend());
			Cand.Edges.push_back(Best.Edge);
			Cand.Edges.insert(Cand.Edges.end(), Pb.begin(), Pb.end());

			Cands.push_back(std::move(Cand));
		}

		const auto AssembleOk = [&](const std::vector<int32>& Chain) -> bool
		{
			if (Chain.empty())
			{
				return false;
			}
			FCEdgeEnds E0 = CEdgeEnds(Chain[0]);
			if (Chain.size() > 1)
			{
				const FCEdgeEnds E1 = CEdgeEnds(Chain[1]);
				if (E0.B != E1.A && E0.B != E1.B
					&& (E0.A == E1.A || E0.A == E1.B))
				{
					std::swap(E0.A, E0.B);
				}
			}
			bool bOk = Chain[0] < S.SegCount;
			int32 Cur = E0.B;
			for (size_t i = 1; i < Chain.size(); ++i)
			{
				const FCEdgeEnds E = CEdgeEnds(Chain[i]);
				if (E.A == Cur)
				{
					Cur = E.B;
				}
				else if (E.B == Cur)
				{
					Cur = E.A;
				}
				else
				{
					return false;
				}
				if (Chain[i] >= S.SegCount)
				{
					bOk = false;
				}
			}
			return bOk;
		};

		std::sort(Cands.begin(), Cands.end(),
		          [](const FTightCand& A, const FTightCand& B) { return A.Len < B.Len; });

		const auto HighBit = [](uint64 V)
		{
			int32 Hb = -1;
			for (int32 b = 63; b >= 0; --b)
			{
				if ((V >> b) & 1)
				{
					Hb = b;
					break;
				}
			}
			return Hb;
		};

		std::map<int32, uint64> Basis;
		int32 Tightened = 0;
		int32 Cuttable  = 0;
		double ShortestCuttable = -1.0;
		int32 ShortestCuttableEdges = 0;
		std::string Lens;

		for (const FTightCand& Cand : Cands)
		{
			uint64 V = Cand.Cls;
			bool bNew = false;

			while (V)
			{
				const int32 Hb = HighBit(V);
				const auto It = Basis.find(Hb);
				if (It != Basis.end())
				{
					V ^= It->second;
				}
				else
				{
					Basis.emplace(Hb, V);
					bNew = true;
					break;
				}
			}

			if (!bNew)
			{
				continue;
			}

			++Tightened;

			const bool bCuttable = AssembleOk(Cand.Edges);
			FComplexLedger::FGenerator Kept;
			Kept.Len = Cand.Len;
			Kept.bCuttable = bCuttable;

			if (bCuttable)
			{
				Kept.SegEdges = Cand.Edges;
				++Cuttable;

				if (ShortestCuttable < 0.0 || Cand.Len < ShortestCuttable)
				{
					ShortestCuttable = Cand.Len;
					ShortestCuttableEdges = static_cast<int32>(Cand.Edges.size());
				}
			}

			Ledger.Tightened.push_back(std::move(Kept));

			if (Tightened <= GTightenLogLimit)
			{
				char Buf[48];
				std::snprintf(Buf, sizeof(Buf), "%s%.1f%s", Lens.empty() ? "" : " ", Cand.Len,
				              bCuttable ? "" : "!");
				Lens += Buf;
			}

			if (Tightened == static_cast<int32>(S.Generators.size()))
			{
				break;
			}
		}
		
		int32 RawFallback = 0;
		for (size_t k = 0; k < S.Generators.size(); ++k)
		{
			uint64 V = 1ull << k;

			for (auto It = Basis.rbegin(); It != Basis.rend(); ++It)
			{
				if ((V >> It->first) & 1)
				{
					V ^= It->second;
				}
			}

			if (V)
			{
				Basis.emplace(HighBit(V), V);
				++RawFallback;
			}
		}
		
		JOULE_LOG(Display, Cuts, "%hs tighten: %d/%d classes (%d cuttable, %d raw-fallback) | shortest cuttable %.1f (%d edges) | lens: %hs",
		          Tag, Tightened, static_cast<int32>(S.Generators.size()), Cuttable, RawFallback,
		          ShortestCuttable, ShortestCuttableEdges, Lens.empty() ? "-" : Lens.c_str());
		
		EmitLedgerViz(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag);
	}
}

inline JOULE::FComplexLedger JOULE::FComplexLedger::Build(const FBuildContext& Ctx, const FMesh& Mesh,
                                                   const FSurfaceFaceGraph& G,
                                                   const FComplexShadowData& Shadow, const Vec3& PMin,
                                                   double Scale, int32 Res, int32 LatDepth, const char* Tag)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::FComplexLedger::Build);
	
	FComplexLedger Ledger;
	
	if (G.Edges.empty() || Mesh.NumFaces() == 0)
	{
		return Ledger;
	}
	
	const int32 NV = Mesh.NumVerts();
	const int32 NF = Mesh.NumFaces();
	const double FineToVox = static_cast<double>(1 << LatDepth) / Res;
	
	std::vector<Vec3> Q(NV);
	for (int32 Vert = 0; Vert < NV; ++Vert)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			Q[Vert](k) = (Mesh.VRest(Vert, k) - PMin(k)) * Scale * FineToVox;
		}
	}

	FComplexBuildScratch S;
	BuildMeshReference(Mesh, NV, NF, S);
	BuildNodeRegistry(Mesh, G, Shadow, Q, S);
	TracePlanarSubfaces(Mesh, G, Shadow, Q, NF, S);
	GlueRegions(S);
	WalkBoundaryArcs(Shadow, S);
	
	if (!AuditComplex(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag))
	{
		return Ledger;
	}
	
	if (!BuildTreeCotreeLedger(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag))
	{
		return Ledger;
	}
	
	TightenGenerators(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag);

	return Ledger;
}
