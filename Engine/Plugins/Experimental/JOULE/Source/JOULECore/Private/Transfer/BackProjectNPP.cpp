// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Transfer/BackProjectNPP.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CoarseSeamGraph.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/ComponentMatch.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CutRetriangulate.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CutWorkMesh.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/InputWeld.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/SeamUvAssign.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/SeamWalk.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/SectorSplit.h"
#include "JOULECore/Internal/JOULE/Transfer/TriBVH.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"

#include <algorithm>
#include <array>
#include <limits>
#include <unordered_map>
#include <vector>

static constexpr float GNppMinAtlasExtent = 1e-12f;
static constexpr double GNppTipExtensionMaxRatio = 2.0;
static constexpr int32 GNppFailureLogMax = 12;
static constexpr int32 GNppSenseSamplesPerComponent = 4096;

struct FNppCoarseAssembly
{
	/** Rest positions */
	JOULE::MatX Rest;

	/** Solved UVs */
	JOULE::MatX Uv;

	/** Faces */
	JOULE::MatXi F;

	/** Per vertex: chart id */
	JOULE::VecXi Chart;

	/** Whether the coarse map itself is free of inverted faces */
	bool bPreInjective = true;

	/** Which of the three cases it is, for the log */
	const char* Label = "";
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

static FNppCoarseAssembly AssembleCoarse(const JOULE::FMesh& Final, const JOULE::FCutPipelineResult& Res)
{
	FNppCoarseAssembly Out;

	const bool bHaveAtlas = Res.AtlasRest.rows() > 0 && Res.AtlasV.rows() == Res.AtlasRest.rows() && Res.AtlasF.rows() > 0;
	if (bHaveAtlas)
	{
		Out.Rest = Res.AtlasRest;
		Out.Uv = Res.AtlasV;
		Out.F = Res.AtlasF;
		if (Res.AtlasChart.rows() == Res.AtlasV.rows())
		{
			Out.Chart = Res.AtlasChart;
		}
		else
		{
			Out.Chart = JOULE::VecXi::Zero(Res.AtlasV.rows());
		}
		Out.Label = "atlas";

		JOULE::FMesh Atlas;
		Atlas.VRest = Res.AtlasRest;
		Atlas.V = Res.AtlasV;
		Atlas.F = Res.AtlasF;
		Out.bPreInjective = Atlas.CheckInversion();
		return Out;
	}

	if (Res.ChartMeshes.empty())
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
	for (const JOULE::FMesh& Chart : Res.ChartMeshes)
	{
		NumVerts += Chart.NumVerts();
		NumFaces += Chart.NumFaces();
	}

	Out.Rest.resize(NumVerts, 3);
	Out.Uv.resize(NumVerts, 2);
	Out.F.resize(NumFaces, 3);
	Out.Chart.resize(NumVerts);

	int32 VertBase = 0;
	int32 FaceBase = 0;
	for (int32 ChartIdx = 0; ChartIdx < static_cast<int32>(Res.ChartMeshes.size()); ++ChartIdx)
	{
		const JOULE::FMesh& Chart = Res.ChartMeshes[ChartIdx];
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

static void FillSource(const FNppCoarseAssembly& Coarse, JOULE::FJOULEResult& Out)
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
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		Out.Source.Indices[3 * Tri] = Coarse.F(Tri, 0);
		Out.Source.Indices[3 * Tri + 1] = Coarse.F(Tri, 1);
		Out.Source.Indices[3 * Tri + 2] = Coarse.F(Tri, 2);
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

static std::vector<std::array<JOULE::Vec3, 2>> GatherSourceBoundary(const JOULE::FMesh& Final, const JOULE::FCutPipelineResult& Res)
{
	if (!Final.Field.SourceBoundaryEdges.empty())
	{
		return Final.Field.SourceBoundaryEdges;
	}
	for (const JOULE::FMesh& Chart : Res.ChartMeshes)
	{
		if (!Chart.Field.SourceBoundaryEdges.empty())
		{
			return Chart.Field.SourceBoundaryEdges;
		}
	}
	for (const JOULE::FHoistIsland& Island : Res.Islands)
	{
		if (!Island.Mesh.Field.SourceBoundaryEdges.empty())
		{
			return Island.Mesh.Field.SourceBoundaryEdges;
		}
	}

	return {};
}

static int32 FineComponentForPosition(const JOULE::FCoarseSeamGraph& Seams, const JOULE::FComponentMatch& Match, int32 Pos)
{
	if (Seams.VertsAt[Pos].empty() || Match.Fine.Num == 1)
	{
		return -1;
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

void JOULE::BackProjectNPP(const FBuildContext& Ctx, const FJOULEMesh& Orig, const FMesh& Final,
                           const FCutPipelineResult& Res, FJOULEResult& Out, bool bValidate,
                           const FVector3d& DenormCenter, double DenormInvScale)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::BackProjectNPP);
	const double TimeStart = FPlatformTime::Seconds();

	const FNppCoarseAssembly Coarse = AssembleCoarse(Final, Res);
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
	const bool bWelded = Weld.NumExactWelds + Weld.NumCrackWelds + Weld.NumDroppedFaces > 0;
	if (bWelded)
	{
		JOULE_LOG(Display, Transfer, "Input weld: %d exact + %d crack welds, %d degenerate faces dropped: %d -> %d verts, %d -> %d tris",
			Weld.NumExactWelds, Weld.NumCrackWelds, Weld.NumDroppedFaces, NumInputVerts, static_cast<int32>(Weld.Rest.rows()),
			NumInputTris, static_cast<int32>(Weld.F.rows()));
	}
	const MatX& FineRest = bWelded ? Weld.Rest : InputRest;
	const MatXi& FineF = bWelded ? Weld.F : InputF;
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

	const std::vector<std::array<Vec3, 2>> SourceBoundary = GatherSourceBoundary(Final, Res);

	FCoarseSeamGraph Seams;
	Seams.Build(Coarse.Rest, Coarse.F, Coarse.Uv, &SourceBoundary);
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

	FComponentMatch Match;
	Match.BuildComponents(NumFineVerts, FineF, static_cast<int32>(Coarse.Rest.rows()), Coarse.F);
	const bool bNeedFineBvh = NumCoarseSegments > 0 || Match.Fine.Num > 1;
	FTriBVH FineBvh;
	if (bNeedFineBvh)
	{
		FineBvh.Build(FineRest, FineF);
	}
	const double SecBvh = FPlatformTime::Seconds() - PhaseMark;
	PhaseMark = FPlatformTime::Seconds();

	Match.Build(Coarse.Rest, Coarse.F, bNeedFineBvh ? &FineBvh : nullptr);
	const double SecMatch = FPlatformTime::Seconds() - PhaseMark;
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

	const double TimeUv = FPlatformTime::Seconds();
	const FSeamCutMesh& Cut = Build.Cut;
	const int32 NumCutVerts = static_cast<int32>(Cut.Pos.size());
	const int32 NumOutFaces = static_cast<int32>(Cut.Faces.size());

	const int32 NumExtra = NumCutVerts - NumFineVerts;
	const int32 NumOutVerts = NumInputVerts + NumExtra;
	const auto OutVertex = [&Weld, &InputF, bWelded, NumFineVerts, NumInputVerts](int32 CutVert, int32 InputFace)
	{
		if (CutVert >= NumFineVerts)
		{
			return NumInputVerts + (CutVert - NumFineVerts);
		}
		if (!bWelded)
		{
			return CutVert;
		}
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			if (Weld.WeldedOf[InputF(InputFace, Corner)] == CutVert)
			{
				return InputF(InputFace, Corner);
			}
		}
		return Weld.OriginalOf[CutVert];
	};
	const auto InputSource = [&Weld, bWelded](const FVertexSource& Source)
	{
		FVertexSource Mapped = Source;
		if (bWelded)
		{
			for (int32 i = 0; i < 3; ++i)
			{
				if (Mapped.Vertices[i] >= 0)
				{
					Mapped.Vertices[i] = Weld.OriginalOf[Mapped.Vertices[i]];
				}
			}
		}
		return Mapped;
	};

	Out.Transfer.Positions.SetNumUninitialized(NumOutVerts);
	Out.Transfer.VertexUVs.SetNumUninitialized(NumOutVerts);
	Out.Transfer.VertexSources.SetNumUninitialized(NumOutVerts);
	for (int32 Vert = 0; Vert < NumInputVerts; ++Vert)
	{
		const int32 CutVert = bWelded ? Weld.WeldedOf[Vert] : Vert;
		Out.Transfer.Positions[Vert] = FVector3d(InputRest(Vert, 0), InputRest(Vert, 1), InputRest(Vert, 2));
		Out.Transfer.VertexUVs[Vert] = CutVert >= 0 ? FVector2f(static_cast<float>(Assigner.Uv[CutVert](0)), static_cast<float>(Assigner.Uv[CutVert](1))) : FVector2f::ZeroVector;
		Out.Transfer.VertexSources[Vert] = FVertexSource{};
		Out.Transfer.VertexSources[Vert].Vertices[0] = Vert;
	}
	for (int32 Extra = 0; Extra < NumExtra; ++Extra)
	{
		const int32 CutVert = NumFineVerts + Extra;
		const int32 Vert = NumInputVerts + Extra;
		Out.Transfer.Positions[Vert] = FVector3d(Cut.Pos[CutVert](0), Cut.Pos[CutVert](1), Cut.Pos[CutVert](2));
		Out.Transfer.VertexUVs[Vert] = FVector2f(static_cast<float>(Assigner.Uv[CutVert](0)), static_cast<float>(Assigner.Uv[CutVert](1)));
		Out.Transfer.VertexSources[Vert] = InputSource(Cut.Sources[CutVert]);
	}

	Out.Transfer.Indices.SetNumUninitialized(NumOutFaces * 3);
	Out.Transfer.FaceChartIndices.SetNumUninitialized(NumOutFaces);
	int32 NumCharts = 1;
	for (int32 Vert = 0; Vert < static_cast<int32>(Coarse.Chart.size()); ++Vert)
	{
		NumCharts = std::max(NumCharts, Coarse.Chart(Vert) + 1);
	}
	for (int32 Face = 0; Face < NumOutFaces; ++Face)
	{
		const int32 InputFace = bWelded ? Weld.FaceOf[Cut.FaceOrigin[Face]] : Cut.FaceOrigin[Face];
		int32 Chart = 0;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 Vert = Cut.Faces[Face][Corner];
			Out.Transfer.Indices[3 * Face + Corner] = OutVertex(Vert, InputFace);
			const int32 Host = Assigner.Host[Vert];
			if (Host >= 0)
			{
				Chart = Coarse.Chart(Coarse.F(Host, 0));
			}
		}
		Out.Transfer.FaceChartIndices[Face] = Chart;
	}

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

	JOULE_LOG(Display, Transfer, "%d verts, %d tris, %d chart(s): %.2fs", NumOutVerts, NumOutFaces, NumCharts,
		FPlatformTime::Seconds() - TimeStart);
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
