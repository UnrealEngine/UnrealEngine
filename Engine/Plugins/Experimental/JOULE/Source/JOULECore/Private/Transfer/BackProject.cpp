// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Transfer/BackProject.h"
#include "JOULECore/Internal/JOULE/Chart/SolvedChartSet.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/RunFrame.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldLattice.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CoarseSeamGraph.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CoarseAssembly.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/ComponentMatch.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CutRetriangulate.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CutWorkMesh.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/InputWeld.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/SeamUvAssign.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/SeamWalk.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/SectorSplit.h"
#include "JOULECore/Internal/JOULE/Core/TriBVH.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/FieldEvaluate.h"
#include "JOULECore/Internal/JOULE/Field/JouleField.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Optimizer.h"
#include "Async/ParallelFor.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"
#include "Templates/UnrealTemplate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

static constexpr float GNppMinAtlasExtent = 1e-12f;
static constexpr double GNppTipExtensionMaxRatio = 2.0;
static constexpr int32 GNppFailureLogMax = 12;
static constexpr int32 GNppSenseSamplesPerComponent = 4096;
static constexpr int32 GFieldTransferProbeAtlasTexels = 4096;
static constexpr int32 GFieldTransferGuardKinds = 8;
static constexpr int32 GFieldUntangleRings = 2;
static constexpr int32 GFieldUntangleIterations = 400;
static constexpr int32 GFieldUntangleContinuation = 8;
static constexpr int32 GFieldUntangleBacktracks = 32;
static constexpr double GFieldUntanglePenalty = 1.0;
static constexpr double GFieldUntanglePenaltyGrowth = 10.0;
static constexpr double GFieldUntangleAreaFraction = 0.05;
static constexpr double GFieldUntangleStep = 1.0;
static constexpr double GFieldUntangleDataCurvature = 2.0;
static constexpr double GFieldUntangleStepShrink = 0.5;
static constexpr double GFieldUntangleGradientFloor = 1e-30;
static constexpr double GFieldUntangleAreaRefFloor = 1e-30;

struct FFieldTransferStats
{
	/** Field gap before the displacement */
	JOULE::FGapStats Before;

	/** Field gap after the displacement */
	JOULE::FGapStats After;

	/** Share of after-samples farther than one atlas texel */
	double AboveTexel = 0.0;

	/** One atlas texel in world units */
	double TexelWorld = 0.0;

	/** Samples without a piece, leaf or determined corners */
	int32 Skipped = 0;

	/** Vertices displaced onto the field */
	int32 Displaced = 0;

	/** Displaced vertices the untangle moved off the field */
	int32 Untangled = 0;

	/** Displaced vertices ending more than one texel off the field */
	int32 Deviating = 0;

	/** Faces inverted by the full displacement */
	int32 Seeds = 0;

	/** Fold regions solved */
	int32 Regions = 0;

	/** Faces inside the fold regions */
	int32 RegionFaces = 0;

	/** Vertices the untangle was free to move */
	int32 FreeVertices = 0;

	/** Descent iterations over all regions */
	int32 Iterations = 0;

	/** Regions that kept an inverted face and fell back to the linear uv */
	int32 FailedRegions = 0;

	/** Faces still inverted after the untangle */
	int32 RemainingFolds = 0;

	/** Pieces skipped for lacking a solved state or a placement */
	int32 SkippedPieces = 0;

	/** Per guard kind: vertices ending in it */
	int32 GuardCount[GFieldTransferGuardKinds] = { 0, 0, 0, 0, 0, 0, 0, 0 };
};

struct FNppSeamCutBuild
{
	/** The fine mesh with the seam torn into it */
	JOULE::FSeamCutMesh Cut;

	/** The sector copies of its path vertices */
	JOULE::FSectorCopies Copies;

	/** Fine seam vertex -> coarse position id */
	std::unordered_map<int32, int32> PositionOfPathVertex;

	/** Coarse seam positions inserted as fine vertices */
	int32 NumSeamVertices = 0;

	/** Largest distance from a coarse seam position to its footpoint on the fine surface */
	double MaxOffSurface = 0.0;

	/** Seconds spent initializing the work mesh */
	double SecInit = 0.0;

	/** Seconds spent inserting seam vertices and extending tips */
	double SecInsert = 0.0;

	/** Seconds spent walking segments */
	double SecWalk = 0.0;

	/** Seconds spent retriangulating */
	double SecRetriangulate = 0.0;

	/** Seconds spent splitting sectors */
	double SecSectors = 0.0;

	/** Segments realized by the forward walk */
	int32 NumForward = 0;

	/** Segments realized by the reverse walk */
	int32 NumReverse = 0;

	/** Segments realized by the edge graph */
	int32 NumGraph = 0;

	/** Segments not realized at all */
	int32 NumFailed = 0;

	/** Crossings that snapped onto a fine vertex */
	int32 NumSnapped = 0;

	/** Seam positions that found no fine triangle to insert into */
	int32 NumInsertFailed = 0;

	/** Open tips continued to the fine boundary */
	int32 NumTipsExtended = 0;

	/** Open tips left where they were */
	int32 NumTipsUnextended = 0;

	/** Segments whose two positions landed on one fine vertex */
	int32 NumCollapsed = 0;
};

JOULE::FNppCoarseAssembly JOULE::AssembleCoarse(const FSolvedChartSet& Set)
{
	FNppCoarseAssembly Out;

	const bool bHaveAtlas = Set.AtlasRest.rows() > 0 && Set.AtlasV.rows() == Set.AtlasRest.rows() && Set.AtlasF.rows() > 0;
	if (bHaveAtlas)
	{
		Out.Rest = Set.AtlasRest;
		Out.Uv = Set.AtlasV;
		Out.F = Set.AtlasF;
		if (Set.AtlasChart.rows() == Set.AtlasV.rows())
		{
			Out.Chart = Set.AtlasChart;
		}
		else
		{
			Out.Chart = JOULE::VecXi::Zero(Set.AtlasV.rows());
		}
		Out.Label = "atlas";

		JOULE::FMesh Atlas;
		Atlas.VRest = Set.AtlasRest;
		Atlas.V = Set.AtlasV;
		Atlas.F = Set.AtlasF;
		Out.bPreInjective = Atlas.CheckInversion();
		return Out;
	}

	const JOULE::FMesh& Final = Set.Main.Mesh;
	if (Set.ChartMeshes.empty())
	{
		Out.Rest = Final.VRest;
		Out.Uv = Final.V;
		Out.F = Final.F;
		Out.Chart = JOULE::VecXi::Zero(Final.NumVerts());
		Out.bPreInjective = Final.CheckInversion();
		Out.Label = "final";
		return Out;
	}

	int32 NumVerts = 0;
	int32 NumFaces = 0;
	for (const JOULE::FChart& Chart : Set.ChartMeshes)
	{
		NumVerts += Chart.Mesh.NumVerts();
		NumFaces += Chart.Mesh.NumFaces();
	}

	Out.Rest.resize(NumVerts, 3);
	Out.Uv.resize(NumVerts, 2);
	Out.F.resize(NumFaces, 3);
	Out.Chart.resize(NumVerts);

	int32 VertBase = 0;
	int32 FaceBase = 0;
	for (int32 ChartIdx = 0; ChartIdx < static_cast<int32>(Set.ChartMeshes.size()); ++ChartIdx)
	{
		const JOULE::FMesh& Chart = Set.ChartMeshes[ChartIdx].Mesh;
		Out.Rest.middleRows(VertBase, Chart.NumVerts()) = Chart.VRest;
		Out.Uv.middleRows(VertBase, Chart.NumVerts()) = Chart.V;
		for (int32 Tri = 0; Tri < Chart.NumFaces(); ++Tri)
		{
			Out.F.row(FaceBase + Tri) = Chart.F.row(Tri).array() + VertBase;
		}
		Out.Chart.segment(VertBase, Chart.NumVerts()).setConstant(ChartIdx);
		VertBase += Chart.NumVerts();
		FaceBase += Chart.NumFaces();
		Out.bPreInjective = Out.bPreInjective && Chart.CheckInversion();
	}
	Out.Label = "combined";

	return Out;
}

void JOULE::FillSource(const FNppCoarseAssembly& Coarse, FJOULEResult& Out)
{
	const int32 VertCount = static_cast<int32>(Coarse.Rest.rows());
	const int32 FaceCount = static_cast<int32>(Coarse.F.rows());

	Out.Source.Positions.SetNumUninitialized(VertCount);
	Out.Source.UVs.SetNumUninitialized(VertCount);
	for (int32 Vert = 0; Vert < VertCount; ++Vert)
	{
		Out.Source.Positions[Vert] = FVector3d(Coarse.Rest(Vert, 0), Coarse.Rest(Vert, 1), Coarse.Rest(Vert, 2));
		Out.Source.UVs[Vert] = FVector2f(static_cast<float>(Coarse.Uv(Vert, 0)), static_cast<float>(Coarse.Uv(Vert, 1)));
	}

	Out.Source.Indices.SetNumUninitialized(FaceCount * 3);
	Out.Source.FaceChartIndices.SetNumUninitialized(FaceCount);
	const bool bHaveChart = static_cast<int32>(Coarse.Chart.size()) == VertCount;
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		Out.Source.Indices[3 * Tri] = Coarse.F(Tri, 0);
		Out.Source.Indices[3 * Tri + 1] = Coarse.F(Tri, 1);
		Out.Source.Indices[3 * Tri + 2] = Coarse.F(Tri, 2);
		Out.Source.FaceChartIndices[Tri] = bHaveChart ? Coarse.Chart(Coarse.F(Tri, 0)) : 0;
	}
}

