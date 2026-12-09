// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Cuts/GenusCut.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Cuts/CutDump.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/ChartField.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULECore/Internal/JOULE/Mesh/Repair.h"
#include "JOULECore/Internal/JOULE/Topology/ArcRealization.h"
#include "JOULECore/Internal/JOULE/Topology/ComplexLedger.h"
#include "JOULECore/Internal/JOULE/Topology/Homology.h"
#include "JOULECore/Internal/JOULE/Topology/Membrane.h"
#include "JOULECore/Internal/JOULE/Topology/Tear.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Async/ParallelFor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

static constexpr int32 GMinGenusCutFaces = 4;
static constexpr size_t GMinHandleCycleVerts = 3;

namespace JOULE
{
	static bool MeshGenusCut(const FBuildContext& Ctx, FChart& Chart, const std::vector<int32>& HandleCycle, FVizSink* Sink)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MeshGenusCut);

		const FMesh& Mesh = Chart.Mesh;

		// Close the cycle into an edge loop
		std::set<FUEdge> Arc;
		for (size_t i = 0; i < HandleCycle.size(); ++i)
		{
			const int32 A = HandleCycle[i];
			const int32 B = HandleCycle[(i + 1) % HandleCycle.size()];
			if (A != B)
			{
				Arc.insert(MakeUEdge(A, B));
			}
		}

		if (!PruneArcToRegular(Arc))
		{
			JOULE_LOG(Warning, GenusArr, "Mesh fallback: handle cycle not a clean loop (%d verts)", static_cast<int32>(HandleCycle.size()));
			return false;
		}

		bool bManifoldBefore = true;
		const int32 GenusBefore = UndirectedGenusOf(Mesh, &bManifoldBefore);

		const FVoxelGrid Frame = GridFrameOf(Ctx, Chart);
		FChart Trial = Chart.Copy();
		const MatXi Vc = SampleVoxels(Trial.Mesh, Frame.PMin, Frame.Scale, Frame.Res);
		GenusTearAlongArc(Trial, Arc, Vc);

		// Same gates as the ledger path
		bool bManifoldAfter = true;
		const int32 GenusAfter = UndirectedGenusOf(Trial.Mesh, &bManifoldAfter);
		if ((!bManifoldAfter && bManifoldBefore) || GenusAfter != GenusBefore - 1 || NumComponents(Trial.Mesh) != NumComponents(Mesh))
		{
			JOULE_LOG(Warning, GenusArr, "Mesh fallback: tear rejected (genus %d -> %d, manifold %d, comps %d -> %d)",
			          GenusBefore, GenusAfter, bManifoldAfter ? 1 : 0, NumComponents(Mesh), NumComponents(Trial.Mesh));
			return false;
		}

		std::vector<std::array<Vec3, 2>> Segments;
		for (const FUEdge& Edge : Arc)
		{
			Segments.push_back({Mesh.VRest.row(Edge.U).transpose(), Mesh.VRest.row(Edge.V).transpose()});
		}

		Chart.Replace(std::move(Trial));

		for (const std::array<Vec3, 2>& Segment : Segments)
		{
			Chart.Topology.AddOffGridSegment(Segment);
		}

		JOULE_LOG(Warning, GenusArr, "Mesh fallback: genus %d -> %d (%d tear edges, all off-grid)", GenusBefore, GenusAfter, static_cast<int32>(Arc.size()));

		Chart.Field.Invalidate(EFieldInvalidate::CutsWithRefine);
		DumpGenusPostCut(Ctx, Chart, {}, Arc, "genus-mesh", GenusBefore, GenusAfter, Sink);

		return true;
	}

	bool BulkMeshGenusCut(const FBuildContext& Ctx, FChart& Chart, const std::vector<FHandleCycle>& Loops)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BulkMeshGenusCut);

		const FMesh& Mesh = Chart.Mesh;

		// The loops share the basis tree, so their union is a cut graph
		std::set<FUEdge> Graph;
		for (const FHandleCycle& Loop : Loops)
		{
			for (size_t i = 0; i < Loop.Verts.size(); ++i)
			{
				const int32 A = Loop.Verts[i];
				const int32 B = Loop.Verts[(i + 1) % Loop.Verts.size()];
				if (A != B)
				{
					Graph.insert(MakeUEdge(A, B));
				}
			}
		}

		if (Graph.empty())
		{
			return false;
		}

		bool bManifoldBefore = true;
		const int32 GenusBefore = UndirectedGenusOf(Mesh, &bManifoldBefore);

		const FVoxelGrid Frame = GridFrameOf(Ctx, Chart);
		FChart Trial = Chart.Copy();
		const MatXi Vc = SampleVoxels(Trial.Mesh, Frame.PMin, Frame.Scale, Frame.Res);
		GenusTearAlongArc(Trial, Graph, Vc);

		// Branch points of the graph on the boundary leave pinches the genus count misreads
		MakeManifold(Trial.Mesh, Trial.Topology);

		bool bManifoldAfter = true;
		const int32 GenusAfter = UndirectedGenusOf(Trial.Mesh, &bManifoldAfter);
		if ((!bManifoldAfter && bManifoldBefore) || GenusAfter >= GenusBefore || NumComponents(Trial.Mesh) != NumComponents(Mesh))
		{
			JOULE_LOG(Display, GenusArr, "Bulk mesh cut rejected (genus %d -> %d, manifold %d, comps %d -> %d)",
			          GenusBefore, GenusAfter, bManifoldAfter ? 1 : 0, NumComponents(Mesh), NumComponents(Trial.Mesh));
			return false;
		}

		std::vector<std::array<Vec3, 2>> Segments;
		for (const FUEdge& Edge : Graph)
		{
			Segments.push_back({Mesh.VRest.row(Edge.U).transpose(), Mesh.VRest.row(Edge.V).transpose()});
		}

		Chart.Replace(std::move(Trial));

		for (const std::array<Vec3, 2>& Segment : Segments)
		{
			Chart.Topology.AddOffGridSegment(Segment);
		}

		JOULE_LOG(Display, GenusArr, "Bulk mesh cut: genus %d -> %d over %d loop(s), %d tear edges", GenusBefore, GenusAfter, static_cast<int32>(Loops.size()),
		          static_cast<int32>(Graph.size()));
		Chart.Field.Invalidate(EFieldInvalidate::CutsWithRefine);

		return true;
	}

	FGenusLedgerPrep PrepareGenusLedger(const FBuildContext& Ctx, FChart& Chart, FVizSink* Sink)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PrepareGenusLedger);

		FGenusLedgerPrep Prep;
		if (Chart.Mesh.NumFaces() < GMinGenusCutFaces)
		{
			return Prep;
		}

		Prep.Frame = GridFrameOf(Ctx, Chart);
		Prep.LatDepth = Chart.LatticeDepth(Ctx);

		// Build the surface face arrangement
		Prep.Arr = BuildSurfaceFaceArrangement(
			Ctx,
			Chart.Mesh,
			Prep.Frame.PMin,
			Prep.Frame.Scale,
			Prep.Frame.Res,
			Prep.LatDepth,
			&Prep.Shadow
		);

		// Then build the ledger, giving us safe traversal in a unified space
		if (!Prep.Arr.Edges.empty())
		{
			Prep.Ledger = FComplexLedger::Build(
				Ctx,
				Chart.Mesh,
				Prep.Arr,
				Prep.Shadow,
				Prep.Frame.PMin,
				Prep.Frame.Scale,
				Prep.Frame.Res,
				Prep.LatDepth,
				"[genus-arr]",
				Sink
			);
		}

		Prep.bPrepared = true;

		return Prep;
	}

	int32 GridGenusCutArrangement(const FBuildContext& Ctx, FChart& Chart, const std::vector<int32>& HandleCycle, const FGenusLedgerPrep& Prep, FVizSink* Sink)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GridGenusCutArrangement);

		FMesh& Mesh = Chart.Mesh;
		if (HandleCycle.size() < GMinHandleCycleVerts || Mesh.NumFaces() < GMinGenusCutFaces || !Prep.bPrepared)
		{
			return 0;
		}

		const int32 Res = Prep.Frame.Res;
		const double Scale = Prep.Frame.Scale;
		const Vec3 PMin = Prep.Frame.PMin;
		const int32 LatDepth = Prep.LatDepth;
		const FSurfaceFaceGraph& Arr = Prep.Arr;
		const FComplexLedger& Ledger = Prep.Ledger;

		if (Arr.Edges.empty())
		{
			JOULE_LOG(Display, GenusArr, "REJECT (ledger): empty arrangement (component below grid resolution)");
			return 0;
		}

		if (!Ledger.bAuditOk)
		{
			JOULE_LOG(Display, GenusArr, "REJECT (ledger): audit withheld the ledger");
			return 0;
		}

		// TODO: Hack...
		bool bManifoldBefore = true;
		const int32 GenusBefore = UndirectedGenusOf(Mesh, &bManifoldBefore);

		if (Ledger.HandleClasses == 0)
		{
			JOULE_LOG(Display, GenusArr, "REJECT (ledger): no handle class at genus %d (handle below grid resolution)", GenusBefore);
			return 0;
		}

		int32 Tried = 0;
		int32 Committed = 0;

		// Charts replaced by accepted trials, torn down off the main thread at the end
		std::vector<FChart> Retired;
		int32 GenusNow = GenusBefore;
		bool bManifoldNow = bManifoldBefore;

		// One ledger serves every handle: a generator crossing an earlier cut fails the genus gate
		for (const FComplexLedger::FGenerator& Gen : Ledger.Tightened)
		{
			if (GenusNow == 0)
			{
				break;
			}

			if (!Gen.bCuttable)
			{
				continue;
			}

			++Tried;

			const std::vector<FEmbedSegment> Segments = SegmentsOfPath(Arr, Gen.SegEdges);
			const std::vector<FCutFace> PathFaces = FacesOfPath(Segments);
			
			// Trial chart
			FChart Trial = Chart.Copy();

			// Try to cut the faces along the path
			std::vector<FRealizeMiss> Misses;
			std::set<FUEdge> Arc = RealizeCutFaces(Trial, PathFaces, PMin, Scale, Res, LatDepth, &Misses);
			if (Arc.empty())
			{
				JOULE_LOG(Display, GenusArr, "Ledger gen len %.1f: realize collected no edge (%d path faces) -> next", Gen.Len, static_cast<int32>(PathFaces.size()));
				continue;
			}

			// Gap evidence on reject: near-miss edges TOUCHING the collected arc are the candidate
			// bridges across its breaks, each logged with the collect check that rejected it.
			const std::set<FUEdge> Collected = Arc;

			const int32 CollectedCount = static_cast<int32>(Arc.size());
			
			std::set<FUEdge> BridgeEdges;
			
			// Prune to loop, if this fails we may be subject to sub-cell features
			bool bLoopOk = PruneArcToRegular(Arc);
			if (!bLoopOk)
			{
				JOULE_LOG(Warning, GenusArr, "Invalid arc, cutting in mesh space instead, may result in bad volumetric coupling");
				
				// It failed, so let's cut in mesh space instead
				// This is less than ideal, but better than failing completely
				std::set<FUEdge> Loop = BridgeArcToLoopOnMesh(Trial.Mesh, Collected);
				
				// Now, prune it again
				if (!Loop.empty() && PruneArcToRegular(Loop))
				{
					JOULE_LOG(Display, GenusArr, "Ledger gen len %.1f: loop closed off-grid (%d collected -> %d loop edges incl. bridge)",
					          Gen.Len, CollectedCount, static_cast<int32>(Loop.size()));
					
					// Keep track of the edges for flagging
					for (const FUEdge& Edge : Loop)
					{
						if (Collected.find(Edge) == Collected.end())
						{
							BridgeEdges.insert(Edge);
						}
					}
					
					Arc = std::move(Loop);
					bLoopOk = true;
				}
			}

			// Still failed?
			if (!bLoopOk)
			{
				JOULE_LOG(Display, GenusArr, "Ledger gen len %.1f: realized arc not a clean loop union (%d path faces, %d collected -> %d pruned) -> next",
				          Gen.Len, static_cast<int32>(PathFaces.size()), CollectedCount,
				          static_cast<int32>(Arc.size()));
				continue;
			}

			const MatXi Vc = SampleVoxels(Trial.Mesh, PMin, Scale, Res);
			GenusTearAlongArc(Trial, Arc, Vc);

			// Gates: the tear must stay manifold, drop exactly one handle, and split nothing
			bool bManifoldAfter = true;
			const int32 GenusAfter = UndirectedGenusOf(Trial.Mesh, &bManifoldAfter);
			if (!bManifoldAfter && bManifoldNow)
			{
				JOULE_LOG(Display, GenusArr, "Ledger gen len %.1f: non-manifold tear (arc %d edges) -> next",
				          Gen.Len, static_cast<int32>(Arc.size()));
				continue;
			}

			// Expected a single genus drop
			if (GenusAfter != GenusNow - 1 || NumComponents(Trial.Mesh) != NumComponents(Mesh))
			{
				JOULE_LOG(Display, GenusArr, "Ledger gen len %.1f: genus %d -> %d (wanted %d), comps %d -> %d -> next",
				          Gen.Len, GenusNow, GenusAfter, GenusNow - 1, NumComponents(Mesh),
				          NumComponents(Trial.Mesh));
				continue;
			}

			JOULE_LOG(Display, GenusArr, "OK (ledger): genus %d -> %d (generator len %.1f, %d segments -> %d path faces -> %d tear edges)",
			          GenusNow, GenusAfter, Gen.Len, static_cast<int32>(Segments.size()),
			          static_cast<int32>(PathFaces.size()), static_cast<int32>(Arc.size()));

			// Accept the trial
			std::swap(Chart, Trial);
			Retired.push_back(std::move(Trial));

			// Keep track of the cuts
			for (const FCutFace& Face : PathFaces)
			{
				Chart.Topology.AddCut(Face);
			}

			// Keep track of mesh-space cuts
			for (const FUEdge& Edge : BridgeEdges)
			{
				if (EdgeOnRecordedCutFace(Mesh, Chart.Topology.Cuts(), Edge, PMin, Scale, Res))
				{
					continue;
				}

				Chart.Topology.AddOffGridSegment({Mesh.VRest.row(Edge.U).transpose(), Mesh.VRest.row(Edge.V).transpose()});
			}

			Chart.Field.Invalidate(EFieldInvalidate::CutsWithRefine);
			DumpGenusPostCut(Ctx, Chart, PathFaces, Arc, "genus", GenusNow, GenusAfter, Sink);

			GenusNow = GenusAfter;
			bManifoldNow = bManifoldAfter;
			++Committed;
		}

		ParallelFor(static_cast<int32>(Retired.size()), [&Retired](int32 i)
		{
			FChart Dropped = std::move(Retired[i]);
		});

		if (Committed > 0)
		{
			return Committed;
		}

		// Nothing found
		JOULE_LOG(Display, GenusArr, "REJECT (ledger): no generator commits (%d cuttable tried of %d classes)", Tried, Ledger.HandleClasses);

		return 0;
	}

	struct FShortLoopCandidate
	{
		/** Rest length of the cycle */
		double Length = 0.0;

		/** Shortest-path root */
		int32 Root = -1;

		/** Non-tree edge tail */
		int32 U = -1;

		/** Non-tree edge head */
		int32 W = -1;
	};

	struct FShortLoopGraph
	{
		/** Vertex -> neighbours */
		std::vector<std::vector<int32>> Adj;

		/** Undirected edge key -> its two faces */
		std::unordered_map<int64, std::array<int32, 2>> EdgeFaces;

		/** Vertex count */
		int64 NumVerts = 0;
	};

	static int64 ShortEdgeKey(const FShortLoopGraph& Graph, int32 A, int32 B)
	{
		return std::min(A, B) * Graph.NumVerts + std::max(A, B);
	}

	static FShortLoopGraph BuildShortLoopGraph(const FMesh& Mesh)
	{
		FShortLoopGraph Graph;
		Graph.NumVerts = Mesh.NumVerts();
		Graph.Adj.resize(Mesh.NumVerts());

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 A = Mesh.F(Tri, Corner);
				const int32 B = Mesh.F(Tri, (Corner + 1) % 3);
				auto [It, bNew] = Graph.EdgeFaces.try_emplace(ShortEdgeKey(Graph, A, B), std::array<int32, 2>{Tri, -1});
				if (bNew)
				{
					Graph.Adj[A].push_back(B);
					Graph.Adj[B].push_back(A);
				}

				else
				{
					It->second[1] = Tri;
				}
			}
		}

		return Graph;
	}

	/** Cutting along a non-separating cycle keeps the surface whole and removes a handle */
	static bool IsNonSeparating(const FMesh& Mesh, const FShortLoopGraph& Graph, const std::vector<int32>& Cycle)
	{
		std::unordered_set<int64> Blocked;
		for (size_t i = 0; i < Cycle.size(); ++i)
		{
			Blocked.insert(ShortEdgeKey(Graph, Cycle[i], Cycle[(i + 1) % Cycle.size()]));
		}

		const auto It = Graph.EdgeFaces.find(ShortEdgeKey(Graph, Cycle[0], Cycle[1]));
		if (It == Graph.EdgeFaces.end() || It->second[1] < 0)
		{
			return false;
		}

		// Flood both sides at once: they meet on a non-separating cycle, one runs dry on a separating one
		std::vector<int8> Side(Mesh.NumFaces(), -1);
		std::array<std::vector<int32>, 2> Queues;
		for (int32 S = 0; S < 2; ++S)
		{
			Side[It->second[S]] = static_cast<int8>(S);
			Queues[S].push_back(It->second[S]);
		}

		std::array<size_t, 2> Heads = {0, 0};
		for (;;)
		{
			for (int32 S = 0; S < 2; ++S)
			{
				if (Heads[S] == Queues[S].size())
				{
					return false;
				}

				const int32 Tri = Queues[S][Heads[S]++];
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int64 Key = ShortEdgeKey(Graph, Mesh.F(Tri, Corner), Mesh.F(Tri, (Corner + 1) % 3));
					if (Blocked.count(Key))
					{
						continue;
					}

					const std::array<int32, 2>& Faces = Graph.EdgeFaces.at(Key);
					const int32 Next = Faces[0] == Tri ? Faces[1] : Faces[0];
					if (Next < 0)
					{
						continue;
					}

					if (Side[Next] == 1 - S)
					{
						return true;
					}

					if (Side[Next] < 0)
					{
						Side[Next] = static_cast<int8>(S);
						Queues[S].push_back(Next);
					}
				}
			}
		}
	}

	struct FShortLoopQueued
	{
		friend bool operator>(const FShortLoopQueued& X, const FShortLoopQueued& Y)
		{
			return X.Dist != Y.Dist ? X.Dist > Y.Dist : X.Vert > Y.Vert;
		}

		/** Tentative distance from the root */
		double Dist = 0.0;

		/** Queued vertex */
		int32 Vert = -1;
	};

	static double RestEdgeLen(const FMesh& Mesh, int32 A, int32 B)
	{
		return (Mesh.VRest.row(A) - Mesh.VRest.row(B)).norm();
	}

	double ShortestGenusLoop(const FMesh& Mesh, const std::vector<FHandleCycle>& Loops, double MaxLength, std::vector<int32>& OutCycle)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ShortestGenusLoop);

		OutCycle.clear();
		const FShortLoopGraph Graph = BuildShortLoopGraph(Mesh);
		const int32 NumVerts = Mesh.NumVerts();

		std::set<int32> Roots;
		for (const FHandleCycle& Loop : Loops)
		{
			Roots.insert(Loop.Verts.begin(), Loop.Verts.end());
		}

		// Bounded shortest-path trees from every vertex on a handle loop; each non-tree edge closes a candidate cycle
		std::vector<double> Dist(NumVerts, std::numeric_limits<double>::infinity());
		std::vector<int32> Parent(NumVerts, -1);
		std::vector<int32> Touched;
		std::vector<FShortLoopCandidate> Candidates;
		std::map<int32, std::vector<std::array<int32, 2>>> TreeOf;
		for (const int32 Root : Roots)
		{
			for (const int32 Vert : Touched)
			{
				Dist[Vert] = std::numeric_limits<double>::infinity();
				Parent[Vert] = -1;
			}

			Touched.clear();
			std::priority_queue<FShortLoopQueued, std::vector<FShortLoopQueued>, std::greater<FShortLoopQueued>> Queue;
			Dist[Root] = 0.0;
			Touched.push_back(Root);
			Queue.push({0.0, Root});
			while (!Queue.empty())
			{
				const auto [D, Vert] = Queue.top();
				Queue.pop();
				if (D > Dist[Vert])
				{
					continue;
				}

				for (const int32 Next : Graph.Adj[Vert])
				{
					const double ND = D + RestEdgeLen(Mesh, Vert, Next);
					if (ND < Dist[Next] && ND <= 0.5 * MaxLength)
					{
						if (std::isinf(Dist[Next]))
						{
							Touched.push_back(Next);
						}

						Dist[Next] = ND;
						Parent[Next] = Vert;
						Queue.push({ND, Next});
					}
				}
			}

			bool bAny = false;
			for (const int32 Vert : Touched)
			{
				for (const int32 Next : Graph.Adj[Vert])
				{
					if (Vert < Next && !std::isinf(Dist[Next]) && Parent[Next] != Vert && Parent[Vert] != Next)
					{
						const double Length = Dist[Vert] + Dist[Next] + RestEdgeLen(Mesh, Vert, Next);
						if (Length <= MaxLength)
						{
							Candidates.push_back({Length, Root, Vert, Next});
							bAny = true;
						}
					}
				}
			}

			if (bAny)
			{
				std::vector<std::array<int32, 2>>& Tree = TreeOf[Root];
				for (const int32 Vert : Touched)
				{
					Tree.push_back({Vert, Parent[Vert]});
				}
			}
		}

		std::sort(Candidates.begin(), Candidates.end(), [](const FShortLoopCandidate& A, const FShortLoopCandidate& B) { return A.Length < B.Length; });

		// Shortest first: the first non-separating cycle is the cut
		std::set<FEdge> Tried;
		for (const FShortLoopCandidate& Cand : Candidates)
		{
			if (!Tried.insert(FEdge{Cand.U, Cand.W}).second)
			{
				continue;
			}

			std::unordered_map<int32, int32> Par;
			for (const std::array<int32, 2>& Link : TreeOf[Cand.Root])
			{
				Par[Link[0]] = Link[1];
			}

			std::vector<int32> PathU;
			std::vector<int32> PathW;
			for (int32 Vert = Cand.U; Vert >= 0; Vert = Par[Vert])
			{
				PathU.push_back(Vert);
			}

			for (int32 Vert = Cand.W; Vert >= 0; Vert = Par[Vert])
			{
				PathW.push_back(Vert);
			}

			// Trim the shared stretch towards the root
			while (PathU.size() > 1 && PathW.size() > 1 && PathU[PathU.size() - 2] == PathW[PathW.size() - 2])
			{
				PathU.pop_back();
				PathW.pop_back();
			}

			std::vector<int32> Cycle(PathU.begin(), PathU.end());
			Cycle.insert(Cycle.end(), PathW.rbegin() + 1, PathW.rend());
			if (Cycle.size() >= GMinHandleCycleVerts && IsNonSeparating(Mesh, Graph, Cycle))
			{
				OutCycle = std::move(Cycle);
				return Cand.Length;
			}
		}

		return -1.0;
	}

	bool ShortMeshGenusCut(const FBuildContext& Ctx, FChart& Chart, const std::vector<FHandleCycle>& Loops, double MaxLength)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ShortMeshGenusCut);

		const FMesh& Mesh = Chart.Mesh;
		std::vector<int32> Cycle;
		const double Length = ShortestGenusLoop(Mesh, Loops, MaxLength, Cycle);
		if (Length < 0.0)
		{
			JOULE_LOG(Display, GenusArr, "Short mesh cut: no genus-reducing loop within %.4g -> lattice cut", MaxLength);
			return false;
		}

		std::set<FUEdge> Arc;
		for (size_t i = 0; i < Cycle.size(); ++i)
		{
			Arc.insert(MakeUEdge(Cycle[i], Cycle[(i + 1) % Cycle.size()]));
		}

		bool bManifoldBefore = true;
		const int32 GenusBefore = UndirectedGenusOf(Mesh, &bManifoldBefore);

		const FVoxelGrid Frame = GridFrameOf(Ctx, Chart);
		FChart Trial = Chart.Copy();
		const MatXi Vc = SampleVoxels(Trial.Mesh, Frame.PMin, Frame.Scale, Frame.Res);
		GenusTearAlongArc(Trial, Arc, Vc);
		MakeManifold(Trial.Mesh, Trial.Topology);

		bool bManifoldAfter = true;
		const int32 GenusAfter = UndirectedGenusOf(Trial.Mesh, &bManifoldAfter);
		if ((!bManifoldAfter && bManifoldBefore) || GenusAfter >= GenusBefore || NumComponents(Trial.Mesh) != NumComponents(Mesh))
		{
			JOULE_LOG(Display, GenusArr, "Short mesh cut rejected (genus %d -> %d, manifold %d, comps %d -> %d)",
			          GenusBefore, GenusAfter, bManifoldAfter ? 1 : 0, NumComponents(Mesh), NumComponents(Trial.Mesh));
			return false;
		}

		std::vector<std::array<Vec3, 2>> Segments;
		for (const FUEdge& Edge : Arc)
		{
			Segments.push_back({Mesh.VRest.row(Edge.U).transpose(), Mesh.VRest.row(Edge.V).transpose()});
		}

		Chart.Replace(std::move(Trial));

		for (const std::array<Vec3, 2>& Segment : Segments)
		{
			Chart.Topology.AddOffGridSegment(Segment);
		}

		JOULE_LOG(Display, GenusArr, "Short mesh cut: genus %d -> %d, loop of %d edges, length %.4g (%.2f of the limit)", GenusBefore, GenusAfter,
		          static_cast<int32>(Arc.size()), Length, Length / MaxLength);
		Chart.Field.Invalidate(EFieldInvalidate::CutsWithRefine);

		return true;
	}

	int32 GridGenusCut(const FBuildContext& Ctx, FChart& Chart, const std::vector<FHandleCycle>& Loops, const FGenusLedgerPrep& Prep, FVizSink* Sink)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GridGenusCut);

		if (Loops.empty() || Loops[0].Verts.size() < GMinHandleCycleVerts || Chart.Mesh.NumFaces() < GMinGenusCutFaces)
		{
			return 0;
		}

		if (const int32 Committed = GridGenusCutArrangement(Ctx, Chart, Loops[0].Verts, Prep, Sink); Committed > 0)
		{
			return Committed;
		}

		// Genus must always drop: any arrangement-path failure falls back to mesh-space cuts, shortest handle cycle first
		constexpr int32 MaxMeshAttempts = 32;
		for (int32 i = 0; i < static_cast<int32>(Loops.size()) && i < MaxMeshAttempts; ++i)
		{
			if (MeshGenusCut(Ctx, Chart, Loops[i].Verts, Sink))
			{
				return 1;
			}
		}

		return 0;
	}
}
