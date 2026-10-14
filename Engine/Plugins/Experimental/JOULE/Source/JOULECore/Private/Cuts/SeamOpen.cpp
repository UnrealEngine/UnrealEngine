// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Cuts/SeamOpen.h"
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
#include "JOULECore/Internal/JOULE/Topology/ArcRealization.h"
#include "JOULECore/Internal/JOULE/Topology/ComplexLedger.h"
#include "JOULECore/Internal/JOULE/Topology/Dijkstra.h"
#include "JOULECore/Internal/JOULE/Topology/Membrane.h"
#include "JOULECore/Internal/JOULE/Topology/Tear.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"

#include <cstddef>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <utility>
#include <vector>

namespace JOULE
{
	int32 BoundaryComponentLabels(const FMesh& Mesh, std::map<int32, int32>& OutLabel)
	{
		return BoundaryLoopCount(UndirectedEdgeCounts(Mesh), &OutLabel);
	}

	int32 RouteOnArrangement(const FSurfaceFaceGraph& Arr, const FMesh& Mesh, const FCutSet& Cuts,
	                         const std::set<int32>& Sources, const std::set<int32>& TargetSet,
	                         bool bFarthest, std::vector<int32>& OutEdgePath)
	{
		const int32 NodeCount = static_cast<int32>(Arr.NodePos.size());
		std::vector<double> Dist(NodeCount, std::numeric_limits<double>::infinity());
		std::vector<int32> PrevEdge(NodeCount, -1);
		std::vector<int32> PrevNode(NodeCount, -1);
		std::priority_queue<FDistNode> Queue;

		// Mark starting points
		for (int32 Node : Sources)
		{
			Dist[Node] = 0.0;
			Queue.push({0.0, Node});
		}

		int32 Hit = -1;
		double FarthestDist = -1.0;
		
		// Keep traversing
		while (!Queue.empty())
		{
			const double NegD = Queue.top().Dist;
			const int32 U = Queue.top().Node;
			Queue.pop();
			if (-NegD > Dist[U])
			{
				// Stale
				continue;
			}

			if (!bFarthest && TargetSet.find(U) != TargetSet.end() && Sources.find(U) == Sources.end())
			{
				Hit = U;
				break;
			}

			if (bFarthest && Dist[U] > FarthestDist)
			{
				FarthestDist = Dist[U];
				Hit = U;
			}

			for (int32 EdgeIdx : Arr.Incident[U].Edges)
			{
				const FArrEdge& ArrEdge = Arr.Edges[EdgeIdx];
				if (Cuts.IsCut(ArrEdge.Face))
				{
					continue;
				}

				const int32 W = (ArrEdge.A == U) ? ArrEdge.B : ArrEdge.A;
				if (Dist[U] + ArrEdge.Length < Dist[W])
				{
					Dist[W] = Dist[U] + ArrEdge.Length;
					PrevEdge[W] = EdgeIdx;
					PrevNode[W] = U;
					Queue.push({-Dist[W], W});
				}
			}
		}

		OutEdgePath.clear();
		if (Hit >= 0)
		{
			for (int32 Node = Hit; PrevEdge[Node] >= 0; Node = PrevNode[Node])
			{
				OutEdgePath.push_back(PrevEdge[Node]);
			}
		}

		return Hit;
	}

	bool RouteSeamOpener(const FSurfaceFaceGraph& Arr, const FMesh& Mesh, const FCutSet& Cuts, std::vector<int32>& EdgePath)
	{
		std::vector<int32> Scratch;
		const int32 EndA = RouteOnArrangement(Arr, Mesh, Cuts, {0}, {}, /*bFarthest*/ true, Scratch);
		if (EndA < 0)
		{
			JOULE_LOG(Display, SeamArr, "REJECT: closed component has no routable arrangement node");
			return false;
		}

		const int32 EndB = RouteOnArrangement(Arr, Mesh, Cuts, {EndA}, {}, /*bFarthest*/ true, EdgePath);
		if (EndB < 0 || EdgePath.empty())
		{
			JOULE_LOG(Display, SeamArr, "REJECT: closed component diameter arc came back empty");
			return false;
		}

		return true;
	}