static std::vector<double> ComponentSenses(const JOULE::MatX& FineRest, const JOULE::MatXi& FineF, const JOULE::FMeshComponents& Components,
                                           const JOULE::FCoarseSource& Coarse, const JOULE::FTriBVH& CoarseBvh, int32& OutNumWindingFlips)
{
	const int32 NumTris = static_cast<int32>(FineF.rows());

	// The input's own winding is not trusted: patches can be flipped relative to their component
	const std::vector<double> Winding = JOULE::ConsistentWindingSigns(FineF, OutNumWindingFlips);

	std::vector<int32> ComponentCount(Components.Num, 0);
	std::vector<int32> RankInComponent(NumTris, 0);
	for (int32 Tri = 0; Tri < NumTris; ++Tri)
	{
		RankInComponent[Tri] = ComponentCount[Components.OfTri[Tri]]++;
	}
	std::vector<int32> Stride(Components.Num, 1);
	for (int32 Component = 0; Component < Components.Num; ++Component)
	{
		Stride[Component] = std::max(1, ComponentCount[Component] / GNppSenseSamplesPerComponent);
	}

	std::vector<double> Vote(Components.Num, 0.0);
	std::vector<double> TriDot(NumTris, 0.0);
	ParallelFor(NumTris, [&FineRest, &FineF, &Coarse, &CoarseBvh, &TriDot, &Winding, &Components, &RankInComponent, &Stride](int32 Tri)
	{
		if (RankInComponent[Tri] % Stride[Components.OfTri[Tri]] != 0)
		{
			return;
		}

		const JOULE::Vec3 A = FineRest.row(FineF(Tri, 0)).transpose();
		const JOULE::Vec3 B = FineRest.row(FineF(Tri, 1)).transpose();
		const JOULE::Vec3 C = FineRest.row(FineF(Tri, 2)).transpose();
		int32 Face = -1;
		JOULE::Vec3 Bary;
		double DistSq = 0.0;
		if (!CoarseBvh.ClosestNear((A + B + C) / 3.0, Face, Bary, DistSq))
		{
			return;
		}

		const JOULE::Vec3 FineNormal = (B - A).cross(C - A) * Winding[Tri];
		const JOULE::Vec3 CoarseNormal = (Coarse.Corner(Face, 1) - Coarse.Corner(Face, 0)).cross(Coarse.Corner(Face, 2) - Coarse.Corner(Face, 0));
		TriDot[Tri] = FineNormal.dot(CoarseNormal) < 0.0 ? -1.0 : 1.0;
	});

	for (int32 Tri = 0; Tri < NumTris; ++Tri)
	{
		Vote[Components.OfTri[Tri]] += TriDot[Tri];
	}

	std::vector<double> Sense(NumTris, 1.0);
	for (int32 Tri = 0; Tri < NumTris; ++Tri)
	{
		Sense[Tri] = Winding[Tri] * (Vote[Components.OfTri[Tri]] < 0.0 ? -1.0 : 1.0);
	}

	return Sense;
}

static int32 FineComponentForPosition(const JOULE::FCoarseSeamGraph& Seams, const JOULE::FComponentMatch& Match, int32 Pos)
{
	if (Seams.VertsAt[Pos].empty() || Match.Fine.Num == 1)
	{
		return -1;
	}

	// The piece the tear lies on, not whichever coincident copy is listed first
	for (const int32 Seg : Seams.SegmentsAt[Pos])
	{
		if (Seams.Segments[Seg].FinePiece >= 0)
		{
			return Seams.Segments[Seg].FinePiece;
		}
	}

	return Match.FineComponentOfCoarseVert(Seams.VertsAt[Pos][0]);
}

static void BuildSeamCut(JOULE::FCoarseSeamGraph& Seams, const std::vector<double>& TriSense, const JOULE::FComponentMatch& Match,
                         const JOULE::MatX& FineRest, const JOULE::MatXi& FineF, const JOULE::FTriBVH& FineBvh, FNppSeamCutBuild& Build)
{
	// Nothing to realize: the cut mesh IS the fine mesh (exactly what the retriangulator emits for a run
	// with no chords), so skip the work mesh, the retriangulation and the sector split.
	if (Seams.Segments.empty())
	{
		const int32 NumVerts = static_cast<int32>(FineRest.rows());
		const int32 NumTris = static_cast<int32>(FineF.rows());
		Build.Cut.Pos.resize(NumVerts);
		Build.Cut.Sources.assign(NumVerts, JOULE::FVertexSource{});
		for (int32 Vert = 0; Vert < NumVerts; ++Vert)
		{
			Build.Cut.Pos[Vert] = FineRest.row(Vert).transpose();
			Build.Cut.Sources[Vert].Vertices[0] = Vert;
		}
		Build.Cut.DupOf.assign(NumVerts, JOULE::FDupInfo{});
		Build.Cut.Faces.resize(NumTris);
		Build.Cut.FaceOrigin.resize(NumTris);
		for (int32 Tri = 0; Tri < NumTris; ++Tri)
		{
			Build.Cut.Faces[Tri] = {FineF(Tri, 0), FineF(Tri, 1), FineF(Tri, 2)};
			Build.Cut.FaceOrigin[Tri] = Tri;
		}
		return;
	}

	double Mark = FPlatformTime::Seconds();
	JOULE::FCutWorkMesh Work;
	Work.Init(FineRest, FineF);
	Build.SecInit = FPlatformTime::Seconds() - Mark;
	Mark = FPlatformTime::Seconds();

	const int32 NumCoarsePositions = static_cast<int32>(Seams.Positions.size());
	std::vector<int32> SeamVertexOfPosition(NumCoarsePositions, -1);
	for (int32 Pos = 0; Pos < NumCoarsePositions; ++Pos)
	{
		if (!Seams.IsSeamPosition(Pos))
		{
			continue;
		}

		const int32 Vert = Work.InsertVertex(Seams.Positions[Pos], FineBvh, FineComponentForPosition(Seams, Match, Pos), &Match.Fine.OfTri);
		if (Vert < 0)
		{
			++Build.NumInsertFailed;
			continue;
		}
		SeamVertexOfPosition[Pos] = Vert;
		Build.PositionOfPathVertex.emplace(Vert, Pos);
		++Build.NumSeamVertices;
		Build.MaxOffSurface = std::max(Build.MaxOffSurface, (Work.Pos[Vert] - Seams.Positions[Pos]).norm());
	}

	// A tear that reaches the coarse mesh's open boundary must reach the fine mesh's boundary too, or
	// its tip stays one shared fine vertex with two coarse UVs meeting in it.
	for (int32 Pos = 0; Pos < NumCoarsePositions; ++Pos)
	{
		if (!Seams.IsOpenTip(Pos) || SeamVertexOfPosition[Pos] < 0)
		{
			continue;
		}

		const JOULE::FSeamSegment& Incident = Seams.Segments[Seams.SegmentsAt[Pos][0]];
		const double IncidentLength = (Seams.Positions[Incident.PosA] - Seams.Positions[Incident.PosB]).norm();

		JOULE::Vec3 BoundaryPoint;
		int32 U = -1;
		int32 V = -1;
		double T = 0.0;
		const int32 TipComponent = Work.ComponentOf(SeamVertexOfPosition[Pos], Match.Fine.OfVert);
		const bool bHaveBoundary = Work.ClosestBoundaryPoint(Seams.Positions[Pos], BoundaryPoint, U, V, T, &Match.Fine.OfVert, TipComponent);
		if (!bHaveBoundary || (BoundaryPoint - Seams.Positions[Pos]).norm() > GNppTipExtensionMaxRatio * IncidentLength)
		{
			JOULE_LOG(Display, Transfer, "TIP NOT EXTENDED: position (%.4f %.4f %.4f), %d coarse copies, uv spread %.3f, incident segment %.4f, fine boundary %hs at %.4f",
				Seams.Positions[Pos](0), Seams.Positions[Pos](1), Seams.Positions[Pos](2), static_cast<int32>(Seams.VertsAt[Pos].size()),
				Seams.PositionUvSpread[Pos], IncidentLength, bHaveBoundary ? "found" : "none",
				bHaveBoundary ? (BoundaryPoint - Seams.Positions[Pos]).norm() : -1.0);
			++Build.NumTipsUnextended;
			continue;
		}

		int32 BoundaryVert = -1;
		if (T < JOULE::GWalkSnapTol)
		{
			BoundaryVert = U;
		}
		else if (T > 1.0 - JOULE::GWalkSnapTol)
		{
			BoundaryVert = V;
		}
		else
		{
			BoundaryVert = Work.InsertVertex(BoundaryPoint, FineBvh, FineComponentForPosition(Seams, Match, Pos), &Match.Fine.OfTri);
		}
		if (BoundaryVert < 0 || BoundaryVert == SeamVertexOfPosition[Pos])
		{
			++Build.NumTipsUnextended;
			continue;
		}

		const int32 Seg = Seams.AddExtension(Pos, Work.Pos[BoundaryVert]);
		if (Seg < 0)
		{
			++Build.NumTipsUnextended;
			continue;
		}
		SeamVertexOfPosition.push_back(BoundaryVert);
		++Build.NumTipsExtended;
	}

	Build.SecInsert = FPlatformTime::Seconds() - Mark;
	Mark = FPlatformTime::Seconds();

	JOULE::FSeamWalker Walker(Work);
	for (int32 Vert : SeamVertexOfPosition)
	{
		if (Vert >= 0)
		{
			Walker.SeamVertices.insert(Vert);
		}
	}
	for (const JOULE::FSeamSegment& Segment : Seams.Segments)
	{
		const int32 Va = SeamVertexOfPosition[Segment.PosA];
		const int32 Vb = SeamVertexOfPosition[Segment.PosB];
		if (Va >= 0 && Vb >= 0 && Work.EdgeFaceCount(Va, Vb) > 0)
		{
			Walker.BlockedEdges.insert(JOULE::PackUndirectedEdge(Va, Vb));
		}
	}

	std::vector<JOULE::FRawCrossing> Raw;
	std::unordered_map<int32, std::vector<JOULE::FCutChord>> ChordsPerTri;
	for (int32 Seg = 0; Seg < static_cast<int32>(Seams.Segments.size()); ++Seg)
	{
		const JOULE::FSeamSegment& Segment = Seams.Segments[Seg];
		const int32 Va = SeamVertexOfPosition[Segment.PosA];
		const int32 Vb = SeamVertexOfPosition[Segment.PosB];
		if (Va < 0 || Vb < 0)
		{
			++Build.NumFailed;
			continue;
		}
		if (Va == Vb)
		{
			// Both coarse positions landed on one fine vertex: nothing to realize for this segment
			++Build.NumCollapsed;
			continue;
		}

		const JOULE::FWalkResult R = Walker.WalkSegment(Work.Pos[Va], Work.Pos[Vb], Va, Vb);
		if (!R.bOk)
		{
			if (Build.NumFailed < GNppFailureLogMax)
			{
				const std::vector<int32> Plain = Walker.GraphShortestPathAvoiding(Va, Vb, false, false);
				JOULE_LOG(Display, Transfer, "SEGMENT FAILED: %d (%.4f %.4f %.4f)->(%.4f %.4f %.4f) len %.4f, fine verts %d (%zu tris) -> %d (%zu tris), plain graph path %zu verts, degrees %d/%d",
					Seg, Seams.Positions[Segment.PosA](0), Seams.Positions[Segment.PosA](1), Seams.Positions[Segment.PosA](2),
					Seams.Positions[Segment.PosB](0), Seams.Positions[Segment.PosB](1), Seams.Positions[Segment.PosB](2),
					(Seams.Positions[Segment.PosA] - Seams.Positions[Segment.PosB]).norm(), Va, Work.VertTris[Va].size(), Vb,
					Work.VertTris[Vb].size(), Plain.size(), Seams.Degree(Segment.PosA), Seams.Degree(Segment.PosB));
			}
			++Build.NumFailed;
			continue;
		}
		Walker.Commit(R);

		switch (R.Mode)
		{
		case JOULE::ESeamWalkMode::Forward: ++Build.NumForward; break;
		case JOULE::ESeamWalkMode::Reverse: ++Build.NumReverse; break;
		case JOULE::ESeamWalkMode::Graph:   ++Build.NumGraph;   break;
		default: break;
		}

		const int32 Offset = static_cast<int32>(Raw.size());
		for (JOULE::FRawCrossing Crossing : R.Crossings)
		{
			Crossing.Segment = Seg;
			Raw.push_back(Crossing);
		}

		for (int32 i = 1; i + 1 < static_cast<int32>(R.Tags.size()); ++i)
		{
			Build.NumSnapped += R.Tags[i].IsVertex() ? 1 : 0;
		}

		for (int32 i = 0; i < static_cast<int32>(R.Tris.size()); ++i)
		{
			if (R.Tris[i] < 0)
			{
				continue;
			}

			JOULE::FCutChord Chord;
			Chord.P = R.Tags[i];
			Chord.Q = R.Tags[i + 1];
			Chord.Segment = Seg;
			if (Chord.P.Crossing >= 0)
			{
				Chord.P.Crossing += Offset;
			}
			if (Chord.Q.Crossing >= 0)
			{
				Chord.Q.Crossing += Offset;
			}
			ChordsPerTri[R.Tris[i]].push_back(Chord);
		}
	}

	Build.SecWalk = FPlatformTime::Seconds() - Mark;
	Mark = FPlatformTime::Seconds();

	JOULE::FCutRetriangulator Retriangulator(Work, TriSense, Build.Cut);
	Retriangulator.Run(Raw, ChordsPerTri);
	Build.SecRetriangulate = FPlatformTime::Seconds() - Mark;
	Mark = FPlatformTime::Seconds();

	JOULE::FSectorSplitter Splitter(Build.Cut, Build.Copies);
	Splitter.Run();
	Build.SecSectors = FPlatformTime::Seconds() - Mark;
}

