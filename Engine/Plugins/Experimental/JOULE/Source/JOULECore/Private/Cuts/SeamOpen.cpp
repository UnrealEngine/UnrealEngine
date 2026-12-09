// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "JOULECore/Internal/JOULE/Mesh/Repair.h"
#include "JOULECore/Internal/JOULE/Topology/ArcRealization.h"
#include "JOULECore/Internal/JOULE/Topology/ComplexLedger.h"
#include "JOULECore/Internal/JOULE/Topology/Dijkstra.h"
#include "JOULECore/Internal/JOULE/Topology/Membrane.h"
#include "JOULECore/Internal/JOULE/Topology/Tear.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <utility>
#include <vector>

static constexpr int32 GBulkLoopsAbove = 16;

namespace JOULE
{
	int32 BoundaryComponentLabels(const FMesh& Mesh, std::map<int32, int32>& OutLabel)
	{
		return BoundaryLoopLabels(Mesh, OutLabel);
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

		// Cut faces block their segments for the whole route; lengths on a dyadic grid make equal paths tie exactly
		constexpr double LengthQuantum = 1073741824.0;
		std::vector<char> bBlocked(Arr.Edges.size(), 0);
		std::vector<double> Length(Arr.Edges.size(), 0.0);
		ParallelFor(static_cast<int32>(Arr.Edges.size()), [&Arr, &Cuts, &bBlocked, &Length, LengthQuantum](int32 EdgeIdx)
		{
			bBlocked[EdgeIdx] = Cuts.IsCut(Arr.Edges[EdgeIdx].Face) ? 1 : 0;
			Length[EdgeIdx] = std::round(Arr.Edges[EdgeIdx].Length * LengthQuantum) / LengthQuantum;
		});

		std::vector<char> bSource(NodeCount, 0);
		std::vector<char> bTarget(NodeCount, 0);
		for (int32 Node : TargetSet)
		{
			bTarget[Node] = 1;
		}

		// Mark starting points
		for (int32 Node : Sources)
		{
			bSource[Node] = 1;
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

			if (!bFarthest && bTarget[U] && !bSource[U])
			{
				Hit = U;
				break;
			}

			if (bFarthest && Dist[U] > FarthestDist)
			{
				FarthestDist = Dist[U];
				Hit = U;
			}

			for (int32 EdgeIdx : Arr.EdgesOf(U))
			{
				const FArrEdge& ArrEdge = Arr.Edges[EdgeIdx];
				if (bBlocked[EdgeIdx])
				{
					continue;
				}

				const int32 W = (ArrEdge.A == U) ? ArrEdge.B : ArrEdge.A;
				if (Dist[U] + Length[EdgeIdx] < Dist[W])
				{
					Dist[W] = Dist[U] + Length[EdgeIdx];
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
	                          const std::vector<FLegPort>& LegPorts, std::vector<int32>& EdgePath)
	{
		std::vector<std::set<int32>> CompNodes(CompCount);

		for (int32 Node = 0; Node < static_cast<int32>(Arr.NodePos.size()); ++Node)
		{
			const FUEdge& OnEdge = Arr.NodeMeshEdge[Node];
			if (OnEdge.U < 0)
			{
				continue;
			}

			// A boundary edge has both ends on the boundary
			if (OnEdge.U >= Mesh.NumVerts() || OnEdge.V >= Mesh.NumVerts() || !Mesh.BoundaryVert[OnEdge.U] || !Mesh.BoundaryVert[OnEdge.V])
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

		// A stale arrangement knows nothing of the lips torn since: their leg paths stand in
		for (const FLegPort& Port : LegPorts)
		{
			const auto Found = CompOf.find(Port.Vert);
			if (Found != CompOf.end())
			{
				CompNodes[Found->second].insert(Port.Node);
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

	struct FLoopBridge
	{
		/** Path cost between the two loops */
		double Cost = 0.0;

		/** First end of the mesh edge the two loop regions meet across */
		int32 U = INDEX_NONE;

		/** Second end of the mesh edge the two loop regions meet across */
		int32 V = INDEX_NONE;
	};

	struct FQueuedVert
	{
		bool operator>(const FQueuedVert& Other) const
		{
			return Dist > Other.Dist || (Dist == Other.Dist && Vert > Other.Vert);
		}

		/** Path length from the nearest loop */
		double Dist = 0.0;

		/** Mesh vertex */
		int32 Vert = INDEX_NONE;
	};

	/** Joins every loop at once along a spanning tree of shortest paths between the loops' regions */
	static bool BulkSeamMerge(const FBuildContext& Ctx, FChart& Chart)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BulkSeamMerge);

		const FMesh& Mesh = Chart.Mesh;
		std::map<int32, int32> CompOf;
		const int32 CompCount = BoundaryComponentLabels(Mesh, CompOf);
		if (CompCount < 2)
		{
			return false;
		}

		const int32 NumVerts = Mesh.NumVerts();
		std::vector<std::vector<int32>> Adjacent(NumVerts);
		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Adjacent[Mesh.F(Tri, k)].push_back(Mesh.F(Tri, (k + 1) % 3));
				Adjacent[Mesh.F(Tri, (k + 1) % 3)].push_back(Mesh.F(Tri, k));
			}
		}

		// Shortest-path regions of the loops
		std::vector<double> Dist(NumVerts, std::numeric_limits<double>::max());
		std::vector<int32> Label(NumVerts, INDEX_NONE);
		std::vector<int32> Parent(NumVerts, INDEX_NONE);
		std::priority_queue<FQueuedVert, std::vector<FQueuedVert>, std::greater<FQueuedVert>> Queue;
		for (const auto& [Vert, Comp] : CompOf)
		{
			Dist[Vert] = 0.0;
			Label[Vert] = Comp;
			Queue.push({0.0, Vert});
		}

		while (!Queue.empty())
		{
			const auto [D, Vert] = Queue.top();
			Queue.pop();
			if (D > Dist[Vert])
			{
				continue;
			}

			for (const int32 Next : Adjacent[Vert])
			{
				const double Step = D + (Mesh.VRest.row(Vert) - Mesh.VRest.row(Next)).norm();
				if (Step < Dist[Next] && !CompOf.count(Next))
				{
					Dist[Next] = Step;
					Label[Next] = Label[Vert];
					Parent[Next] = Vert;
					Queue.push({Step, Next});
				}
			}
		}

		// Cheapest bridge per pair of loops
		std::map<uint64, FLoopBridge> Bridges;
		for (int32 Vert = 0; Vert < NumVerts; ++Vert)
		{
			for (const int32 Next : Adjacent[Vert])
			{
				if (Label[Vert] == INDEX_NONE || Label[Next] == INDEX_NONE || Label[Vert] >= Label[Next])
				{
					continue;
				}

				const double Cost = Dist[Vert] + Dist[Next] + (Mesh.VRest.row(Vert) - Mesh.VRest.row(Next)).norm();
				FLoopBridge& Best = Bridges.try_emplace(
					PackDirectedEdge(Label[Vert], Label[Next]),
					FLoopBridge{std::numeric_limits<double>::max(), INDEX_NONE, INDEX_NONE}
				).first->second;
				if (Cost < Best.Cost)
				{
					Best = {Cost, Vert, Next};
				}
			}
		}

		std::vector<FLoopBridge> Sorted;
		for (const auto& [Key, Bridge] : Bridges)
		{
			Sorted.push_back(Bridge);
		}

		std::sort(Sorted.begin(), Sorted.end(), [](const FLoopBridge& A, const FLoopBridge& B) { return A.Cost < B.Cost; });

		// Spanning tree over the loops, so the tear leaves one loop and one piece
		std::vector<int32> Root(CompCount);
		for (int32 Comp = 0; Comp < CompCount; ++Comp)
		{
			Root[Comp] = Comp;
		}

		std::set<FUEdge> Arc;
		int32 Joined = 0;
		for (const FLoopBridge& Bridge : Sorted)
		{
			const int32 A = FindRoot(Root, Label[Bridge.U]);
			const int32 B = FindRoot(Root, Label[Bridge.V]);
			if (A == B)
			{
				continue;
			}

			Root[A] = B;
			++Joined;
			Arc.insert(MakeUEdge(Bridge.U, Bridge.V));
			for (const int32 End : {Bridge.U, Bridge.V})
			{
				for (int32 Vert = End; Parent[Vert] != INDEX_NONE; Vert = Parent[Vert])
				{
					Arc.insert(MakeUEdge(Vert, Parent[Vert]));
				}
			}
		}

		// Loops on pieces the mesh does not join stay apart, one per piece
		if (Joined == 0)
		{
			return false;
		}

		const int32 GenusBefore = UndirectedGenusOf(Mesh, nullptr);
		const FVoxelGrid Frame = GridFrameOf(Ctx, Chart);
		FChart Trial = Chart.Copy();
		GenusTearAlongArc(Trial, Arc, SampleVoxels(Trial.Mesh, Frame.PMin, Frame.Scale, Frame.Res));
		MakeManifold(Trial.Mesh, Trial.Topology);
		if (BoundaryLoopCount(Trial.Mesh) != CompCount - Joined || NumComponents(Trial.Mesh) != NumComponents(Mesh) || UndirectedGenusOf(Trial.Mesh, nullptr) != GenusBefore)
		{
			JOULE_LOG(Display, SeamArr, "Bulk merge rejected: %d loops -> %d, comps %d -> %d", CompCount, BoundaryLoopCount(Trial.Mesh),
			          NumComponents(Mesh), NumComponents(Trial.Mesh));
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

		Chart.Field.Invalidate(EFieldInvalidate::CutsWithRefine);
		JOULE_LOG(Display, SeamArr, "Bulk merge: %d loops -> %d over %d tear edges", CompCount, CompCount - Joined, static_cast<int32>(Arc.size()));

		return true;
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

		// Many loops: one spanning tree of mesh paths, a leg each would re-route and re-check the whole chart per loop
		if (LoopsAtEntry > GBulkLoopsAbove && BulkSeamMerge(Ctx, Chart) && BoundaryLoopCount(Mesh) == 1)
		{
			return true;
		}

		const int32 GenusAtEntry = UndirectedGenusOf(Mesh, nullptr);

		std::vector<FCutFace> SeamFaces;
		std::set<FUEdge> SeamArc;
		int32 AcceptedLegs = 0;
		bool bEntryAudit = false;
		int32 Guard = 0;

		FSurfaceFaceGraph Arr;
		int32 Res = 0;
		double Scale = 0.0;
		Vec3 PMin = Vec3::Zero();
		int32 LatDepth = 0;
		bool bHaveArr = false;
		bool bArrFresh = false;
		std::vector<FLegPort> LegPorts;

		// Charts replaced by accepted legs, torn down off the main thread at the end
		std::vector<FChart> Retired;

		// The accepted trial mesh becomes the chart's: its labels, genus and component count carry over to the next leg
		bool bMeshFacts = false;
		std::map<int32, int32> MeshCompOf;
		int32 MeshLoops = 0;
		int32 MeshGenus = 0;
		bool bMeshManifold = true;
		int32 MeshComps = 0;

		// An arrangement leg that cannot be realized hands the pair to a mesh-edge leg
		bool bForceMesh = false;

		// Keep opening until we have a single boundary loop
		while ((bMeshFacts ? MeshLoops : BoundaryLoopCount(Mesh)) != 1 && Guard++ < GSeamGuard)
		{
			// One arrangement routes every leg; a leg that fails on a stale one retries on a fresh one
			if (!bHaveArr)
			{
				const FVoxelGrid Frame = GridFrameOf(Ctx, Chart);
				Res = Frame.Res;
				Scale = Frame.Scale;
				PMin = Frame.PMin;
				LatDepth = Chart.LatticeDepth(Ctx);

				FComplexShadowData ArrShadow;
				Arr = BuildSurfaceFaceArrangement(Ctx, Mesh, PMin, Scale, Res, LatDepth, &ArrShadow);
				bHaveArr = true;
				bArrFresh = true;
				LegPorts.clear();

				// Shadow audit once per seam call, nothing reads it beyond the viewer
				if (!bEntryAudit && Sink)
				{
					FComplexLedger::Build(Ctx, Mesh, Arr, ArrShadow, PMin, Scale, Res, LatDepth, "[seam-arr]", Sink);
					bEntryAudit = true;
				}
			}

			std::map<int32, int32> CompOf;
			const int32 CompCount = bMeshFacts ? MeshLoops : BoundaryComponentLabels(Mesh, CompOf);
			if (bMeshFacts)
			{
				CompOf = MeshCompOf;
			}

			// Below grid resolution? Only mesh-space legs can join loops
			if (Arr.Edges.empty() && CompCount < 2)
			{
				JOULE_LOG(Display, SeamArr, "REJECT: empty arrangement (component below grid resolution)");
				break;
			}

			std::vector<int32> EdgePath;
			std::set<FUEdge> MeshLegArc;

			// TODO: Split up!
			if (CompCount == 0)
			{
				// No boundary, open it up
				if (!RouteSeamOpener(Arr, Mesh, Chart.Topology.Cuts(), EdgePath))
				{
					if (!bArrFresh)
					{
						bHaveArr = false;
						continue;
					}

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
				if (bForceMesh || Arr.Edges.empty() || !RouteSeamLoopConnect(Arr, Mesh, Chart.Topology.Cuts(), CompOf, CompCount, LegPorts, EdgePath))
				{
					// Stale arrangement? Route again on a fresh one first
					if (!bArrFresh && !bForceMesh && !Arr.Edges.empty())
					{
						bHaveArr = false;
						continue;
					}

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
				if (!bArrFresh)
				{
					bHaveArr = false;
					continue;
				}

				JOULE_LOG(Display, SeamArr, "REJECT: realize collected no edge (%d path faces) -> leg not realized", static_cast<int32>(PathFaces.size()));
				if (CompCount >= 2 && !bForceMesh)
				{
					bForceMesh = true;
					continue;
				}

				break;
			}

			const std::set<FUEdge> Collected = Arc;

			// New boundary labels
			std::map<int32, int32> TrialCompOf;
			BoundaryComponentLabels(Trial.Mesh, TrialCompOf);

			// Get the new arc
			Arc = ExtractSeamLegPath(Collected, TrialCompOf, /*bOpener*/ CompCount == 0);
			if (Arc.empty() && !bArrFresh)
			{
				bHaveArr = false;
				continue;
			}

			if (Arc.empty())
			{
				JOULE_LOG(Display, SeamArr, "REJECT: no leg path across the realized arc (%d path faces, %d collected)", static_cast<int32>(PathFaces.size()), static_cast<int32>(Collected.size()));
				if (CompCount >= 2 && !bForceMesh)
				{
					bForceMesh = true;
					continue;
				}

				break;
			}

			bool bManifoldBefore = true;
			const int32 GenusBefore = bMeshFacts ? MeshGenus : UndirectedGenusOf(Mesh, &bManifoldBefore);
			if (bMeshFacts)
			{
				bManifoldBefore = bMeshManifold;
			}

			const int32 CompsBefore = bMeshFacts ? MeshComps : NumComponents(Mesh);
			
			const MatXi Vc = SampleVoxels(Trial.Mesh, PMin, Scale, Res);
			
			// Actually tear it
			std::map<int32, int32> CopyOf;
			GenusTearAlongArc(Trial, Arc, Vc, &CopyOf);

			bool bManifoldAfter = true;
			const int32 GenusAfter = UndirectedGenusOf(Trial.Mesh, &bManifoldAfter);
			
			std::map<int32, int32> CompAfterMap;
			const int32 CompsAfter = BoundaryComponentLabels(Trial.Mesh, CompAfterMap);
			const int32 TrialComps = NumComponents(Trial.Mesh);
			const int32 CompsExpected = (CompCount == 0) ? 1 : CompCount - 1;

			// TODO: This is bad, improve
			const bool bGatesOk = !(!bManifoldAfter && bManifoldBefore) && GenusAfter == GenusBefore && TrialComps == CompsBefore
				&& CompsAfter == CompsExpected;
			if (!bGatesOk && !bArrFresh)
			{
				bHaveArr = false;
				continue;
			}

			if (!bGatesOk)
			{
				JOULE_LOG(Display, SeamArr, "REJECT: leg gates failed (manifold %d -> %d, genus %d -> %d, comps %d -> %d, boundary comps %d -> %d wanted %d)",
				         bManifoldBefore ? 1 : 0, bManifoldAfter ? 1 : 0, GenusBefore, GenusAfter, CompsBefore, TrialComps,
				         CompCount, CompsAfter, CompsExpected);
				if (CompCount >= 2 && !bForceMesh)
				{
					bForceMesh = true;
					continue;
				}

				break;
			}

			// Accept the trial chart
			bForceMesh = false;
			std::swap(Chart, Trial);
			Retired.push_back(std::move(Trial));
			bArrFresh = false;

			bMeshFacts = true;
			MeshCompOf = std::move(CompAfterMap);
			MeshLoops = CompsAfter;
			MeshGenus = GenusAfter;
			bMeshManifold = bManifoldAfter;
			MeshComps = TrialComps;

			// The leg's path nodes are ports of the merged boundary for the next legs
			if (!EdgePath.empty() && !Arc.empty())
			{
				for (const int32 EdgeIndex : EdgePath)
				{
					LegPorts.push_back({Arr.Edges[EdgeIndex].A, Arc.begin()->U});
					LegPorts.push_back({Arr.Edges[EdgeIndex].B, Arc.begin()->U});
				}
			}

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

		ParallelFor(static_cast<int32>(Retired.size()), [&Retired](int32 i)
		{
			FChart Dropped = std::move(Retired[i]);
		});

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