	bool RouteSeamLoopConnect(const FSurfaceFaceGraph& Arr, const FMesh& Mesh, const FCutSet& Cuts,
	                          const std::map<int32, int32>& CompOf, int32 CompCount,
	                          std::vector<int32>& EdgePath)
	{
		std::vector<std::set<int32>> CompNodes(CompCount);

		for (int32 Node = 0; Node < static_cast<int32>(Arr.NodePos.size()); ++Node)
		{
			const FUEdge& OnEdge = Arr.NodeMeshEdge[Node];
			if (OnEdge.U < 0)
			{
				continue;
			}

			const bool bForward = Mesh.Edge2Tri.find({OnEdge.U, OnEdge.V}) != Mesh.Edge2Tri.end();
			const bool bReverse = Mesh.Edge2Tri.find({OnEdge.V, OnEdge.U}) != Mesh.Edge2Tri.end();
			if (bForward == bReverse)
			{
				// Interior edge (both directions) or stale provenance (neither): not a port.
				continue;
			}

			const auto Found = CompOf.find(OnEdge.U);
			if (Found != CompOf.end())
			{
				CompNodes[Found->second].insert(Node);
			}
		}

		int32 StartComp = -1;
		std::set<int32> Targets;

		for (int32 Comp = 0; Comp < CompCount; ++Comp)
		{
			if (CompNodes[Comp].empty())
			{
				JOULE_LOG(Display, SeamArr, "Boundary component %d has no arrangement node (sub-cell) -> unroutable, skipped", Comp);
				continue;
			}
			
			if (StartComp < 0)
			{
				StartComp = Comp;
			}
			else
			{
				Targets.insert(CompNodes[Comp].begin(), CompNodes[Comp].end());
			}
		}

		if (StartComp < 0)
		{
			JOULE_LOG(Display, SeamArr, "REJECT: no boundary component reaches the arrangement");
			return false;
		}

		if (Targets.empty())
		{
			JOULE_LOG(Display, SeamArr, "No other routable boundary component -> %d loop(s) left unconnected", BoundaryLoopCount(Mesh));
			return false;
		}

		const int32 Hit = RouteOnArrangement(Arr, Mesh, Cuts, CompNodes[StartComp], Targets, /*bFarthest*/ false, EdgePath);
		if (Hit < 0 || EdgePath.empty())
		{
			JOULE_LOG(Display, SeamArr, "No arrangement route to another component -> left unconnected");
			return false;
		}

		return true;
	}

	std::set<FUEdge> RouteSeamLegOnMesh(const FMesh& Mesh, const std::map<int32, int32>& CompOf, int32 CompCount)
	{
		std::vector<std::vector<int32>> CompVerts(CompCount);
		for (const auto& [Vert, Comp] : CompOf)
		{
			CompVerts[Comp].push_back(Vert);
		}

		int32 SmallComp = 0;
		for (int32 Comp = 1; Comp < CompCount; ++Comp)
		{
			if (CompVerts[Comp].size() < CompVerts[SmallComp].size())
			{
				SmallComp = Comp;
			}
		}

		std::set<int32> Targets;
		for (int32 Comp = 0; Comp < CompCount; ++Comp)
		{
			if (Comp != SmallComp)
			{
				Targets.insert(CompVerts[Comp].begin(), CompVerts[Comp].end());
			}
		}

		const std::set<int32> Blocked(CompVerts[SmallComp].begin(), CompVerts[SmallComp].end());
		const std::vector<int32> Path = DijkstraPath(Mesh, CompVerts[SmallComp], Targets, {}, nullptr, nullptr, &Blocked);

		std::set<FUEdge> Arc;
		for (size_t i = 0; i + 1 < Path.size(); ++i)
		{
			Arc.insert(MakeUEdge(Path[i], Path[i + 1]));
		}

		return Arc;
	}