JOULE::FFieldTransferSource JOULE::BuildFieldTransferSource(const FBuildContext& Ctx, FSolvedChartSet& Set,
                                                            const FNppCoarseAssembly& Coarse, int32& OutSkippedPieces)
{
	JOULE::FFieldTransferSource Out;
	OutSkippedPieces = 0;

	// Positions used by two atlas vertices are seam duplicates with two uvs; they cannot anchor a placement
	std::map<JOULE::FRestKey, int32> AtlasVertAtRest;
	for (int32 Vert = 0; Vert < static_cast<int32>(Coarse.Rest.rows()); ++Vert)
	{
		const auto Found = AtlasVertAtRest.find(JOULE::RestKey(Coarse.Rest, Vert));
		if (Found == AtlasVertAtRest.end())
		{
			AtlasVertAtRest.emplace(JOULE::RestKey(Coarse.Rest, Vert), Vert);
		}
		else
		{
			Found->second = INDEX_NONE;
		}
	}

	std::vector<const JOULE::FMesh*> PieceMeshes;
	std::vector<std::map<JOULE::FRestKey, std::vector<int32>>> PieceVertsAtRest;
	for (JOULE::FChart* Piece : Set.FieldPieces())
	{
		// A piece without its session (an island, a re-tessellated parent) has no state to read; tested before the cache so nothing is rebuilt for it
		const JOULE::MatX& UState = Piece->Field.Session.UState;
		if (UState.rows() == 0)
		{
			++OutSkippedPieces;
			continue;
		}

		const JOULE::FJouleCache& Cache = Piece->Cache(Ctx);
		if (UState.rows() != Cache.Coupling.NumMasters || UState.squaredNorm() == 0.0)
		{
			++OutSkippedPieces;
			continue;
		}

		JOULE::FCarriedPiece Carried;
		Carried.Placement = JOULE::RecoverPlacement(Piece->Mesh, Coarse.Uv, AtlasVertAtRest);
		if (Carried.Placement.Matched < 2)
		{
			++OutSkippedPieces;
			continue;
		}

		Carried.Cache = &Cache;
		Carried.Slots = JOULE::FieldCornerUvSlots(Ctx, *Piece, Piece->Mesh.V);
		const JOULE::VecXi& LeafDepth = Cache.Coupling.LeafDepth;
		const JOULE::MatXi& LeafI = Cache.Coupling.LeafI;
		const JOULE::MatXi& LeafCorner = Cache.Coupling.LeafCorner;
		std::vector<std::vector<int32>> SlotLeaves(static_cast<size_t>(std::max(Cache.Coupling.NumDof, Cache.Coupling.Prolong.NumSlots)));
		for (int32 Leaf = 0; Leaf < static_cast<int32>(LeafDepth.size()); ++Leaf)
		{
			Carried.Leaves.emplace(JOULE::FFieldLattice::CellKey(LeafDepth(Leaf), LeafI(Leaf, 0), LeafI(Leaf, 1), LeafI(Leaf, 2)), Leaf);
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const int32 Slot = LeafCorner(Leaf, Corner);
				if (Slot != INDEX_NONE && Slot < static_cast<int32>(SlotLeaves.size()))
				{
					SlotLeaves[Slot].push_back(Leaf);
				}
			}
		}

		std::map<JOULE::FRestKey, std::vector<int32>> VertsAtRest;
		for (int32 Vert = 0; Vert < Piece->Mesh.NumVerts(); ++Vert)
		{
			VertsAtRest[JOULE::RestKey(Piece->Mesh.VRest, Vert)].push_back(Vert);
		}

		Out.Pieces.push_back(std::move(Carried));
		Out.SlotLeaves.push_back(std::move(SlotLeaves));
		PieceMeshes.push_back(&Piece->Mesh);
		PieceVertsAtRest.push_back(std::move(VertsAtRest));
	}

	// Each coarse face belongs to the piece holding all three of its rest positions; among a seam's copies the
	// piece vertex whose placed uv matches the atlas vertex is the one on this face's side
	const int32 NumFaces = static_cast<int32>(Coarse.F.rows());
	Out.PieceOfFace.assign(NumFaces, INDEX_NONE);
	Out.FaceSlots.assign(NumFaces, std::array<int32, JOULE::GFieldTransferFaceSlots>());
	Out.FaceUvSize.assign(NumFaces, 0.0);
	for (int32 Face = 0; Face < NumFaces; ++Face)
	{
		std::array<int32, JOULE::GFieldTransferFaceSlots>& Slots = Out.FaceSlots[Face];
		Slots.fill(INDEX_NONE);
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const JOULE::Vec2 U0 = Coarse.Uv.row(Coarse.F(Face, Corner)).transpose();
			const JOULE::Vec2 U1 = Coarse.Uv.row(Coarse.F(Face, (Corner + 1) % 3)).transpose();
			Out.FaceUvSize[Face] = std::max(Out.FaceUvSize[Face], (U1 - U0).norm());
		}

		for (int32 Piece = 0; Piece < static_cast<int32>(Out.Pieces.size()) && Out.PieceOfFace[Face] == INDEX_NONE; ++Piece)
		{
			const JOULE::FMesh& PieceMesh = *PieceMeshes[Piece];
			const JOULE::MatXi& VDof = Out.Pieces[Piece].Cache->Binding.VDof;
			int32 Matched = 0;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 AtlasVert = Coarse.F(Face, Corner);
				const auto Found = PieceVertsAtRest[Piece].find(JOULE::RestKey(Coarse.Rest, AtlasVert));
				if (Found == PieceVertsAtRest[Piece].end())
				{
					break;
				}

				const JOULE::Vec2 AtlasUv = Coarse.Uv.row(AtlasVert).transpose();
				int32 Best = INDEX_NONE;
				double BestGap = std::numeric_limits<double>::max();
				for (int32 Vert : Found->second)
				{
					const double Gap = (Out.Pieces[Piece].Placement.Place(PieceMesh.V.row(Vert).transpose()) - AtlasUv).norm();
					if (Gap < BestGap)
					{
						BestGap = Gap;
						Best = Vert;
					}
				}
				if (Best == INDEX_NONE || Best >= static_cast<int32>(VDof.rows()))
				{
					break;
				}

				for (int32 Dof = 0; Dof < 8; ++Dof)
				{
					Slots[Corner * 8 + Dof] = VDof(Best, Dof);
				}
				++Matched;
			}

			if (Matched == 3)
			{
				Out.PieceOfFace[Face] = Piece;
			}
			else
			{
				Slots.fill(INDEX_NONE);
			}
		}
	}

	return Out;
}

static JOULE::FGapStats FieldGapOnCut(const JOULE::FSeamCutMesh& Cut, const std::vector<JOULE::Vec2>& Uv, const std::vector<int32>& Host,
                                      const JOULE::FFieldTransferSource& Source, const std::vector<JOULE::FSurfaceProbeSample>& Samples,
                                      double UvToWorld, double TexelWorld, int32& OutSkipped, int32& OutAboveTexel)
{
	std::vector<double> Gaps;
	Gaps.reserve(Samples.size());
	OutSkipped = 0;
	OutAboveTexel = 0;
	for (const JOULE::FSurfaceProbeSample& Sample : Samples)
	{
		const std::array<int32, 3>& F = Cut.Faces[Sample.Face];

		// The piece of the first hosted corner
		int32 Piece = INDEX_NONE;
		for (int32 Corner = 0; Corner < 3 && Piece == INDEX_NONE; ++Corner)
		{
			const int32 Face = Host[F[Corner]];
			Piece = Face >= 0 ? Source.PieceOfFace[Face] : INDEX_NONE;
		}
		if (Piece == INDEX_NONE)
		{
			++OutSkipped;
			continue;
		}

		const JOULE::Vec3 P = Sample.Bary(0) * Cut.Pos[F[0]] + Sample.Bary(1) * Cut.Pos[F[1]] + Sample.Bary(2) * Cut.Pos[F[2]];
		const JOULE::Vec2 LinearUv = Sample.Bary(0) * Uv[F[0]] + Sample.Bary(1) * Uv[F[1]] + Sample.Bary(2) * Uv[F[2]];
		const int32 Leaf = JOULE::LocatePieceLeaf(Source.Pieces[Piece], P);
		JOULE::Vec2 FieldUv = JOULE::Vec2::Zero();
		bool bDetermined = false;
		if (Leaf == INDEX_NONE || !JOULE::EvaluatePieceField(Source.Pieces[Piece], Leaf, P, FieldUv, bDetermined) || !bDetermined)
		{
			++OutSkipped;
			continue;
		}

		const double Gap = (FieldUv - LinearUv).norm() * UvToWorld;
		OutAboveTexel += Gap > TexelWorld ? 1 : 0;
		Gaps.push_back(Gap);
	}

	return JOULE::GapStats(Gaps);
}

