// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Cuts/CutDump.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Solve/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Topology/ComplexLedger.h"
#include "JOULECore/Internal/JOULE/Topology/Dijkstra.h"
#include "JOULECore/Internal/JOULE/Topology/Edge.h"
#include "JOULECore/Internal/JOULE/Topology/Membrane.h"
#include "JOULECore/Internal/JOULE/Topology/PlaneSplit.h"
#include "JOULECore/Internal/JOULE/Topology/Tear.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"
#include "JOULECore/Internal/JOULE/Voxel/LeafGraph.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <deque>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <utility>
#include <vector>

namespace JOULE
{
	struct FChartCutResult
	{
		int32 AddCount = 0;
		std::string Reject;
		FCutVizData Viz;
	};

	inline std::set<uint64> CollectMeshFineCells(const FMesh& Mesh, const Vec3& PMin, double Scale, int32 Res, int32 LatDepth)
	{
		std::set<uint64> FineCells;
		const int32 CPA = 1 << LatDepth;
		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			GenusTriFineCells(Mesh, Tri, PMin, Scale, Res, CPA, FineCells);
		}

		return FineCells;
	}

	inline MatX FineVertexCoords(const FMesh& Mesh, const Vec3& PMin, double Scale, double FineToVox)
	{
		MatX Qf(Mesh.NumVerts(), 3);
		for (int32 Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Qf(Vert, k) = (Mesh.VRest(Vert, k) - PMin(k)) * Scale * FineToVox;
			}
		}

		return Qf;
	}

	inline int32 NearestArrangementNode(const FSurfaceFaceGraph& Arr, const Vec3& SeedQ)
	{
		int32 SeedNode = -1;
		double SeedBest = std::numeric_limits<double>::infinity();
		for (int32 Node = 0; Node < static_cast<int32>(Arr.NodePos.size()); ++Node)
		{
			const double DistSq = (Arr.NodePos[Node] - SeedQ).squaredNorm();
			if (DistSq < SeedBest)
			{
				SeedBest = DistSq;
				SeedNode = Node;
			}
		}

		return SeedNode;
	}

	/** Energy-weighted Dijkstra from the seed node to the nearest boundary node */
	inline int32 RouteCurtainToBoundary(const FMesh& Mesh, const FSurfaceFaceGraph& Arr, const VecX& Sd,
	                                    int32 SeedNode, std::vector<int32>& OutPrevNode,
	                                    std::vector<int32>& OutPrevEdge)
	{
		const int32 NN = static_cast<int32>(Arr.NodePos.size());
		
		std::vector<double> Dist(NN, std::numeric_limits<double>::infinity());
		OutPrevNode.assign(NN, -1);
		OutPrevEdge.assign(NN, -1);
		std::priority_queue<FDistNode> PQ;

		Dist[SeedNode] = 0.0;
		PQ.push({0.0, SeedNode});

		int32 Target = -1;
		while (!PQ.empty())
		{
			const double NegD = PQ.top().Dist;
			const int32 U = PQ.top().Node;
			PQ.pop();

			if (-NegD > Dist[U])
			{
				continue;
			}

			if (Arr.NodeOnBoundary[U] && U != SeedNode)
			{
				Target = U;
				break;
			}

			for (const int32 Ei : Arr.Incident[U].Edges)
			{
				const FArrEdge& E = Arr.Edges[Ei];
				if (Mesh.Field.Cuts.IsCut(E.Face.Depth, E.Face.Axis, E.Face.I))
				{
					continue;
				}

				const int32 W = (E.A == U) ? E.B : E.A;
				const double Exc = (E.Tri >= 0 && E.Tri < static_cast<int32>(Sd.size()))
			                       ? std::max(0.0, Sd(E.Tri) - SD::SDIsometry) : 0.0;
				const double Step = E.Length / (1.0 + Exc);

				if (Dist[U] + Step < Dist[W])
				{
					Dist[W] = Dist[U] + Step;
					OutPrevNode[W] = U;
					OutPrevEdge[W] = Ei;
					PQ.push({-Dist[W], W});
				}
			}
		}

		return Target;
	}

	inline void CollectCurtainFaces(const FSurfaceFaceGraph& Arr, const FLeafGraph& SolveLeafG, int32 Target,
	                                const std::vector<int32>& PrevNode, const std::vector<int32>& PrevEdge,
	                                std::vector<FCutFace>& OutCurtain, std::set<int32>& OutCurtainLeaves)
	{
		for (int32 U = Target; PrevEdge[U] >= 0; U = PrevNode[U])
		{
			const FCutFace& F = Arr.Edges[PrevEdge[U]].Face;
			OutCurtain.push_back(F);

			int32 Hi[3] = {F.I[0], F.I[1], F.I[2]};
			int32 Lo[3] = {Hi[0], Hi[1], Hi[2]};
			Lo[F.Axis] -= 1;

			const int32 La = SolveLeafG.LeafAtCell(Hi[0], Hi[1], Hi[2]);
			const int32 Lb = SolveLeafG.LeafAtCell(Lo[0], Lo[1], Lo[2]);

			if (La >= 0)
			{
				OutCurtainLeaves.insert(La);
			}
			if (Lb >= 0)
			{
				OutCurtainLeaves.insert(Lb);
			}
		}
	}

	inline std::set<FUEdge> InduceCurtainSlit(const FMesh& Mesh, const MatX& Qf,
	                                          const std::vector<FCutFace>& Curtain,
	                                          const FLeafGraph& SolveLeafG, int32 LatDepth,
	                                          const Vec3& PMin, double RootWidth)
	{
		std::set<uint64> CurtainKeys;
		for (const FCutFace& F : Curtain)
		{
			CurtainKeys.insert(FCutSet::Key(F.Depth, F.Axis, F.I));
		}

		std::set<FUEdge> SlitCut;
		for (const auto& [Edge, LeftTri] : Mesh.Edge2Tri)
		{
			const int32 A = Edge.U;
			const int32 B = Edge.V;

			if (A >= B)
			{
				// Each undirected edge once
				continue;
			}

			const std::optional<FCutFace> Face = LeafBoundaryFaceOfEdge(Qf, A, B, LatDepth, SolveLeafG);

			if (!Face || !CurtainKeys.count(FCutSet::Key(Face->Depth, Face->Axis, Face->I)))
			{
				continue;
			}

			const auto T0 = Mesh.Edge2Tri.find({A, B});
			const auto T1 = Mesh.Edge2Tri.find({B, A});
			if (T0 == Mesh.Edge2Tri.end() || T1 == Mesh.Edge2Tri.end())
			{
				// Boundary edge: can't be a surface->membrane crossing
				continue;
			}

			const int32 Axis = Face->Axis;
			const double PlaneWorld = PMin(Axis) + static_cast<double>(Face->I[Axis]) * RootWidth / static_cast<double>(int64(1) << Face->Depth);

			auto CenAxis = [&](int32 Tri)
			{
				return (Mesh.VRest(Mesh.F(Tri, 0), Axis) + Mesh.VRest(Mesh.F(Tri, 1), Axis)
				        + Mesh.VRest(Mesh.F(Tri, 2), Axis)) / 3.0;
			};

			if ((CenAxis(T0->second) - PlaneWorld) * (CenAxis(T1->second) - PlaneWorld) < 0.0)
			{
				SlitCut.insert(MakeUEdge(A, B));
			}
		}

		return SlitCut;
	}

	inline std::set<FUEdge> ExtractSlitRidge(const FMesh& Mesh, const std::set<FUEdge>& SlitCut, int32 SeedVert,
	                                         std::string& OutReject)
	{
		std::map<int32, std::vector<int32>> Adj;
		std::set<int32> CutVerts;

		for (const FUEdge& E : SlitCut)
		{
			Adj[E.U].push_back(E.V);
			Adj[E.V].push_back(E.U);
			CutVerts.insert(E.U);
			CutVerts.insert(E.V);
		}

		const Vec3 SeedPos = Mesh.VRest.row(SeedVert).transpose();

		int32 Tip = -1;
		double TipBest = std::numeric_limits<double>::infinity();
		for (const int32 Vert : CutVerts)
		{
			const double DistSq = (Mesh.VRest.row(Vert).transpose() - SeedPos).squaredNorm();
			if (DistSq < TipBest)
			{
				TipBest = DistSq;
				Tip = Vert;
			}
		}
		if (Tip < 0)
		{
			OutReject = "chart-arr: no induced ridge";
			return {};
		}

		// BFS from the tip; the farthest reachable vertex is the ridge far-end, and Prev gives a SIMPLE path
		// back to the tip (the BFS tree is acyclic, so loops/branches in the arc are dropped).
		std::map<int32, int32> Prev;
		std::map<int32, int32> Dist;
		std::deque<int32> BQ;

		Prev[Tip] = Tip;
		Dist[Tip] = 0;
		BQ.push_back(Tip);

		int32 Far  = Tip;
		int32 FarD = 0;
		while (!BQ.empty())
		{
			const int32 U = BQ.front();
			BQ.pop_front();

			if (Dist[U] > FarD)
			{
				FarD = Dist[U];
				Far = U;
			}

			for (const int32 W : Adj[U])
			{
				if (!Prev.count(W))
				{
					Prev[W] = U;
					Dist[W] = Dist[U] + 1;
					BQ.push_back(W);
				}
			}
		}

		std::set<FUEdge> ArcEdges;
		for (int32 U = Far; U != Tip; U = Prev[U])
		{
			ArcEdges.insert(MakeUEdge(U, Prev[U]));
		}

		if (ArcEdges.empty())
		{
			OutReject = "chart-arr: degenerate ridge (single vertex)";
		}

		return ArcEdges;
	}

	inline bool ConnectRidgeToBoundary(const FBuildContext& Ctx, const FMesh& Mesh,
	                                   const std::set<FUEdge>& ArcEdges, const MatX& Qf,
	                                   const FLeafGraph& SolveLeafG, int32 LatDepth,
	                                   std::set<FUEdge>& OutSlitCut, std::string& OutReject)
	{
		const FOnFaceEdgePredicate ArrOnFace{&Qf, LatDepth, &SolveLeafG};
		std::optional<std::set<FUEdge>> CutOpt = ConnectToBoundaryImpl(Ctx, Mesh, ArcEdges, SeamEdgesOf(Mesh), &Qf, &ArrOnFace, /*bAvoidPriorSeams*/ true);

		if (!CutOpt)
		{
			CutOpt = ConnectToBoundaryImpl(Ctx, Mesh, ArcEdges, SeamEdgesOf(Mesh), nullptr, nullptr, /*bAvoidPriorSeams*/ true);
		}

		if (!CutOpt)
		{
			OutReject = "chart-arr: ridge could not reach the boundary";
			return false;
		}

		OutSlitCut = std::move(*CutOpt);
		return true;
	}

	inline FCutVizData BuildChartCutMembraneViz(const FMesh& Mesh, int32 CutsBefore, const Vec3& PMin,
	                                            int32 Res, double Scale)
	{
		FCutVizData Viz;
		const std::vector<FCutFace>& AllCuts = Mesh.Field.Cuts.All();
		for (int32 i = CutsBefore; i < static_cast<int32>(AllCuts.size()); ++i)
		{
			Viz.Membrane.push_back(CutFaceQuad(AllCuts[i], PMin, Res, Scale));
		}

		return Viz;
	}

	/** Arrangement cut, not mesh-space */
	inline FChartCutResult GridChartCutArrangement(const FBuildContext& Ctx, FMesh& Mesh, int32 SeedVert)
	{
		FChartCutResult Result;

		if (Mesh.NumFaces() == 0 || SeedVert < 0 || SeedVert >= Mesh.NumVerts())
		{
			Result.Reject = "chart-arr: empty mesh or bad seed";
			return Result;
		}

		const FVoxelGrid Frame = GridFrameOf(Mesh);
		const int32 Res = Frame.Res;
		const double Scale = Frame.Scale;
		const Vec3 PMin = Frame.PMin;
		const int32 LatDepth = LatticeDepth(Mesh);
		const double Extent = (Mesh.VRest.colwise().maxCoeff() - Mesh.VRest.colwise().minCoeff()).maxCoeff();
		const double FineToVox = static_cast<double>(1 << LatDepth) / Res;

		// Build leaf graph
		const std::set<uint64> FineCells = CollectMeshFineCells(Mesh, PMin, Scale, Res, LatDepth);
		const FLeafGraph SolveLeafG = BuildUniformCellGraph(FineCells, LatDepth);

		// Build the surface face arrangement
		const FSurfaceFaceGraph Arr = BuildSurfaceFaceArrangement(Ctx, Mesh, PMin, Scale, Res, LatDepth);
		if (Arr.Edges.empty())
		{
			Result.Reject = "chart-arr: empty arrangement";
			return Result;
		}

		const VecX Sd = SD::EnergyPerElem(Mesh, Mesh.V);

		// Seed = arrangement node nearest the seed vertex (in vox coords).
		Vec3 SeedQ;
		for (int32 k = 0; k < 3; ++k)
		{
			SeedQ(k) = (Mesh.VRest(SeedVert, k) - PMin(k)) * Scale * FineToVox;
		}

		// Find the closest node
		const int32 SeedNode = NearestArrangementNode(Arr, SeedQ);
		if (SeedNode < 0)
		{
			Result.Reject = "chart-arr: no seed node";
			return Result;
		}

		// Must always connect to boundary
		std::vector<int32> PrevNode;
		std::vector<int32> PrevEdge;
		const int32 Target = RouteCurtainToBoundary(Mesh, Arr, Sd, SeedNode, PrevNode, PrevEdge);
		if (Target < 0)
		{
			Result.Reject = "chart-arr: no path to boundary on arrangement";
			return Result;
		}

		// Get curtain
		std::vector<FCutFace> Curtain;
		std::set<int32> CurtainLeaves;
		CollectCurtainFaces(Arr, SolveLeafG, Target, PrevNode, PrevEdge, Curtain, CurtainLeaves);

		// Cut into the mesh
		ConformToLeaves(Mesh, SolveLeafG, LatDepth, PMin, Scale, Res, CurtainLeaves, GPatchBoxEpsFrac * Extent);
		Mesh.ComputeFeatures();

		const MatX Qf = FineVertexCoords(Mesh, PMin, Scale, FineToVox);
		const double RootWidth = Res / Scale;

		std::set<FUEdge> SlitCut = InduceCurtainSlit(Mesh, Qf, Curtain, SolveLeafG, LatDepth, PMin, RootWidth);
		if (SlitCut.empty())
		{
			Result.Reject = "chart-arr: empty induced arc (curtain not on a conformed edge)";
			return Result;
		}

		// Grow the ridge
		const std::set<FUEdge> ArcEdges = ExtractSlitRidge(Mesh, SlitCut, SeedVert, Result.Reject);
		if (ArcEdges.empty())
		{
			return Result;
		}

		if (!ConnectRidgeToBoundary(Ctx, Mesh, ArcEdges, Qf, SolveLeafG, LatDepth, SlitCut, Result.Reject))
		{
			return Result;
		}

		const MatXi Vc = SampleVoxels(Mesh, PMin, Scale, Res);
		const int32 CutsBefore = Mesh.Field.Cuts.Num();
		std::map<int32, int32> CopyOf;

		GenusTearAlongArc(Mesh, SlitCut, Vc, &CopyOf);
		RecordLipSideMembrane(Mesh, SolveLeafG, LatDepth, Res, CopyOf, SlitCut, Qf);

		Result.AddCount = Mesh.Field.Cuts.Num() - CutsBefore;
		Result.Viz = BuildChartCutMembraneViz(Mesh, CutsBefore, PMin, Res, Scale);

		JOULE_LOG(Display, ChartArr, "Arrangement: %d nodes/%d edges -> %d curtain faces -> %d slit edges, %d lip pairs -> %d cut faces (disk=%hs)",
		          static_cast<int32>(Arr.NodePos.size()), static_cast<int32>(Arr.Edges.size()),
		          static_cast<int32>(Curtain.size()), static_cast<int32>(SlitCut.size()),
		          static_cast<int32>(CopyOf.size()), Result.AddCount,
		          (IsManifoldBoundary(Mesh) && BoundaryLoops(Mesh).size() == 1) ? "yes" : "NO");

		Mesh.Field.Invalidate(EFieldInvalidate::CutsWithRefine);
		Mesh.ComputeFeatures();

		return Result;
	}

	inline FChartCutResult RegionSlitCut(const FBuildContext& Ctx, FMesh& Mesh, FSlit S)
	{
		JOULE_CHECK(S.SeedVert >= 0);
		return GridChartCutArrangement(Ctx, Mesh, S.SeedVert);
	}
}
