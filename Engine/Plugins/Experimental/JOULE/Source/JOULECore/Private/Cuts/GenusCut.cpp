// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "JOULECore/Internal/JOULE/Topology/ArcRealization.h"
#include "JOULECore/Internal/JOULE/Topology/ComplexLedger.h"
#include "JOULECore/Internal/JOULE/Topology/Membrane.h"
#include "JOULECore/Internal/JOULE/Topology/Tear.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <set>
#include <utility>
#include <vector>

namespace JOULE
{
	bool GridGenusCutArrangement(const FBuildContext& Ctx, FChart& Chart, const std::vector<int32>& HandleCycle, FVizSink* Sink)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GridGenusCutArrangement);

		FMesh& Mesh = Chart.Mesh;
		if (HandleCycle.size() < 3 || Mesh.NumFaces() < 4)
		{
			return false;
		}

		const FVoxelGrid Frame = GridFrameOf(Ctx, Chart);
		const int32 Res = Frame.Res;
		const double Scale = Frame.Scale;
		const Vec3 PMin = Frame.PMin;
		const int32 LatDepth = Chart.LatticeDepth(Ctx);

		FComplexShadowData ArrShadow;
		
		// Build the surface face arrangement
		const FSurfaceFaceGraph Arr = BuildSurfaceFaceArrangement(Ctx, Mesh, PMin, Scale, Res, LatDepth, &ArrShadow);
		if (Arr.Edges.empty())
		{
			JOULE_LOG(Display, GenusArr, "REJECT (ledger): empty arrangement (component below grid resolution)");
			return false;
		}

		// Then build the ledger, giving us safe traversal in a unified space
		const FComplexLedger Ledger = FComplexLedger::Build(
			Ctx, Mesh, Arr, ArrShadow, PMin, Scale, Res,
		    LatDepth,
		    "[genus-arr]",
		    Sink
		);
		
		if (!Ledger.bAuditOk)
		{
			JOULE_LOG(Display, GenusArr, "REJECT (ledger): audit withheld the ledger");
			return false;
		}

		// TODO: Hack...
		bool bManifoldBefore = true;
		const int32 GenusBefore = UndirectedGenusOf(Mesh, &bManifoldBefore);

		if (Ledger.HandleClasses == 0)
		{
			JOULE_LOG(Display, GenusArr, "REJECT (ledger): no handle class at genus %d (handle below grid resolution)", GenusBefore);
			return false;
		}

		int32 Tried = 0;

		for (const FComplexLedger::FGenerator& Gen : Ledger.Tightened)
		{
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
			if (!bManifoldAfter && bManifoldBefore)
			{
				JOULE_LOG(Display, GenusArr, "Ledger gen len %.1f: non-manifold tear (arc %d edges) -> next",
				          Gen.Len, static_cast<int32>(Arc.size()));
				continue;
			}

			// Expected a single genus drop
			if (GenusAfter != GenusBefore - 1 || NumComponents(Trial.Mesh) != NumComponents(Mesh))
			{
				JOULE_LOG(Display, GenusArr, "Ledger gen len %.1f: genus %d -> %d (wanted %d), comps %d -> %d -> next",
				          Gen.Len, GenusBefore, GenusAfter, GenusBefore - 1, NumComponents(Mesh),
				          NumComponents(Trial.Mesh));
				continue;
			}

			JOULE_LOG(Display, GenusArr, "OK (ledger): genus %d -> %d (generator len %.1f, %d segments -> %d path faces -> %d tear edges)",
			          GenusBefore, GenusAfter, Gen.Len, static_cast<int32>(Segments.size()),
			          static_cast<int32>(PathFaces.size()), static_cast<int32>(Arc.size()));

			// Accept the trial
			Chart.Replace(std::move(Trial));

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
			DumpGenusPostCut(Ctx, Chart, PathFaces, Arc, "genus", GenusBefore, GenusAfter, Sink);

			return true;
		}

		// Nothing found
		JOULE_LOG(Display, GenusArr, "REJECT (ledger): no generator commits (%d cuttable tried of %d classes)", Tried, Ledger.HandleClasses);
		return false;
	}

	bool GridGenusCut(const FBuildContext& Ctx, FChart& Chart, const std::vector<int32>& HandleCycle, FVizSink* Sink)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GridGenusCut);

		if (HandleCycle.size() < 3 || Chart.Mesh.NumFaces() < 4)
		{
			return false;
		}

		return GridGenusCutArrangement(Ctx, Chart, HandleCycle, Sink);
	}
}