static double FieldTransferSignedArea(const JOULE::FSeamCutMesh& Cut, const std::vector<JOULE::Vec2>& Uv, const std::vector<double>& TriSense, int32 Face)
{
	const std::array<int32, 3>& F = Cut.Faces[Face];
	const JOULE::Vec2 E1 = Uv[F[1]] - Uv[F[0]];
	const JOULE::Vec2 E2 = Uv[F[2]] - Uv[F[0]];
	return 0.5 * (E1(0) * E2(1) - E1(1) * E2(0)) * TriSense[Cut.FaceOrigin[Face]];
}

struct FFieldUntangleRegion
{
	/** Region faces, ascending */
	std::vector<int32> Faces;

	/** Region vertices the untangle moves, ascending */
	std::vector<int32> Free;

	/** Faces inverted when the region was seeded */
	int32 Seeds = 0;

	/** Descent iterations spent */
	int32 Iterations = 0;

	/** Faces still inverted at the end */
	int32 Inverted = 0;

	/** Root mean square distance of the free vertices from the field, uv */
	double Residual = 0.0;

	/** The region gave up and took the linear uv */
	bool bFailed = false;
};

static double FieldUntanglePenalty(double Area, double Reference)
{
	const double Deficit = GFieldUntangleAreaFraction * Reference - Area;
	return Deficit > 0.0 ? (Deficit / Reference) * (Deficit / Reference) : 0.0;
}

static double FieldUntangleEnergy(const JOULE::FSeamCutMesh& Cut, const std::vector<JOULE::Vec2>& Uv, const std::vector<double>& TriSense,
                                  const FFieldUntangleRegion& Region, const std::vector<JOULE::Vec2>& Target, const std::vector<double>& AreaRef,
                                  const std::vector<char>& bPenalised, double Mu)
{
	double Energy = 0.0;
	for (int32 Vert : Region.Free)
	{
		Energy += (Uv[Vert] - Target[Vert]).squaredNorm();
	}
	for (int32 Face : Region.Faces)
	{
		if (bPenalised[Face])
		{
			Energy += Mu * FieldUntanglePenalty(FieldTransferSignedArea(Cut, Uv, TriSense, Face), AreaRef[Face]);
		}
	}

	return Energy;
}

static void FieldUntangleGradient(const JOULE::FSeamCutMesh& Cut, const std::vector<JOULE::Vec2>& Uv, const std::vector<double>& TriSense,
                                  const FFieldUntangleRegion& Region, const std::vector<JOULE::Vec2>& Target, const std::vector<double>& AreaRef,
                                  const std::vector<char>& bPenalised, const std::vector<char>& bFree, double Mu,
                                  std::vector<JOULE::Vec2>& OutGradient, std::vector<double>& OutCurvature)
{
	for (int32 Vert : Region.Free)
	{
		OutGradient[Vert] = GFieldUntangleDataCurvature * (Uv[Vert] - Target[Vert]);
		OutCurvature[Vert] = GFieldUntangleDataCurvature;
	}

	// The penalty pushes a deficient face's free corners along the area gradient
	for (int32 Face : Region.Faces)
	{
		if (!bPenalised[Face])
		{
			continue;
		}

		const double Area = FieldTransferSignedArea(Cut, Uv, TriSense, Face);
		const double Deficit = GFieldUntangleAreaFraction * AreaRef[Face] - Area;
		if (Deficit <= 0.0)
		{
			continue;
		}

		// Gauss-Newton curvature of the penalty along each corner, for the diagonal preconditioner
		const double Half = 0.5 * TriSense[Cut.FaceOrigin[Face]];
		const double Weight = 2.0 * Mu / (AreaRef[Face] * AreaRef[Face]);
		const double Scale = -Weight * Deficit * Half;
		const std::array<int32, 3>& F = Cut.Faces[Face];
		const JOULE::Vec2& A = Uv[F[0]];
		const JOULE::Vec2& B = Uv[F[1]];
		const JOULE::Vec2& C = Uv[F[2]];
		const JOULE::Vec2 DA(B(1) - C(1), C(0) - B(0));
		const JOULE::Vec2 DB(C(1) - A(1), A(0) - C(0));
		const JOULE::Vec2 DC(A(1) - B(1), B(0) - A(0));
		if (bFree[F[0]])
		{
			OutGradient[F[0]] += Scale * DA;
			OutCurvature[F[0]] += Weight * Half * Half * DA.squaredNorm();
		}
		if (bFree[F[1]])
		{
			OutGradient[F[1]] += Scale * DB;
			OutCurvature[F[1]] += Weight * Half * Half * DB.squaredNorm();
		}
		if (bFree[F[2]])
		{
			OutGradient[F[2]] += Scale * DC;
			OutCurvature[F[2]] += Weight * Half * Half * DC.squaredNorm();
		}
	}
}

static int32 FieldUntangleInverted(const JOULE::FSeamCutMesh& Cut, const std::vector<JOULE::Vec2>& Uv, const std::vector<double>& TriSense,
                                   const FFieldUntangleRegion& Region, const std::vector<char>& bPenalised)
{
	int32 Inverted = 0;
	for (int32 Face : Region.Faces)
	{
		Inverted += bPenalised[Face] && FieldTransferSignedArea(Cut, Uv, TriSense, Face) <= 0.0 ? 1 : 0;
	}

	return Inverted;
}

static void FieldUntangleRegion(const JOULE::FSeamCutMesh& Cut, const std::vector<double>& TriSense, const std::vector<JOULE::Vec2>& Base,
                                const std::vector<JOULE::Vec2>& Target, const std::vector<double>& AreaRef, const std::vector<char>& bPenalised,
                                std::vector<char>& bFree, std::vector<JOULE::Vec2>& Gradient, std::vector<double>& Curvature,
                                std::vector<JOULE::Vec2>& Trial,
                                FFieldUntangleRegion& Region, std::vector<JOULE::Vec2>& Uv)
{
	// Closest map to the field with no folded face: least squares to the field, a quadratic penalty on every face
	// whose signed area drops under a fraction of its linear-map area, the penalty growing until nothing is inverted
	double MeanDisplacement2 = 0.0;
	for (int32 Vert : Region.Free)
	{
		bFree[Vert] = 1;
		Trial[Vert] = Uv[Vert];
		MeanDisplacement2 += (Target[Vert] - Base[Vert]).squaredNorm();
	}
	MeanDisplacement2 /= static_cast<double>(std::max<size_t>(Region.Free.size(), 1));
	double Mu = GFieldUntanglePenalty * std::max(MeanDisplacement2, GFieldUntangleGradientFloor);

	for (int32 Stage = 0; Stage < GFieldUntangleContinuation; ++Stage)
	{
		for (int32 Iter = 0; Iter < GFieldUntangleIterations; ++Iter)
		{
			FieldUntangleGradient(Cut, Uv, TriSense, Region, Target, AreaRef, bPenalised, bFree, Mu, Gradient, Curvature);
			double GradientNorm2 = 0.0;
			for (int32 Vert : Region.Free)
			{
				GradientNorm2 += Gradient[Vert].squaredNorm();
			}
			if (GradientNorm2 < GFieldUntangleGradientFloor)
			{
				break;
			}

			// Diagonally preconditioned descent with backtracking
			const double Energy = FieldUntangleEnergy(Cut, Uv, TriSense, Region, Target, AreaRef, bPenalised, Mu);
			double Step = GFieldUntangleStep;
			bool bAccepted = false;
			for (int32 Backtrack = 0; Backtrack < GFieldUntangleBacktracks && !bAccepted; ++Backtrack)
			{
				for (int32 Vert : Region.Free)
				{
					Trial[Vert] = Uv[Vert] - (Step / Curvature[Vert]) * Gradient[Vert];
				}
				if (FieldUntangleEnergy(Cut, Trial, TriSense, Region, Target, AreaRef, bPenalised, Mu) < Energy)
				{
					bAccepted = true;
				}
				else
				{
					Step *= GFieldUntangleStepShrink;
				}
			}
			if (!bAccepted)
			{
				break;
			}

			for (int32 Vert : Region.Free)
			{
				Uv[Vert] = Trial[Vert];
			}
			++Region.Iterations;
		}

		Region.Inverted = FieldUntangleInverted(Cut, Uv, TriSense, Region, bPenalised);
		if (Region.Inverted == 0)
		{
			break;
		}
		Mu *= GFieldUntanglePenaltyGrowth;
	}

	// Still folded? Take the linear uv instead when it folds fewer faces
	if (Region.Inverted > 0)
	{
		Region.bFailed = true;
		for (int32 Vert : Region.Free)
		{
			Trial[Vert] = Base[Vert];
		}
		const int32 LinearInverted = FieldUntangleInverted(Cut, Trial, TriSense, Region, bPenalised);
		if (LinearInverted < Region.Inverted)
		{
			for (int32 Vert : Region.Free)
			{
				Uv[Vert] = Base[Vert];
			}
			Region.Inverted = LinearInverted;
		}
	}

	Region.Residual = 0.0;
	for (int32 Vert : Region.Free)
	{
		Region.Residual += (Uv[Vert] - Target[Vert]).squaredNorm();
		bFree[Vert] = 0;
	}
	Region.Residual = std::sqrt(Region.Residual / static_cast<double>(std::max<size_t>(Region.Free.size(), 1)));
}