	bool GridSeamOpenArrangement(const FBuildContext& Ctx, FChart& Chart, FVizSink* Sink)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GridSeamOpenArrangement);

		FMesh& Mesh = Chart.Mesh;
		if (Mesh.NumFaces() == 0)
		{
			return false;
		}

		const int32 LoopsAtEntry = BoundaryLoopCount(Mesh);
		JOULE_LOG(Display, SeamArr, "Entry: %d loops (arrangement route, leg-at-a-time)", LoopsAtEntry);

		// Single loop is already open
		if (LoopsAtEntry == 1)
		{
			return true;
		}

		const int32 GenusAtEntry = UndirectedGenusOf(Mesh, nullptr);

		std::vector<FCutFace> SeamFaces;
		std::set<FUEdge> SeamArc;
		int32 AcceptedLegs = 0;
		bool bEntryAudit = false;
		int32 Guard = 0;

		// Keep opening until we have a single boundary loop
		while (BoundaryLoopCount(Mesh) != 1 && Guard++ < GSeamGuard)
		{
			const FVoxelGrid Frame = GridFrameOf(Ctx, Chart);
			const int32 Res = Frame.Res;
			const double Scale = Frame.Scale;
			const Vec3 PMin = Frame.PMin;
			const int32 LatDepth = Chart.LatticeDepth(Ctx);

			FComplexShadowData ArrShadow;

			// Rebuild 1-complex graph
			const FSurfaceFaceGraph Arr = BuildSurfaceFaceArrangement(Ctx, Mesh, PMin, Scale, Res, LatDepth, &ArrShadow);

			// TODO: Remove
			if (!bEntryAudit)
			{
				// Shadow audit once per seam call
				FComplexLedger::Build(Ctx, Mesh, Arr, ArrShadow, PMin, Scale, Res, LatDepth, "[seam-arr]", Sink);
				bEntryAudit = true;
			}

			// Not possible to route on this shape
			if (Arr.Edges.empty())
			{
				JOULE_LOG(Display, SeamArr, "REJECT: empty arrangement (component below grid resolution)");
				break;
			}

			std::map<int32, int32> CompOf;
			const int32 CompCount = BoundaryComponentLabels(Mesh, CompOf);

			std::vector<int32> EdgePath;
			std::set<FUEdge> MeshLegArc;

			// TODO: Split up!
			if (CompCount == 0)
			{
				// No boundary, open it up
				if (!RouteSeamOpener(Arr, Mesh, Chart.Topology.Cuts(), EdgePath))
				{
					break;
				}
			}
			else if (CompCount == 1)
			{
				JOULE_LOG(Display, SeamArr, "%d loops but one true boundary component (pinch-joined) -> no leg", BoundaryLoopCount(Mesh));
				break;
			}
			else
			{
				// Try on arrangement
				if (!RouteSeamLoopConnect(Arr, Mesh, Chart.Topology.Cuts(), CompOf, CompCount, EdgePath))
				{
					// Failed, try in mesh space
					MeshLegArc = RouteSeamLegOnMesh(Mesh, CompOf, CompCount);
					if (MeshLegArc.empty())
					{
						break;
					}
					
					JOULE_LOG(Display, SeamArr, "Fallback: mesh-edge leg (%d edges) for an arrangement-unroutable pair", static_cast<int32>(MeshLegArc.size()));
				}
			}

			const std::vector<FEmbedSegment> Segments = SegmentsOfPath(Arr, EdgePath);
			const std::vector<FCutFace> PathFaces = FacesOfPath(Segments);

			// Copy the chart for the trial
			FChart Trial = Chart.Copy();
			
			// Realize the mesh cut
			std::vector<FRealizeMiss> Misses;
			std::set<FUEdge> Arc = MeshLegArc.empty() ? RealizeCutFaces(Trial, PathFaces, PMin, Scale, Res, LatDepth, &Misses) : MeshLegArc;
			if (Arc.empty())
			{
				JOULE_LOG(Display, SeamArr, "REJECT: realize collected no edge (%d path faces) -> leg not realized", static_cast<int32>(PathFaces.size()));
				break;
			}

			const std::set<FUEdge> Collected = Arc;

			// New boundary labels
			std::map<int32, int32> TrialCompOf;
			BoundaryComponentLabels(Trial.Mesh, TrialCompOf);

			// Get the new arc
			Arc = ExtractSeamLegPath(Collected, TrialCompOf, /*bOpener*/ CompCount == 0);
			if (Arc.empty())
			{
				JOULE_LOG(Display, SeamArr, "REJECT: no leg path across the realized arc (%d path faces, %d collected)", static_cast<int32>(PathFaces.size()), static_cast<int32>(Collected.size()));
				break;
			}

			bool bManifoldBefore = true;
			const int32 GenusBefore = UndirectedGenusOf(Mesh, &bManifoldBefore);
			
			const MatXi Vc = SampleVoxels(Trial.Mesh, PMin, Scale, Res);
			
			// Actually tear it
			std::map<int32, int32> CopyOf;
			GenusTearAlongArc(Trial, Arc, Vc, &CopyOf);

			bool bManifoldAfter = true;
			const int32 GenusAfter = UndirectedGenusOf(Trial.Mesh, &bManifoldAfter);
			
			std::map<int32, int32> CompAfterMap;
			const int32 CompsAfter = BoundaryComponentLabels(Trial.Mesh, CompAfterMap);
			const int32 CompsExpected = (CompCount == 0) ? 1 : CompCount - 1;

			// TODO: This is bad, improve
			if ((!bManifoldAfter && bManifoldBefore) || GenusAfter != GenusBefore || NumComponents(Trial.Mesh) != NumComponents(Mesh)
				|| CompsAfter != CompsExpected)
			{
				JOULE_LOG(Display, SeamArr, "REJECT: leg gates failed (manifold %d -> %d, genus %d -> %d, comps %d -> %d, boundary comps %d -> %d wanted %d)",
				         bManifoldBefore ? 1 : 0, bManifoldAfter ? 1 : 0, GenusBefore, GenusAfter, NumComponents(Mesh), NumComponents(Trial.Mesh),
				         CompCount, CompsAfter, CompsExpected);
				break;
			}

			// Accept the trial chart
			Chart.Replace(std::move(Trial));

			// Keep track of the realized voxel cuts
			for (const FCutFace& Face : PathFaces)
			{
				Chart.Topology.AddCut(Face);
			}

			// If fallback, keep track of the sub-cell cuts
			if (!MeshLegArc.empty())
			{
				for (const FUEdge& Edge : Arc)
				{
					if (EdgeOnRecordedCutFace(Mesh, Chart.Topology.Cuts(), Edge, PMin, Scale, Res))
					{
						continue;
					}

					Chart.Topology.AddOffGridSegment({Mesh.VRest.row(Edge.U).transpose(), Mesh.VRest.row(Edge.V).transpose()});
				}
			}

			// Refine-to-cut: the recorded finest faces seed the lattice's depth floor on rebuild.
			Chart.Field.Invalidate(EFieldInvalidate::CutsWithRefine);

			++AcceptedLegs;
			SeamFaces.insert(SeamFaces.end(), PathFaces.begin(), PathFaces.end());
			SeamArc.insert(Arc.begin(), Arc.end());

			JOULE_LOG(Display, SeamArr, "Leg %d (%hs): %d path face(s) -> %d tear edges, %d lip pair(s) (boundary comps %d -> %d)",
			         AcceptedLegs, !MeshLegArc.empty() ? "mesh-fallback" : (CompCount == 0 ? "opener" : "loop-connect"),
			         static_cast<int32>(PathFaces.size()), static_cast<int32>(Arc.size()),
			         static_cast<int32>(CopyOf.size()), CompCount, CompsAfter);
			DumpGenusPostCut(Ctx, Chart, PathFaces, Arc, "seam", GenusBefore, GenusAfter, Sink);
		}

		// Validate it's actually open
		const bool bOpen = BoundaryLoopCount(Mesh) == 1;
		JOULE_LOG(Display, SeamArr, "%d leg(s) committed -> %d loop(s) (%hs)", AcceptedLegs, BoundaryLoopCount(Mesh), bOpen ? "open" : "incomplete");
		return bOpen;
	}

	bool GridSeamOpen(const FBuildContext& Ctx, FChart& Chart, FVizSink* Sink)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GridSeamOpen);

		if (Chart.Mesh.NumFaces() == 0)
		{
			return false;
		}

		return GridSeamOpenArrangement(Ctx, Chart, Sink);
	}
}