static std::vector<FFieldUntangleRegion> BuildFieldUntangleRegions(const JOULE::FSeamCutMesh& Cut, const std::vector<double>& TriSense,
                                                                   const JOULE::FSeamUvAssigner& Assigner, const std::vector<JOULE::Vec2>& Uv,
                                                                   const std::vector<char>& bPenalised, std::vector<char>& OutSeedFace,
                                                                   std::vector<char>& OutRegionFace)
{
	const int32 NumFaces = static_cast<int32>(Cut.Faces.size());
	OutSeedFace.assign(NumFaces, 0);
	for (int32 Face = 0; Face < NumFaces; ++Face)
	{
		OutSeedFace[Face] = bPenalised[Face] && FieldTransferSignedArea(Cut, Uv, TriSense, Face) <= 0.0 ? 1 : 0;
	}

	// The seeds grown by a few rings of faces around their vertices
	OutRegionFace = OutSeedFace;
	for (int32 Ring = 0; Ring < GFieldUntangleRings; ++Ring)
	{
		std::vector<char> Grown = OutRegionFace;
		for (int32 Face = 0; Face < NumFaces; ++Face)
		{
			if (!OutRegionFace[Face])
			{
				continue;
			}
			for (int32 Corner : Cut.Faces[Face])
			{
				for (int32 i = Assigner.VertFaceStart[Corner]; i < Assigner.VertFaceStart[Corner + 1]; ++i)
				{
					Grown[Assigner.VertFaceData[i]] = 1;
				}
			}
		}
		OutRegionFace = std::move(Grown);
	}

	// Connected components of the grown set, faces joined through shared vertices
	std::vector<FFieldUntangleRegion> Regions;
	std::vector<char> Visited(NumFaces, 0);
	std::vector<int32> Stack;
	for (int32 Seed = 0; Seed < NumFaces; ++Seed)
	{
		if (!OutRegionFace[Seed] || Visited[Seed])
		{
			continue;
		}

		FFieldUntangleRegion Region;
		Stack.assign(1, Seed);
		Visited[Seed] = 1;
		while (!Stack.empty())
		{
			const int32 Face = Stack.back();
			Stack.pop_back();
			Region.Faces.push_back(Face);
			Region.Seeds += OutSeedFace[Face] ? 1 : 0;
			for (int32 Corner : Cut.Faces[Face])
			{
				for (int32 i = Assigner.VertFaceStart[Corner]; i < Assigner.VertFaceStart[Corner + 1]; ++i)
				{
					const int32 Next = Assigner.VertFaceData[i];
					if (OutRegionFace[Next] && !Visited[Next])
					{
						Visited[Next] = 1;
						Stack.push_back(Next);
					}
				}
			}
		}
		std::sort(Region.Faces.begin(), Region.Faces.end());

		// Free = displaced vertices whose every face lies inside the region; the rest of the region is pinned
		std::vector<int32> Verts;
		for (int32 Face : Region.Faces)
		{
			for (int32 Corner : Cut.Faces[Face])
			{
				Verts.push_back(Corner);
			}
		}
		std::sort(Verts.begin(), Verts.end());
		Verts.erase(std::unique(Verts.begin(), Verts.end()), Verts.end());
		for (int32 Vert : Verts)
		{
			bool bInterior = Assigner.Guard[Vert] == JOULE::EFieldTransferGuard::Displaced;
			for (int32 i = Assigner.VertFaceStart[Vert]; i < Assigner.VertFaceStart[Vert + 1] && bInterior; ++i)
			{
				bInterior = OutRegionFace[Assigner.VertFaceData[i]] != 0;
			}
			if (bInterior)
			{
				Region.Free.push_back(Vert);
			}
		}

		Regions.push_back(std::move(Region));
	}

	return Regions;
}

static void DisplaceOntoField(const JOULE::FSeamCutMesh& Cut, const std::vector<double>& TriSense, JOULE::FSeamUvAssigner& Assigner,
                              double UvToWorld, double TexelWorld, std::vector<char>& OutSeedFace, std::vector<char>& OutRegionFace,
                              FFieldTransferStats& Stats)
{
	const int32 NumVerts = static_cast<int32>(Cut.Pos.size());
	const int32 NumFaces = static_cast<int32>(Cut.Faces.size());
	const std::vector<JOULE::Vec2> Base = Assigner.Uv;
	std::vector<JOULE::Vec2> Target(NumVerts);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		Target[Vert] = Base[Vert] + Assigner.Displacement[Vert];
		Stats.Displaced += Assigner.Guard[Vert] == JOULE::EFieldTransferGuard::Displaced ? 1 : 0;
	}

	// Faces inverted in the linear map stay out of the accounting; every other face keeps a positive area
	std::vector<char> bPenalised(NumFaces, 1);
	std::vector<double> AreaRef(NumFaces, 0.0);
	for (int32 Face = 0; Face < NumFaces; ++Face)
	{
		const double Area = FieldTransferSignedArea(Cut, Base, TriSense, Face);
		bPenalised[Face] = Area > 0.0 ? 1 : 0;
		AreaRef[Face] = std::max(std::abs(Area), GFieldUntangleAreaRefFloor);
	}

	// Start on the field everywhere, then untangle the fold regions
	Assigner.Uv = Target;
	std::vector<FFieldUntangleRegion> Regions = BuildFieldUntangleRegions(Cut, TriSense, Assigner, Assigner.Uv, bPenalised, OutSeedFace, OutRegionFace);
	std::vector<char> bFree(NumVerts, 0);
	std::vector<JOULE::Vec2> Gradient(NumVerts, JOULE::Vec2::Zero());
	std::vector<double> Curvature(NumVerts, GFieldUntangleDataCurvature);
	std::vector<JOULE::Vec2> Trial = Assigner.Uv;
	for (FFieldUntangleRegion& Region : Regions)
	{
		FieldUntangleRegion(Cut, TriSense, Base, Target, AreaRef, bPenalised, bFree, Gradient, Curvature, Trial, Region, Assigner.Uv);
		++Stats.Regions;
		Stats.Seeds += Region.Seeds;
		Stats.RegionFaces += static_cast<int32>(Region.Faces.size());
		Stats.FreeVertices += static_cast<int32>(Region.Free.size());
		Stats.Iterations += Region.Iterations;
		Stats.FailedRegions += Region.bFailed ? 1 : 0;
	}

	for (int32 Face = 0; Face < NumFaces; ++Face)
	{
		Stats.RemainingFolds += bPenalised[Face] && FieldTransferSignedArea(Cut, Assigner.Uv, TriSense, Face) <= 0.0 ? 1 : 0;
	}

	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		if (Assigner.Guard[Vert] == JOULE::EFieldTransferGuard::Displaced)
		{
			const double Off = (Assigner.Uv[Vert] - Target[Vert]).norm() * UvToWorld;
			Stats.Deviating += Off > TexelWorld ? 1 : 0;
			if (Off > 0.0)
			{
				Assigner.Guard[Vert] = JOULE::EFieldTransferGuard::Untangled;
				++Stats.Untangled;
			}
		}
		++Stats.GuardCount[static_cast<int32>(Assigner.Guard[Vert])];
	}
}

static void RunFieldTransfer(const JOULE::FSeamCutMesh& Cut, const std::vector<double>& TriSense, const JOULE::FNppCoarseAssembly& Coarse,
                             const JOULE::FFieldTransferSource& Source, JOULE::FSeamUvAssigner& Assigner,
                             double DenormInvScale, FFieldTransferStats& Stats)
{
	// One atlas uv unit in world units, from the coarse surface
	double Area3D = 0.0;
	double AreaUv = 0.0;
	for (int32 Face = 0; Face < static_cast<int32>(Coarse.F.rows()); ++Face)
	{
		const JOULE::Vec3 A = Coarse.Rest.row(Coarse.F(Face, 0)).transpose();
		const JOULE::Vec3 B = Coarse.Rest.row(Coarse.F(Face, 1)).transpose();
		const JOULE::Vec3 C = Coarse.Rest.row(Coarse.F(Face, 2)).transpose();
		Area3D += 0.5 * (B - A).cross(C - A).norm();
		const JOULE::Vec2 E1 = Coarse.Uv.row(Coarse.F(Face, 1)).transpose() - Coarse.Uv.row(Coarse.F(Face, 0)).transpose();
		const JOULE::Vec2 E2 = Coarse.Uv.row(Coarse.F(Face, 2)).transpose() - Coarse.Uv.row(Coarse.F(Face, 0)).transpose();
		AreaUv += 0.5 * std::abs(E1(0) * E2(1) - E1(1) * E2(0));
	}
	const double UvToWorld = AreaUv > 0.0 ? std::sqrt(Area3D / AreaUv) * DenormInvScale : 0.0;
	Stats.TexelWorld = UvToWorld / static_cast<double>(GFieldTransferProbeAtlasTexels);

	std::vector<double> Areas(Cut.Faces.size(), 0.0);
	for (int32 Face = 0; Face < static_cast<int32>(Cut.Faces.size()); ++Face)
	{
		const std::array<int32, 3>& F = Cut.Faces[Face];
		Areas[Face] = 0.5 * (Cut.Pos[F[1]] - Cut.Pos[F[0]]).cross(Cut.Pos[F[2]] - Cut.Pos[F[0]]).norm();
	}
	const std::vector<JOULE::FSurfaceProbeSample> Samples = JOULE::SampleSurfaceUniform(Areas, JOULE::GFieldTransferProbeSamples, JOULE::GFieldTransferProbeSeed);

	int32 AboveTexel = 0;
	Stats.Before = FieldGapOnCut(Cut, Assigner.Uv, Assigner.Host, Source, Samples, UvToWorld, Stats.TexelWorld, Stats.Skipped, AboveTexel);

	std::vector<char> SeedFace;
	std::vector<char> RegionFace;
	DisplaceOntoField(Cut, TriSense, Assigner, UvToWorld, Stats.TexelWorld, SeedFace, RegionFace, Stats);

	Stats.After = FieldGapOnCut(Cut, Assigner.Uv, Assigner.Host, Source, Samples, UvToWorld, Stats.TexelWorld, Stats.Skipped, AboveTexel);
	Stats.AboveTexel = Stats.After.Count > 0 ? static_cast<double>(AboveTexel) / Stats.After.Count : 0.0;
}

static int32 CountInvertedFaces(const JOULE::FSeamCutMesh& Cut, const std::vector<JOULE::Vec2>& Uv, const std::vector<double>& TriSense,
                               double& OutAreaFraction)
{
	int32 NumInverted = 0;
	double TotalArea = 0.0;
	double InvertedArea = 0.0;
	for (int32 Face = 0; Face < static_cast<int32>(Cut.Faces.size()); ++Face)
	{
		const std::array<int32, 3>& F = Cut.Faces[Face];
		const JOULE::Vec2 E1 = Uv[F[1]] - Uv[F[0]];
		const JOULE::Vec2 E2 = Uv[F[2]] - Uv[F[0]];
		const double Area = 0.5 * (E1(0) * E2(1) - E1(1) * E2(0));
		TotalArea += std::abs(Area);

		// Against the coarse orientation: a component wound the other way is not inverted, its raw area just is
		if (Area * TriSense[Cut.FaceOrigin[Face]] < 0.0)
		{
			++NumInverted;
			InvertedArea += std::abs(Area);
		}
	}
	OutAreaFraction = TotalArea > 0.0 ? InvertedArea / TotalArea : 0.0;

	return NumInverted;
}

struct FEdgeCorners
{
	/** Output vertex at the edge's first input vertex */
	int32 First = INDEX_NONE;

	/** Output vertex at the edge's second input vertex */
	int32 Second = INDEX_NONE;
};

/** Input vertex an output vertex stands for */
static int32 InputVertexOf(const JOULE::FJOULEResult& Out, int32 Vert)
{
	const JOULE::FVertexSource& Source = Out.Transfer.VertexSources[Vert];

	return Source.Vertices[1] == INDEX_NONE ? Source.Vertices[0] : INDEX_NONE;
}

static uint64 InputEdgeKey(int32 From, int32 To)
{
	return (static_cast<uint64>(static_cast<uint32>(From)) << 32) | static_cast<uint32>(To);
}

static void RegisterOutputEdges(const JOULE::FJOULEResult& Out, int32 Face, std::unordered_map<uint64, FEdgeCorners>& CornersOfEdge)
{
	for (int32 Corner = 0; Corner < 3; ++Corner)
	{
		const int32 A = Out.Transfer.Indices[3 * Face + Corner];
		const int32 B = Out.Transfer.Indices[3 * Face + (Corner + 1) % 3];
		const int32 InputA = InputVertexOf(Out, A);
		const int32 InputB = InputVertexOf(Out, B);

		if (InputA != INDEX_NONE && InputB != INDEX_NONE)
		{
			CornersOfEdge[InputEdgeKey(InputA, InputB)] = FEdgeCorners{A, B};
		}
	}
}

/** Corners of a dropped face from the faces across its edges, longest shared edge first */
static bool ResolveFromNeighbours(
	const JOULE::MatXi& InputF,
	const JOULE::MatX& InputRest,
	int32 InputFace,
	const std::unordered_map<uint64, FEdgeCorners>& CornersOfEdge,
	int32* OutCorners)
{
	int32 Order[3] = {0, 1, 2};
	double Length[3];
	for (int32 Corner = 0; Corner < 3; ++Corner)
	{
		Length[Corner] = (InputRest.row(InputF(InputFace, Corner)) - InputRest.row(InputF(InputFace, (Corner + 1) % 3))).norm();
	}

	std::sort(Order, Order + 3, [&Length](int32 X, int32 Y) { return Length[X] > Length[Y]; });

	bool bAny = false;
	for (const int32 Corner : Order)
	{
		const int32 From = InputF(InputFace, Corner);
		const int32 To = InputF(InputFace, (Corner + 1) % 3);
		const auto Found = CornersOfEdge.find(InputEdgeKey(To, From));
		if (Found == CornersOfEdge.end())
		{
			continue;
		}

		// Only a neighbour that agrees with the corners taken so far
		const int32 NextCorner = (Corner + 1) % 3;
		if ((OutCorners[Corner] != INDEX_NONE && OutCorners[Corner] != Found->second.Second)
			|| (OutCorners[NextCorner] != INDEX_NONE && OutCorners[NextCorner] != Found->second.First))
		{
			continue;
		}

		OutCorners[Corner] = Found->second.Second;
		OutCorners[NextCorner] = Found->second.First;
		bAny = true;
	}

	return bAny;
}

struct FTransferOutput
{
	int32 CornerVertex(int32 InputVert, int32 CutVert)
	{
		if (CutVert == Weld.WeldedOf[InputVert])
		{
			return InputVert;
		}

		const uint64 Key = (static_cast<uint64>(InputVert) << 32) | static_cast<uint32>(CutVert);
		const auto Found = CopyOf.find(Key);
		if (Found != CopyOf.end())
		{
			return Found->second;
		}

		const FVector2f Uv(static_cast<float>(Assigner.Uv[CutVert](0)), static_cast<float>(Assigner.Uv[CutVert](1)));
		const int32 Copy = CopyWithUv(InputVert, Uv);
		CopyOf.emplace(Key, Copy);

		return Copy;
	}

	int32 CopyWithUv(int32 InputVert, FVector2f Uv)
	{
		const int32 Copy = Out.Transfer.Positions.Num();
		Out.Transfer.Positions.Add(FVector3d(InputRest(InputVert, 0), InputRest(InputVert, 1), InputRest(InputVert, 2)));
		Out.Transfer.VertexUVs.Add(Uv);
		JOULE::FVertexSource Source;
		Source.Vertices[0] = InputVert;
		Out.Transfer.VertexSources.Add(Source);
		++NumCopies;

		return Copy;
	}

	int32 InsertedVertex(int32 CutVert)
	{
		const auto Found = InsertedOf.find(CutVert);
		if (Found != InsertedOf.end())
		{
			return Found->second;
		}

		JOULE::FVertexSource Source = Cut.Sources[CutVert];
		for (int32 i = 0; i < 3; ++i)
		{
			Source.Vertices[i] = Source.Vertices[i] >= 0 ? Weld.OriginalOf[Source.Vertices[i]] : Source.Vertices[i];
		}

		const int32 Vert = Out.Transfer.Positions.Num();
		Out.Transfer.Positions.Add(FVector3d(Cut.Pos[CutVert](0), Cut.Pos[CutVert](1), Cut.Pos[CutVert](2)));
		Out.Transfer.VertexUVs.Add(FVector2f(static_cast<float>(Assigner.Uv[CutVert](0)), static_cast<float>(Assigner.Uv[CutVert](1))));
		Out.Transfer.VertexSources.Add(Source);
		InsertedOf.emplace(CutVert, Vert);
		++NumInserted;

		return Vert;
	}

	int32 ChartOf(const std::array<int32, 3>& CutFace, const JOULE::FNppCoarseAssembly& Coarse) const
	{
		int32 Chart = 0;
		for (const int32 CutVert : CutFace)
		{
			const int32 Host = Assigner.Host[CutVert];
			Chart = Host >= 0 ? Coarse.Chart(Coarse.F(Host, 0)) : Chart;
		}

		return Chart;
	}

	/** Result being written */
	JOULE::FJOULEResult& Out;

	/** The projection's repaired copy of the input */
	const JOULE::FInputWeld& Weld;

	/** The repaired copy with the seams cut in */
	const JOULE::FSeamCutMesh& Cut;

	/** Uv and host per cut vertex */
	const JOULE::FSeamUvAssigner& Assigner;

	/** Input rest positions */
	const JOULE::MatX& InputRest;

	/** (input vertex, cut vertex) -> its seam copy */
	std::unordered_map<uint64, int32> CopyOf;

	/** Cut-inserted vertex -> output vertex */
	std::unordered_map<int32, int32> InsertedOf;

	/** Seam copies of input vertices */
	int32 NumCopies = 0;

	/** Vertices the cut inserted */
	int32 NumInserted = 0;
};

/** Fine vertex a cut vertex is, or a seam copy of */
static int32 CopiedFineVertex(const JOULE::FSeamCutMesh& Cut, int32 CutVert)
{
	const JOULE::FVertexSource& Source = Cut.Sources[CutVert];

	return Source.Vertices[1] == INDEX_NONE ? Source.Vertices[0] : INDEX_NONE;
}

/** Whether the repaired face runs its corners in the input face's order */
static bool SameWinding(const JOULE::MatXi& FineF, int32 FineFace, const int32* InputCornerFine)
{
	for (int32 Shift = 0; Shift < 3; ++Shift)
	{
		if (FineF(FineFace, 0) == InputCornerFine[Shift])
		{
			return FineF(FineFace, 1) == InputCornerFine[(Shift + 1) % 3];
		}
	}

	return true;
}

void JOULE::BackProject(const FBuildContext& Ctx, const FJOULEMesh& Orig, FSolvedChartSet& Set, FJOULEResult& Out, const FRunFrame& Frame)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::BackProject);
	const double TimeStart = FPlatformTime::Seconds();

	const bool bValidate = Ctx.Config.Run.bValidateTransfer;
	const double DenormInvScale = Frame.InvScale;
	const FNppCoarseAssembly Coarse = AssembleCoarse(Set);
	FillSource(Coarse, Out);

	const int32 NumInputVerts = Orig.Vertices.Num();
	const int32 NumInputTris = Orig.Indices.Num() / 3;
	MatX InputRest(NumInputVerts, 3);
	MatXi InputF(NumInputTris, 3);
	for (int32 Vert = 0; Vert < NumInputVerts; ++Vert)
	{
		InputRest.row(Vert) << Orig.Vertices[Vert].X, Orig.Vertices[Vert].Y, Orig.Vertices[Vert].Z;
	}
	for (int32 Tri = 0; Tri < NumInputTris; ++Tri)
	{
		InputF.row(Tri) << Orig.Indices[3 * Tri], Orig.Indices[3 * Tri + 1], Orig.Indices[3 * Tri + 2];
	}

	double PhaseMark = FPlatformTime::Seconds();
	FInputWeld Weld;
	Weld.Build(InputRest, InputF);
	const double SecWeld = FPlatformTime::Seconds() - PhaseMark;
	PhaseMark = FPlatformTime::Seconds();

	// The repaired copy is what the projection reads; the output stays the input
	if (Weld.bChanged)
	{
		JOULE_LOG(Display, Transfer, "Input repair (the reduce's, projection only): %d welded (%d refused), %d fan split(s), %d crack merge(s), %d folded twin(s), %d re-wound: %d -> %d verts, %d -> %d tris",
			Weld.Repair.Welded, Weld.Repair.WeldRefused, Weld.Repair.FanSplits, Weld.Repair.CrackMerged, Weld.Repair.TwinsDropped, Weld.Repair.Flipped,
			NumInputVerts, static_cast<int32>(Weld.Rest.rows()), NumInputTris, static_cast<int32>(Weld.F.rows()));
	}
	const MatX& FineRest = Weld.Rest;
	const MatXi& FineF = Weld.F;
	const int32 NumFineVerts = static_cast<int32>(FineRest.rows());
	const int32 NumFineTris = static_cast<int32>(FineF.rows());

	std::vector<double> FineEdgeLengths;
	FineEdgeLengths.reserve(static_cast<size_t>(NumFineTris) * 3);
	for (int32 Tri = 0; Tri < NumFineTris; ++Tri)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			FineEdgeLengths.push_back((FineRest.row(FineF(Tri, Corner)) - FineRest.row(FineF(Tri, (Corner + 1) % 3))).norm());
		}
	}
	double FineMedianEdge = 0.0;
	if (!FineEdgeLengths.empty())
	{
		std::nth_element(FineEdgeLengths.begin(), FineEdgeLengths.begin() + FineEdgeLengths.size() / 2, FineEdgeLengths.end());
		FineMedianEdge = FineEdgeLengths[FineEdgeLengths.size() / 2];
	}

	const std::vector<std::array<Vec3, 2>>& SourceBoundary = Set.SourceBoundary.Edges;

	// Pieces first: a seam is a tear inside one fine piece, coincident copies on separate pieces are not one
	FComponentMatch Match;
	Match.BuildComponents(NumFineVerts, FineF, static_cast<int32>(Coarse.Rest.rows()), Coarse.F);
	FTriBVH FineBvh;
	bool bFineBvh = false;
	if (Match.Fine.Num > 1)
	{
		FineBvh.Build(FineRest, FineF);
		bFineBvh = true;
	}
	const double SecBvhPieces = FPlatformTime::Seconds() - PhaseMark;
	PhaseMark = FPlatformTime::Seconds();

	Match.Build(Coarse.Rest, Coarse.F, FineRest, FineF, bFineBvh ? &FineBvh : nullptr);
	const double SecMatch = FPlatformTime::Seconds() - PhaseMark;
	PhaseMark = FPlatformTime::Seconds();

	std::vector<int32> FinePieceOfCoarseVert(Coarse.Rest.rows());
	for (int32 Vert = 0; Vert < static_cast<int32>(Coarse.Rest.rows()); ++Vert)
	{
		FinePieceOfCoarseVert[Vert] = Match.FineComponentOfCoarseVert(Vert);
	}

	FCoarseSeamGraph Seams;
	Seams.Build(Coarse.Rest, Coarse.F, Coarse.Uv, &SourceBoundary, &FinePieceOfCoarseVert);
	JOULE_LOG(Display, Transfer, "SEAM DELTA: source boundary %zu edge(s) before any cut; %d detected lip pair(s) were source seams (not realized), %zu seams are the pipeline's own",
		SourceBoundary.size(), Seams.NumSourceBoundarySegments, Seams.Segments.size());
	const double SecSeams = FPlatformTime::Seconds() - PhaseMark;
	PhaseMark = FPlatformTime::Seconds();
	const int32 NumCoarseSegments = static_cast<int32>(Seams.Segments.size());

	JOULE_LOG(Display, Transfer, "NPP transfer from %hs coarse (%d verts, %d tris): %d seam segments (%d recovered at T-junctions), %d side anomalies",
		Coarse.Label, static_cast<int32>(Coarse.Rest.rows()), static_cast<int32>(Coarse.F.rows()),
		NumCoarseSegments, Seams.NumTJunctionSegments, Seams.NumSideAnomalies);
	JOULE_LOG(Display, Transfer, "Lip chains: %d unmatched lip edges, %d chains between anchors, %d anchor pairs rejected",
		Seams.NumUnmatchedLipEdges, Seams.NumChains, Seams.NumChainPairsRejected);

	FCoarseSource CoarseSrc;
	CoarseSrc.Rest = &Coarse.Rest;
	CoarseSrc.F = &Coarse.F;
	CoarseSrc.Uv = &Coarse.Uv;

	FTriBVH CoarseBvh;
	CoarseBvh.Build(Coarse.Rest, Coarse.F);

	if (NumCoarseSegments > 0 && !bFineBvh)
	{
		FineBvh.Build(FineRest, FineF);
		bFineBvh = true;
	}

	const double SecBvh = SecBvhPieces + FPlatformTime::Seconds() - PhaseMark;
	PhaseMark = FPlatformTime::Seconds();
	int32 NumUnmatchedCoarseComponents = 0;
	for (int32 FineComponent : Match.FineOfCoarse)
	{
		NumUnmatchedCoarseComponents += FineComponent < 0 ? 1 : 0;
	}
	JOULE_LOG(Display, Transfer, "Components: fine %d, coarse %d (%d without a fine match)", Match.Fine.Num, Match.Coarse.Num, NumUnmatchedCoarseComponents);

	int32 NumWindingFlips = 0;
	const std::vector<double> TriSense = ComponentSenses(FineRest, FineF, Match.Fine, CoarseSrc, CoarseBvh, NumWindingFlips);
	const double SecSenses = FPlatformTime::Seconds() - PhaseMark;
	int32 NumFlippedTris = 0;
	for (double Sense : TriSense)
	{
		NumFlippedTris += Sense < 0.0 ? 1 : 0;
	}

	FNppSeamCutBuild Build;
	BuildSeamCut(Seams, TriSense, Match, FineRest, FineF, FineBvh, Build);
	const double TimeCut = FPlatformTime::Seconds();

	JOULE_LOG(Display, Transfer, "Seam cut: %d seam verts (%d failed inserts, up to %.2f fine edges off the surface), %d boundary tips extended (%d not); segments forward %d reverse %d graph %d failed %d collapsed %d; %d crossings snapped; %d -> %d verts, %d tris; %d sector copies, %d side fallbacks; %d fine tris wound opposite to the coarse (%d flipped against their own neighbours) (%.2fs)",
		Build.NumSeamVertices, Build.NumInsertFailed, FineMedianEdge > 0.0 ? Build.MaxOffSurface / FineMedianEdge : 0.0, Build.NumTipsExtended, Build.NumTipsUnextended, Build.NumForward,
		Build.NumReverse, Build.NumGraph, Build.NumFailed, Build.NumCollapsed, Build.NumSnapped, NumFineVerts,
		static_cast<int32>(Build.Cut.Pos.size()), static_cast<int32>(Build.Cut.Faces.size()),
		Build.Copies.NumCopies, Build.Cut.NumSideFallbacks, NumFlippedTris, NumWindingFlips, TimeCut - TimeStart);

	FSeamUvAssigner Assigner(Build.Cut, Build.Copies, Seams, CoarseSrc, TriSense, Build.PositionOfPathVertex);
	Assigner.Components = &Match;

	// Hosted originals read the solved field at the write; the displacement is applied once every uv is in
	FFieldTransferStats FieldStats;
	FFieldTransferSource FieldSource;
	const bool bFieldTransfer = Ctx.Config.Run.bFieldConsistentTransfer;
	if (bFieldTransfer)
	{
		FieldSource = BuildFieldTransferSource(Ctx, Set, Coarse, FieldStats.SkippedPieces);
		Assigner.Field = &FieldSource;
	}
	Assigner.Run(CoarseBvh);

	int32 NumUnresolved = 0;
	for (int32 Vert = 0; Vert < static_cast<int32>(Build.Cut.Pos.size()); ++Vert)
	{
		if (Assigner.bResolved[Vert])
		{
			continue;
		}

		++NumUnresolved;
		int32 Face = -1;
		Vec3 Bary;
		double DistSq = 0.0;
		if (Assigner.GlobalClosest(Vert, Face, Bary, DistSq))
		{
			Assigner.Uv[Vert] = CoarseSrc.UvAt(Face, Bary);
			Assigner.Host[Vert] = Face;
		}
	}

	JOULE_LOG(Display, Transfer, "Seam UVs: %d unresolved fallbacks (%.2fs)", NumUnresolved, FPlatformTime::Seconds() - TimeCut);

	if (bFieldTransfer)
	{
		RunFieldTransfer(Build.Cut, TriSense, Coarse, FieldSource, Assigner, DenormInvScale, FieldStats);
		Out.Summary.TransferFieldGapCm[0] = FieldStats.After.P50;
		Out.Summary.TransferFieldGapCm[1] = FieldStats.After.P90;
		Out.Summary.TransferFieldGapCm[2] = FieldStats.After.P99;
		JOULE_LOG(Display, Transfer, "Field transfer: gap to the solved field %.1f / %.1f / %.1f cm p50 / p90 / p99 (max %.1f) -> %.1f / %.1f / %.1f (max %.1f) over %d samples, %.2f%% above one texel of %d (%.2f cm), %d skipped; %d vertices displaced, %d moved off the field by the untangle (%d by more than a texel), held: %d no piece, %d no leaf, %d undetermined, %d sheet, %d magnitude; %d fold seeds in %d regions (%d faces, %d free vertices, %d iterations, %d regions fell back, %d faces still inverted); %d pieces skipped",
			FieldStats.Before.P50, FieldStats.Before.P90, FieldStats.Before.P99, FieldStats.Before.Max,
			FieldStats.After.P50, FieldStats.After.P90, FieldStats.After.P99, FieldStats.After.Max, FieldStats.After.Count,
			100.0 * FieldStats.AboveTexel, GFieldTransferProbeAtlasTexels, FieldStats.TexelWorld, FieldStats.Skipped,
			FieldStats.Displaced, FieldStats.Untangled, FieldStats.Deviating,
			FieldStats.GuardCount[static_cast<int32>(EFieldTransferGuard::NoPiece)], FieldStats.GuardCount[static_cast<int32>(EFieldTransferGuard::NoLeaf)],
			FieldStats.GuardCount[static_cast<int32>(EFieldTransferGuard::Undetermined)], FieldStats.GuardCount[static_cast<int32>(EFieldTransferGuard::Sheet)],
			FieldStats.GuardCount[static_cast<int32>(EFieldTransferGuard::Magnitude)],
			FieldStats.Seeds, FieldStats.Regions, FieldStats.RegionFaces, FieldStats.FreeVertices, FieldStats.Iterations, FieldStats.FailedRegions, FieldStats.RemainingFolds, FieldStats.SkippedPieces);
	}

	// Off
	else
	{
		JOULE_LOG(Display, Transfer, "Field transfer: off (Run.bFieldConsistentTransfer), the fine uv is the coarse map interpolated linearly");
	}

	const double TimeUv = FPlatformTime::Seconds();
	const FSeamCutMesh& Cut = Build.Cut;

	int32 NumCharts = 1;
	for (int32 Vert = 0; Vert < static_cast<int32>(Coarse.Chart.size()); ++Vert)
	{
		NumCharts = std::max(NumCharts, Coarse.Chart(Vert) + 1);
	}

	// The output is a copy of the input: its vertices, its faces and their winding; seams are the only change
	FTransferOutput Output{Out, Weld, Cut, Assigner, InputRest};
	Out.Transfer.Positions.SetNumUninitialized(NumInputVerts);
	Out.Transfer.VertexUVs.SetNumUninitialized(NumInputVerts);
	Out.Transfer.VertexSources.SetNumUninitialized(NumInputVerts);
	for (int32 Vert = 0; Vert < NumInputVerts; ++Vert)
	{
		const int32 CutVert = Weld.WeldedOf[Vert];
		Out.Transfer.Positions[Vert] = FVector3d(InputRest(Vert, 0), InputRest(Vert, 1), InputRest(Vert, 2));
		Out.Transfer.VertexUVs[Vert] = CutVert >= 0 ? FVector2f(static_cast<float>(Assigner.Uv[CutVert](0)), static_cast<float>(Assigner.Uv[CutVert](1))) : FVector2f::ZeroVector;
		Out.Transfer.VertexSources[Vert] = FVertexSource{};
		Out.Transfer.VertexSources[Vert].Vertices[0] = Vert;
	}

	std::vector<std::vector<int32>> CutFacesOf(FineF.rows());
	for (int32 Face = 0; Face < static_cast<int32>(Cut.Faces.size()); ++Face)
	{
		CutFacesOf[Cut.FaceOrigin[Face]].push_back(Face);
	}

	std::vector<int32> FineFaceOf(NumInputTris, -1);
	for (int32 FineFace = 0; FineFace < static_cast<int32>(Weld.FaceOf.size()); ++FineFace)
	{
		FineFaceOf[Weld.FaceOf[FineFace]] = FineFace;
	}

	Out.Transfer.Indices.Reset(NumInputTris * 3);
	Out.Transfer.FaceChartIndices.Reset(NumInputTris);
	int32 NumSplitFaces = 0;
	std::vector<int32> Dropped;
	for (int32 InputFace = 0; InputFace < NumInputTris; ++InputFace)
	{
		const int32 FineFace = FineFaceOf[InputFace];
		if (FineFace < 0)
		{
			Dropped.push_back(InputFace);
			continue;
		}

		const std::vector<int32>& Pieces = CutFacesOf[FineFace];
		bool bWhole = Pieces.size() == 1;
		for (int32 Corner = 0; Corner < 3 && bWhole; ++Corner)
		{
			bWhole = CopiedFineVertex(Cut, Cut.Faces[Pieces[0]][Corner]) >= 0;
		}

		// Untouched by the cut: the input face itself, a seam copy where its corner sits on one
		if (bWhole)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 FineVert = Weld.CornerOf[3 * InputFace + Corner];
				int32 CutVert = FineVert;
				for (int32 PieceCorner = 0; PieceCorner < 3; ++PieceCorner)
				{
					CutVert = CopiedFineVertex(Cut, Cut.Faces[Pieces[0]][PieceCorner]) == FineVert ? Cut.Faces[Pieces[0]][PieceCorner] : CutVert;
				}
				Out.Transfer.Indices.Add(Output.CornerVertex(InputF(InputFace, Corner), CutVert));
			}

			Out.Transfer.FaceChartIndices.Add(Output.ChartOf(Cut.Faces[Pieces[0]], Coarse));
			continue;
		}

		// Torn by a seam: its pieces, wound like the input face
		++NumSplitFaces;
		const bool bFlip = !SameWinding(FineF, FineFace, &Weld.CornerOf[3 * InputFace]);
		for (const int32 Piece : Pieces)
		{
			int32 Corners[3];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 CutVert = Cut.Faces[Piece][Corner];
				const int32 FineVert = CopiedFineVertex(Cut, CutVert);
				int32 InputVert = INDEX_NONE;
				for (int32 InputCorner = 0; InputCorner < 3 && FineVert >= 0; ++InputCorner)
				{
					InputVert = Weld.CornerOf[3 * InputFace + InputCorner] == FineVert ? InputF(InputFace, InputCorner) : InputVert;
				}
				Corners[Corner] = InputVert >= 0 ? Output.CornerVertex(InputVert, CutVert) : Output.InsertedVertex(CutVert);
			}

			Out.Transfer.Indices.Add(Corners[0]);
			Out.Transfer.Indices.Add(Corners[bFlip ? 2 : 1]);
			Out.Transfer.Indices.Add(Corners[bFlip ? 1 : 2]);
			Out.Transfer.FaceChartIndices.Add(Output.ChartOf(Cut.Faces[Piece], Coarse));
		}
	}

	// Faces the repair dropped, emitted as they are; corners follow the neighbour across a shared edge so a seam sliver
	// stays on its neighbour's side
	{
		// A vertex only dropped faces use reads the uv of a corner it shares one with
		std::vector<char> HasUv(NumInputVerts, 0);
		for (int32 Vert = 0; Vert < NumInputVerts; ++Vert)
		{
			HasUv[Vert] = Weld.WeldedOf[Vert] >= 0 ? 1 : 0;
		}

		for (bool bSpread = true; bSpread;)
		{
			bSpread = false;
			for (const int32 InputFace : Dropped)
			{
				int32 Known = -1;
				for (int32 Corner = 0; Corner < 3 && Known < 0; ++Corner)
				{
					Known = HasUv[InputF(InputFace, Corner)] ? InputF(InputFace, Corner) : -1;
				}

				for (int32 Corner = 0; Corner < 3 && Known >= 0; ++Corner)
				{
					const int32 Vert = InputF(InputFace, Corner);
					if (!HasUv[Vert])
					{
						Out.Transfer.VertexUVs[Vert] = Out.Transfer.VertexUVs[Known];
						HasUv[Vert] = 1;
						bSpread = true;
					}
				}
			}
		}

		std::vector<char> Claimed(NumInputVerts, 0);
		for (int32 Vert = 0; Vert < NumInputVerts; ++Vert)
		{
			Claimed[Vert] = Weld.WeldedOf[Vert] >= 0 ? 1 : 0;
		}

		std::unordered_map<uint64, FEdgeCorners> CornersOfEdge;
		for (int32 Face = 0; Face < Out.Transfer.Indices.Num() / 3; ++Face)
		{
			RegisterOutputEdges(Out, Face, CornersOfEdge);
		}

		std::vector<int32> Pending = Dropped;
		std::vector<int32> Deferred;
		bool bFallback = false;
		while (!Pending.empty())
		{
			Deferred.clear();
			for (const int32 InputFace : Pending)
			{
				int32 Corners[3] = {INDEX_NONE, INDEX_NONE, INDEX_NONE};
				if (!ResolveFromNeighbours(InputF, InputRest, InputFace, CornersOfEdge, Corners) && !bFallback)
				{
					Deferred.push_back(InputFace);
					continue;
				}

				// A corner no neighbour shares reads the uv of the nearest resolved corner, its collapsed partner
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					if (Corners[Corner] != INDEX_NONE)
					{
						continue;
					}

					const int32 Vert = InputF(InputFace, Corner);
					int32 Partner = INDEX_NONE;
					double PartnerDist = std::numeric_limits<double>::max();
					for (int32 Other = 0; Other < 3; ++Other)
					{
						const double Dist = (InputRest.row(Vert) - InputRest.row(InputF(InputFace, Other))).norm();
						if (Corners[Other] != INDEX_NONE && Dist < PartnerDist)
						{
							Partner = Corners[Other];
							PartnerDist = Dist;
						}
					}

					// The input vertex itself, given the partner's uv if no face has claimed it yet
					if (Partner != INDEX_NONE && !Claimed[Vert])
					{
						Out.Transfer.VertexUVs[Vert] = Out.Transfer.VertexUVs[Partner];
					}

					Claimed[Vert] = 1;
					const bool bOwnUv = Partner == INDEX_NONE || Out.Transfer.VertexUVs[Vert] == Out.Transfer.VertexUVs[Partner];
					Corners[Corner] = bOwnUv ? Vert : Output.CopyWithUv(Vert, Out.Transfer.VertexUVs[Partner]);
				}

				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					Out.Transfer.Indices.Add(Corners[Corner]);
					Claimed[InputF(InputFace, Corner)] = Corners[Corner] == InputF(InputFace, Corner) ? 1 : Claimed[InputF(InputFace, Corner)];
				}

				const int32 Vert0 = InputF(InputFace, 0);
				const int32 Host = Weld.WeldedOf[Vert0] >= 0 ? Assigner.Host[Weld.WeldedOf[Vert0]] : -1;
				Out.Transfer.FaceChartIndices.Add(Host >= 0 ? Coarse.Chart(Coarse.F(Host, 0)) : 0);
				RegisterOutputEdges(Out, Out.Transfer.Indices.Num() / 3 - 1, CornersOfEdge);
			}

			// No neighbour anywhere for what is left: those go on their own vertices
			bFallback = Deferred.size() == Pending.size();
			Pending.swap(Deferred);
		}
	}

	const int32 NumOutVerts = Out.Transfer.Positions.Num();
	JOULE_LOG(Display, Transfer, "Output: the input's %d faces, %d torn by seams into %d piece(s), %d the projection's repair dropped kept as they were; %d seam vertex copies, %d inserted",
		NumInputTris, NumSplitFaces, Out.Transfer.Indices.Num() / 3 - NumInputTris + NumSplitFaces, static_cast<int32>(Dropped.size()),
		Output.NumCopies, Output.NumInserted);

	{
		constexpr float FloatMax = std::numeric_limits<float>::max();
		FVector2f Lo(FloatMax, FloatMax);
		FVector2f Hi(-FloatMax, -FloatMax);
		for (const FVector2f& Uv : Out.Transfer.VertexUVs)
		{
			Lo = FVector2f(FMath::Min(Lo.X, Uv.X), FMath::Min(Lo.Y, Uv.Y));
			Hi = FVector2f(FMath::Max(Hi.X, Uv.X), FMath::Max(Hi.Y, Uv.Y));
		}

		const float Extent = FMath::Max(FMath::Max(Hi.X - Lo.X, Hi.Y - Lo.Y), GNppMinAtlasExtent);
		for (FVector2f& Uv : Out.Transfer.VertexUVs)
		{
			Uv = (Uv - Lo) / Extent;
		}
		for (FVector2f& Uv : Out.Source.UVs)
		{
			Uv = (Uv - Lo) / Extent;
		}

		Out.Transfer.ChartPackTransforms.SetNumUninitialized(NumCharts);
		for (int32 Chart = 0; Chart < NumCharts; ++Chart)
		{
			Out.Transfer.ChartPackTransforms[Chart] = FVector3f(1.0f / Extent, -Lo.X / Extent, -Lo.Y / Extent);
		}
	}

	JOULE_LOG(Display, Transfer, "%d verts, %d tris, %d chart(s), field gap %.1f / %.1f / %.1f cm: %.2fs", NumOutVerts, Out.Transfer.Indices.Num() / 3, NumCharts,
		Out.Summary.TransferFieldGapCm[0], Out.Summary.TransferFieldGapCm[1], Out.Summary.TransferFieldGapCm[2], FPlatformTime::Seconds() - TimeStart);
	JOULE_LOG(Display, Transfer, "Timing: weld %.3f | seam graph %.3f | bvh %.3f | components %.3f | senses %.3f | cut %.3f (work init %.3f, insert %.3f, walk %.3f, retriangulate %.3f, sectors %.3f) | uv %.3f | output %.3f",
		SecWeld, SecSeams, SecBvh, SecMatch, SecSenses, TimeCut - TimeStart - SecWeld - SecSeams - SecBvh - SecMatch - SecSenses,
		Build.SecInit, Build.SecInsert, Build.SecWalk, Build.SecRetriangulate, Build.SecSectors, TimeUv - TimeCut,
		FPlatformTime::Seconds() - TimeUv);

	if (bValidate)
	{
		double InvertedAreaFraction = 0.0;
		const int32 NumInverted = CountInvertedFaces(Cut, Assigner.Uv, TriSense, InvertedAreaFraction);

		Out.Validation.bValidated = true;
		Out.Validation.bPreInjective = Coarse.bPreInjective;
		Out.Validation.bPostInjective = NumInverted == 0;

		JOULE_LOG(Display, Validate, "Pre-transfer injective=%d  post-transfer inverted tris %d (%.5f%% of atlas area)",
			Coarse.bPreInjective ? 1 : 0, NumInverted, 100.0 * InvertedAreaFraction);
	}
}
