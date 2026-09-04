// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULE/Optimizer.h"

#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Core/Obj.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Pipeline.h"
#include "JOULECore/Internal/JOULE/Projection/Projection.h"
#include "JOULECore/Internal/JOULE/Solve/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Topology/Edge.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProjectNPP.h"
#include "JOULECore/Internal/JOULE/Viz/JouleVizCaptureSink.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULECore/Internal/JOULE/Voxel/Dilation.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"
#include "JOULECore/Internal/JOULE/Voxel/JouleField.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Viz/JouleVizCapture.h"

#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <algorithm>
#include <string>
#include <vector>

static constexpr int64 GBinElemBytes = 4;
static constexpr int64 GTransferBinArrays = 4;
static constexpr int64 GBytesPerMiB = 1024 * 1024;
static constexpr double GMsPerSecond = 1000.0;
static constexpr double GFieldTinyArea = 1e-12;
static constexpr float GFieldUvSlack = 1e-4f;

struct FBakeChart
{
	/** The final chart mesh to bake (uses Mesh.V) */
	JOULE::FMesh* Mesh = nullptr;

	/** Atlas chart index the viz stream named this chart, or -1 when it was never registered */
	int32 Chart = -1;

	/** Topology id that atlas chart event was keyed on (meaningless when Chart < 0) */
	int32 Topo = -1;
};

static JOULE::FMesh ToInternalMesh(const JOULE::FJOULEMesh& In)
{
	JOULE::FMesh Mesh;

	const int32 NumVerts = In.Vertices.Num();
	const int32 NumTris = In.Indices.Num() / 3;

	Mesh.VRest.resize(NumVerts, 3);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		Mesh.VRest.row(Vert) << In.Vertices[Vert].X, In.Vertices[Vert].Y, In.Vertices[Vert].Z;
	}

	Mesh.F.resize(NumTris, 3);
	for (int32 Tri = 0; Tri < NumTris; ++Tri)
	{
		Mesh.F.row(Tri) << In.Indices[3 * Tri], In.Indices[3 * Tri + 1], In.Indices[3 * Tri + 2];
	}

	Mesh.V = JOULE::MatX::Zero(NumVerts, 2);
	Mesh.Origin.resize(NumVerts);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		Mesh.Origin(Vert) = Vert;
	}

	Mesh.ComputeFeatures();

	return Mesh;
}

static void NormalizeToUnit(JOULE::FJOULEMesh& Mesh, FVector3d& OutCenter, double& OutInvScale)
{
	OutCenter = FVector3d::ZeroVector;
	OutInvScale = 1.0;

	if (Mesh.Vertices.Num() == 0)
	{
		return;
	}

	FVector3d BoxMin = Mesh.Vertices[0];
	FVector3d BoxMax = BoxMin;
	for (const FVector3d& P : Mesh.Vertices)
	{
		BoxMin = FVector3d::Min(BoxMin, P);
		BoxMax = FVector3d::Max(BoxMax, P);
	}

	OutCenter = 0.5 * (BoxMin + BoxMax);
	const double MaxExtent = (BoxMax - BoxMin).GetMax();
	const double Scale = MaxExtent > 0.0 ? 2.0 / MaxExtent : 1.0;
	OutInvScale = 1.0 / Scale;

	for (FVector3d& P : Mesh.Vertices)
	{
		P = (P - OutCenter) * Scale;
	}
}

static void DenormalizeResult(JOULE::FJOULEResult& Result, const FVector3d& Center, double InvScale)
{
	for (FVector3d& P : Result.Transfer.Positions)
	{
		P = P * InvScale + Center;
	}

	for (FVector3d& P : Result.Source.Positions)
	{
		P = P * InvScale + Center;
	}

	for (JOULE::FJOULEField& Field : Result.Fields)
	{
		Field.PMin  = Field.PMin * InvScale + Center;
		Field.Scale = InvScale > 0.0 ? Field.Scale / InvScale : Field.Scale;
	}
}

static void EmitTransferPart(const JOULE::FBuildContext& Ctx, JOULE::FVizSink* Rec, const char* Part,
                             const TArray<FVector3d>& Pos, const TArray<int32>& Idx, const TArray<FVector2f>& Uv,
                             const TArray<int32>& FaceChart, int32 NumSplit, int32 Injective,
                             const TArray<FVector3f>& PackXf = TArray<FVector3f>())
{
	const int32 NumVerts = Pos.Num();
	const int32 NumTris  = Idx.Num() / 3;

	if (NumVerts == 0 || NumTris == 0 || Uv.Num() != NumVerts)
	{
		JOULE_LOG(Display, Viz, "Transfer '%hs': nothing to stream (verts=%d tris=%d uvs=%d)", Part, NumVerts, NumTris, Uv.Num());
		return;
	}

	int32 MaxChart = 0;
	const bool bHaveChart = (FaceChart.Num() == NumTris);
	if (bHaveChart)
	{
		for (const int32 Chart : FaceChart)
		{
			MaxChart = FMath::Max(MaxChart, Chart);
		}
	}
	const bool bSendChart = bHaveChart && MaxChart > 0;

	const int64 Bytes = GBinElemBytes * GTransferBinArrays
		+ GBinElemBytes * 3 * NumTris
		+ (bSendChart ? GBinElemBytes * NumTris : 0)
		+ GBinElemBytes * 3 * NumVerts
		+ GBinElemBytes * 2 * NumVerts;

	const int64 CapMB = Ctx.Config.Run.VizTransferMaxMB;
	if (CapMB > 0 && Bytes > CapMB * GBytesPerMiB)
	{
		JOULE_LOG(Display, Viz, "Transfer '%hs': SKIPPED -- %.1f MiB exceeds VizTransferMaxMB=%lld (%d verts, %d tris)",
			Part, Bytes / static_cast<double>(GBytesPerMiB), static_cast<int64>(CapMB), NumVerts, NumTris);
		return;
	}

	std::vector<int> IdxOut(static_cast<size_t>(NumTris) * 3);
	for (int32 i = 0; i < 3 * NumTris; ++i)
	{
		IdxOut[i] = Idx[i];
	}

	std::vector<int> ChartOut;
	if (bSendChart)
	{
		ChartOut.resize(static_cast<size_t>(NumTris));
		for (int32 Tri = 0; Tri < NumTris; ++Tri)
		{
			ChartOut[Tri] = FaceChart[Tri];
		}
	}

	std::vector<float> PosOut(static_cast<size_t>(NumVerts) * 3);
	std::vector<float> UvOut(static_cast<size_t>(NumVerts) * 2);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		PosOut[3 * Vert] = static_cast<float>(Pos[Vert].X);
		PosOut[3 * Vert + 1] = static_cast<float>(Pos[Vert].Y);
		PosOut[3 * Vert + 2] = static_cast<float>(Pos[Vert].Z);
		UvOut[2 * Vert] = Uv[Vert].X;
		UvOut[2 * Vert + 1] = Uv[Vert].Y;
	}

	JOULE::Events::FTransferStats Stats;
	Stats.NumVerts = NumVerts;
	Stats.NumTris = NumTris;
	Stats.NumCharts = MaxChart + 1;
	Stats.NumSplit = NumSplit;
	Stats.Inj = Injective;
	Stats.Bin = Rec->NextBinId();
	if (Stats.Bin >= 0)
	{
		Rec->PutBin(Stats.Bin, JOULE::PackMeshBin({&IdxOut, &ChartOut}, {&PosOut, &UvOut}));
	}

	std::vector<float> XfOut;
	XfOut.reserve(3 * PackXf.Num());
	for (const FVector3f& Xf : PackXf)
	{
		XfOut.push_back(Xf.X);
		XfOut.push_back(Xf.Y);
		XfOut.push_back(Xf.Z);
	}

	Rec->Emit(JOULE::Events::Transfer(Part, Rec->NextTopoId(), Stats, XfOut));
	JOULE_LOG(Display, Viz, "Transfer '%hs': %d verts, %d tris, %d charts, %.1f MiB",
		Part, NumVerts, NumTris, Stats.NumCharts, Bytes / static_cast<double>(GBytesPerMiB));
}

static void AtlasCellNormalize(const JOULE::FMesh& Mesh, double& OutScale, JOULE::Vec2& OutMin)
{
	double RestArea = 0.0;
	double UvArea = 0.0;
	for (int32 Tri = 0; Tri < Mesh.F.rows(); ++Tri)
	{
		const Eigen::RowVector3d E1 = Mesh.VRest.row(Mesh.F(Tri, 1)) - Mesh.VRest.row(Mesh.F(Tri, 0));
		const Eigen::RowVector3d E2 = Mesh.VRest.row(Mesh.F(Tri, 2)) - Mesh.VRest.row(Mesh.F(Tri, 0));
		RestArea += 0.5 * E1.cross(E2).norm();

		const JOULE::Vec2 P0 = Mesh.V.row(Mesh.F(Tri, 0));
		const JOULE::Vec2 P1 = Mesh.V.row(Mesh.F(Tri, 1));
		const JOULE::Vec2 P2 = Mesh.V.row(Mesh.F(Tri, 2));
		UvArea += 0.5 * std::abs((P1.x() - P0.x()) * (P2.y() - P0.y()) - (P1.y() - P0.y()) * (P2.x() - P0.x()));
	}

	OutScale = std::sqrt(std::max(RestArea, GFieldTinyArea) / std::max(UvArea, GFieldTinyArea));
	OutMin = (Mesh.V * OutScale).colwise().minCoeff();
}

static JOULE::FJOULEField ExportField(JOULE::FMesh& Mesh, const FVector3f& PackXf, double DilateDistance, double DilateAgreeUV)
{
	JOULE::FJOULEField Out;

	const JOULE::MatX USlot = JOULE::FieldCornerUvSlots(Mesh, Mesh.V);

	const JOULE::FJouleCache& Cache = JOULE::GetCache(Mesh);
	const JOULE::VecXi& LeafDepth   = Cache.Coupling.LeafDepth;
	const JOULE::MatXi& LeafI       = Cache.Coupling.LeafI;
	const JOULE::MatXi& LeafCorner  = Cache.Viz.LeafCorner;

	const int32 LeafCount = static_cast<int32>(LeafDepth.size());
	if (LeafCount == 0 || LeafI.rows() != LeafCount || LeafCorner.rows() != LeafCount || USlot.rows() == 0)
	{
		return Out;
	}

	Out.PMin  = FVector3d(Cache.Coupling.PMin.x(), Cache.Coupling.PMin.y(), Cache.Coupling.PMin.z());
	Out.Scale = Cache.Coupling.Scale;
	Out.Res   = Cache.Res;

	FVector2f RawMin(TNumericLimits<float>::Max(), TNumericLimits<float>::Max());
	FVector2f RawMax(TNumericLimits<float>::Lowest(), TNumericLimits<float>::Lowest());
	FVector2f PackedMin = RawMin;
	FVector2f PackedMax = RawMax;
	int32 OutsideUnit = 0;
	JOULE::FDilationField Source;
	Source.LeafDepth   = LeafDepth;
	Source.LeafI       = LeafI;
	Source.LeafCorner  = LeafCorner;
	Source.CornerValues.resize(USlot.rows(), 2);
	for (int32 Slot = 0; Slot < static_cast<int32>(USlot.rows()); ++Slot)
	{
		const FVector2f Raw(static_cast<float>(USlot(Slot, 0)), static_cast<float>(USlot(Slot, 1)));
		const FVector2f Packed(Raw.X * PackXf.X + PackXf.Y, Raw.Y * PackXf.X + PackXf.Z);

		RawMin    = FVector2f::Min(RawMin, Raw);
		RawMax    = FVector2f::Max(RawMax, Raw);
		PackedMin = FVector2f::Min(PackedMin, Packed);
		PackedMax = FVector2f::Max(PackedMax, Packed);
		if (Packed.GetMin() < -GFieldUvSlack || Packed.GetMax() > 1.0f + GFieldUvSlack)
		{
			++OutsideUnit;
		}

		Source.CornerValues(Slot, 0) = Packed.X;
		Source.CornerValues(Slot, 1) = Packed.Y;
	}

	JOULE::FDilationField Dilated;
	const JOULE::FDilationField* Emitted = &Source;
	if (DilateDistance > 0.0)
	{
		JOULE::FDilationSettings DilationSettings;
		DilationSettings.MaxRadius = JOULE::DilationRadiusForDistance(Source, Out.Scale, Out.Res, DilateDistance);
		DilationSettings.AgreeUV = DilateAgreeUV;

		const int64 FlattenCells = JOULE::DilationFlattenCellCount(Source);
		if (FlattenCells > DilationSettings.MaxFlattenCells)
		{
			JOULE_LOG(Warning, Field, "Field dilate skipped: %d leaves at depth %d..%d flatten to %lld cells, over the %lld budget",
				LeafCount, LeafDepth.minCoeff(), LeafDepth.maxCoeff(), FlattenCells, DilationSettings.MaxFlattenCells);
		}
		else if (DilationSettings.MaxRadius > 0)
		{
			Dilated = JOULE::DilateField(Source, DilationSettings);
			Emitted = &Dilated;

			JOULE_LOG(Display, Field, "Field dilate: radius %d cell(s) for %.4g, %d leaves at depth %d..%d flatten to %lld cells, %d -> %d leaves, %d -> %d corner values",
				DilationSettings.MaxRadius, DilateDistance, LeafCount, LeafDepth.minCoeff(), LeafDepth.maxCoeff(), FlattenCells,
				LeafCount, static_cast<int32>(Dilated.LeafDepth.size()),
				static_cast<int32>(Source.CornerValues.rows()), static_cast<int32>(Dilated.CornerValues.rows()));
		}
	}

	const int32 EmitLeaves = static_cast<int32>(Emitted->LeafDepth.size());
	Out.CornerUVs.SetNumUninitialized(static_cast<int32>(Emitted->CornerValues.rows()));
	for (int32 Slot = 0; Slot < Out.CornerUVs.Num(); ++Slot)
	{
		Out.CornerUVs[Slot] = FVector2f(static_cast<float>(Emitted->CornerValues(Slot, 0)),
			static_cast<float>(Emitted->CornerValues(Slot, 1)));
	}

	Out.Leaves.SetNum(EmitLeaves);
	for (int32 Leaf = 0; Leaf < EmitLeaves; ++Leaf)
	{
		JOULE::FJOULEFieldLeaf& OutLeaf = Out.Leaves[Leaf];
		OutLeaf.Depth = Emitted->LeafDepth(Leaf);
		for (int32 k = 0; k < 3; ++k)
		{
			OutLeaf.Cell[k] = Emitted->LeafI(Leaf, k);
		}
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			OutLeaf.Corners[Corner] = Emitted->LeafCorner(Leaf, Corner);
		}
	}

	Out.Leaves.Sort([](const JOULE::FJOULEFieldLeaf& A, const JOULE::FJOULEFieldLeaf& B)
	{
		return JOULE::FJOULEField::CellKey(A.Depth, A.Cell) < JOULE::FJOULEField::CellKey(B.Depth, B.Cell);
	});

	JOULE_LOG(Display, Field, "Field export: %d slots, %d leaves at depth %d..%d, res %d, box %.3f + %.6g; pack (%.6g, %.6g, %.6g) took uv [%.4f..%.4f][%.4f..%.4f] to [%.4f..%.4f][%.4f..%.4f]",
		Out.CornerUVs.Num(), EmitLeaves, Emitted->LeafDepth.minCoeff(), Emitted->LeafDepth.maxCoeff(), Out.Res,
		Out.PMin.X, Out.Scale,
		PackXf.X, PackXf.Y, PackXf.Z,
		RawMin.X, RawMax.X, RawMin.Y, RawMax.Y,
		PackedMin.X, PackedMax.X, PackedMin.Y, PackedMax.Y);

	const JOULE::Vec2 VMin = Mesh.V.colwise().minCoeff();
	const JOULE::Vec2 VMax = Mesh.V.colwise().maxCoeff();
	const FVector2f SurfMin(static_cast<float>(VMin.x()) * PackXf.X + PackXf.Y, static_cast<float>(VMin.y()) * PackXf.X + PackXf.Z);
	const FVector2f SurfMax(static_cast<float>(VMax.x()) * PackXf.X + PackXf.Y, static_cast<float>(VMax.y()) * PackXf.X + PackXf.Z);
	const bool bSurfaceInAtlas = SurfMin.GetMin() >= -GFieldUvSlack && SurfMax.GetMax() <= 1.0f + GFieldUvSlack;
	if (bSurfaceInAtlas)
	{
		JOULE_LOG(Display, Field, "Field surface: uv [%.4f..%.4f][%.4f..%.4f] packs to [%.4f..%.4f][%.4f..%.4f], inside the atlas",
			VMin.x(), VMax.x(), VMin.y(), VMax.y(),
			SurfMin.X, SurfMax.X, SurfMin.Y, SurfMax.Y);
	}
	else
	{
		JOULE_LOG(Warning, Field, "Field surface: uv [%.4f..%.4f][%.4f..%.4f] packs to [%.4f..%.4f][%.4f..%.4f], OUTSIDE the atlas -- the field will not line up with the mesh",
			VMin.x(), VMax.x(), VMin.y(), VMax.y(),
			SurfMin.X, SurfMax.X, SurfMin.Y, SurfMax.Y);
	}

	if (OutsideUnit > 0)
	{
		const int32 SolvedSlots = static_cast<int32>(USlot.rows());
		const double Share = 100.0 * OutsideUnit / static_cast<double>(SolvedSlots);
		JOULE_LOG(Display, Field, "Field export: %d of %d corner UVs (%.1f%%) outside [0,1], packed [%.4f..%.4f][%.4f..%.4f]%hs",
			OutsideUnit, SolvedSlots, Share,
			PackedMin.X, PackedMax.X, PackedMin.Y, PackedMax.Y,
			Share > 50.0 ? " -- over half, so the pack transform is suspect" : "");
	}

	return Out;
}

static void FillSummary(const JOULE::FBuildContext& Ctx, const JOULE::FMesh& Mesh, JOULE::FCutPipelineResult& Res, JOULE::FJOULEResult& Result)
{
	const JOULE::FCutTrace& Trace = Res.Trace;
	Result.Summary.Joule.Reserve(static_cast<int32>(Trace.Joule.size()));
	for (double V : Trace.Joule)
	{
		Result.Summary.Joule.Add(V);
	}

	Result.Summary.NumSlits = static_cast<int32>(Trace.Slits.size());

	Result.Summary.Comps.Reserve(static_cast<int32>(Trace.Comps.size()));
	for (int32 Count : Trace.Comps)
	{
		Result.Summary.Comps.Add(Count);
	}

	Result.Summary.bInjective = Mesh.CheckInversion();
	Result.Summary.bManifold  = JOULE::IsManifoldBoundary(Mesh);

	for (JOULE::FMesh& Chart : Res.ChartMeshes)
	{
		Result.Summary.Charts.Add(JOULE::FJOULEResult::FChartStat{ Chart.NumVerts(), JOULE::Distortion(Ctx, Chart, Chart.V),
			JOULE::SD::Distortion(Chart, Chart.V), Chart.CheckInversion() });
	}
}

static std::vector<JOULE::FMesh*> FinalCharts(JOULE::FMesh& Mesh, JOULE::FCutPipelineResult& Res)
{
	std::vector<JOULE::FMesh*> Finals;
	if (Res.ChartMeshes.empty())
	{
		Finals.push_back(&Mesh);
	}
	else
	{
		for (JOULE::FMesh& Chart : Res.ChartMeshes)
		{
			Finals.push_back(&Chart);
		}
	}

	return Finals;
}

static std::vector<FBakeChart> BakeCharts(JOULE::FMesh& Main, JOULE::FCutPipelineResult& Res, const std::vector<JOULE::FMesh*>& Finals)
{
	std::vector<FBakeChart> Out;

	if (Res.AtlasCharts.empty())
	{
		for (JOULE::FMesh* Final : Finals)
		{
			Out.push_back(FBakeChart{Final, -1, -1});
		}

		return Out;
	}

	for (int32 Chart = 0; Chart < static_cast<int32>(Res.AtlasCharts.size()); ++Chart)
	{
		const JOULE::FAtlasChartRef& Ref = Res.AtlasCharts[Chart];
		if (Ref.Src >= static_cast<int32>(Res.Islands.size()))
		{
			JOULE_LOG(Warning, Proj, "Atlas chart %d names island %d of %zu -- skipping its projection bake",
				Chart, Ref.Src, Res.Islands.size());
			continue;
		}

		Out.push_back(FBakeChart{Ref.Src < 0 ? &Main : &Res.Islands[Ref.Src].Mesh, Chart, Ref.Topo});
	}

	return Out;
}

static void BakeProjections(const JOULE::FBuildContext& Ctx, JOULE::FVizSink* Rec, JOULE::FMesh& Mesh,
                            JOULE::FCutPipelineResult& Res, const std::vector<JOULE::FMesh*>& Finals)
{
	for (FBakeChart& Target : BakeCharts(Mesh, Res, Finals))
	{
		const JOULE::FProjectionAssets Assets = JOULE::BakeProjection(Ctx, *Target.Mesh);
		if (!Assets.bBaked)
		{
			continue;
		}

		JOULE_LOG(Display, Proj, "Chart %d: baked read-fit U' + %zu inline-sdf cell methods", Target.Chart,
			Assets.CellVf.size());

		if (Rec && Target.Chart >= 0)
		{
			const int32 Bin = Rec->NextBinId();
			if (Bin >= 0)
			{
				Rec->PutBin(Bin, JOULE::PackProjectionBin(Assets));
			}

			Rec->Emit(JOULE::Events::ProjAssets(Target.Chart, Target.Topo, Assets.Res, Assets.Scale, Assets.PMin,
			                                    static_cast<int32>(Assets.UPrime.rows()), Assets.CellPMin, Assets.CellScale,
			                                    Assets.CellNx, Assets.CellNy, Assets.CellNz, Bin));
		}
	}
}

static FVector3f ComposeAtlasCellPack(const JOULE::FCutPipelineResult& Res, const JOULE::FMesh& Chart, int32 Index, const FVector3f& PackXf)
{
	const JOULE::Vec2 AtlasMin = Res.AtlasV.colwise().minCoeff();
	const JOULE::Vec2 AtlasMax = Res.AtlasV.colwise().maxCoeff();
	const JOULE::Vec2 VMin = Chart.V.colwise().minCoeff();
	const JOULE::Vec2 VMax = Chart.V.colwise().maxCoeff();

	const JOULE::Vec2 AtlasExtent = AtlasMax - AtlasMin;
	const JOULE::Vec2 VExtent = VMax - VMin;

	// One scale for both axes, so read it off the wider one and let the log expose disagreement
	const bool bWiderInX = VExtent.x() >= VExtent.y();
	const double CellScale = bWiderInX
		? AtlasExtent.x() / std::max(VExtent.x(), GFieldTinyArea)
		: AtlasExtent.y() / std::max(VExtent.y(), GFieldTinyArea);

	const JOULE::Vec2 CellOffset = AtlasMin - VMin * CellScale;
	const double ToUnit = PackXf.X;

	const FVector3f Composed(static_cast<float>(CellScale * ToUnit),
		static_cast<float>(CellOffset.x() * ToUnit) + PackXf.Y,
		static_cast<float>(CellOffset.y() * ToUnit) + PackXf.Z);

	// The area formula PackAtlas used, for comparison only: a gap between the two IS the drift
	double FormulaScale = 1.0;
	JOULE::Vec2 FormulaMin = JOULE::Vec2::Zero();
	AtlasCellNormalize(Chart, FormulaScale, FormulaMin);

	JOULE_LOG(Display, Field, "Field %d atlas cell: measured scale %.6g offset %.6g %.6g (per axis %.6g / %.6g), area formula would give %.6g (x%.4f) -> composed pack (%.6g, %.6g, %.6g)",
		Index, CellScale, CellOffset.x(), CellOffset.y(),
		AtlasExtent.x() / std::max(VExtent.x(), GFieldTinyArea),
		AtlasExtent.y() / std::max(VExtent.y(), GFieldTinyArea),
		FormulaScale, FormulaScale / std::max(CellScale, GFieldTinyArea),
		Composed.X, Composed.Y, Composed.Z);

	return Composed;
}

static void LogFieldVsTransfer(const JOULE::FJOULEResult& Result, const JOULE::FMesh& Chart, int32 Index, const FVector3f& PackXf)
{
	if (Result.Source.UVs.Num() == 0)
	{
		return;
	}

	FVector2f SrcMin(TNumericLimits<float>::Max(), TNumericLimits<float>::Max());
	FVector2f SrcMax(TNumericLimits<float>::Lowest(), TNumericLimits<float>::Lowest());
	for (const FVector2f& Uv : Result.Source.UVs)
	{
		SrcMin = FVector2f::Min(SrcMin, Uv);
		SrcMax = FVector2f::Max(SrcMax, Uv);
	}

	const JOULE::Vec2 VMin = Chart.V.colwise().minCoeff();
	const JOULE::Vec2 VMax = Chart.V.colwise().maxCoeff();
	const FVector2f FieldMin(static_cast<float>(VMin.x()) * PackXf.X + PackXf.Y, static_cast<float>(VMin.y()) * PackXf.X + PackXf.Z);
	const FVector2f FieldMax(static_cast<float>(VMax.x()) * PackXf.X + PackXf.Y, static_cast<float>(VMax.y()) * PackXf.X + PackXf.Z);

	JOULE_LOG(Display, Field, "Field %d vs transfer: mesh uvs span [%.4f..%.4f][%.4f..%.4f], field packs the same surface to [%.4f..%.4f][%.4f..%.4f] (extent ratio %.4f x %.4f)",
		Index, SrcMin.X, SrcMax.X, SrcMin.Y, SrcMax.Y,
		FieldMin.X, FieldMax.X, FieldMin.Y, FieldMax.Y,
		(FieldMax.X - FieldMin.X) / FMath::Max(SrcMax.X - SrcMin.X, GFieldUvSlack),
		(FieldMax.Y - FieldMin.Y) / FMath::Max(SrcMax.Y - SrcMin.Y, GFieldUvSlack));
}

static void ExportFields(const JOULE::FBuildContext& Ctx, const JOULE::FCutPipelineResult& Res, const std::vector<JOULE::FMesh*>& Finals,
                         double InvScale, JOULE::FJOULEResult& Result)
{
	const bool bAtlasPacked = Res.AtlasV.rows() > 0;

	const double DenormScale = InvScale > 0.0 ? InvScale : 1.0;
	const double DilateDistance = Ctx.Config.Field.bDilate ? Ctx.Config.Field.DilateDistance / DenormScale : 0.0;

	Result.Fields.Reserve(static_cast<int32>(Finals.size()));
	for (int32 i = 0; i < static_cast<int32>(Finals.size()); ++i)
	{
		if (!Result.Transfer.ChartPackTransforms.IsValidIndex(i))
		{
			JOULE_LOG(Warning, Field, "Field %d has no pack transform (%d of %zu charts packed), skipping field export",
				i, Result.Transfer.ChartPackTransforms.Num(), Finals.size());
			break;
		}

		FVector3f PackXf = Result.Transfer.ChartPackTransforms[i];
		if (bAtlasPacked)
		{
			PackXf = ComposeAtlasCellPack(Res, *Finals[i], i, PackXf);
		}

		LogFieldVsTransfer(Result, *Finals[i], i, PackXf);
		Result.Fields.Add(ExportField(*Finals[i], PackXf, DilateDistance, Ctx.Config.Field.DilateUVWeldTolerance));
	}

	for (int32 i = 0; i < Result.Fields.Num(); ++i)
	{
		JOULE_LOG(Display, Field, "Chart %d field: %d leaves, %d corner values", i, Result.Fields[i].Leaves.Num(),
			Result.Fields[i].CornerUVs.Num());
	}
}

static void EmitVizTransfer(const JOULE::FBuildContext& Ctx, JOULE::FVizSink* Rec, JOULE::FDeferDoneSink& DeferDone,
                            const JOULE::FJOULEMesh& InputMesh, const JOULE::FJOULEResult& Result)
{
	const int32 PreInjective  = Result.Validation.bValidated ? (Result.Validation.bPreInjective ? 1 : 0) : -1;
	const int32 PostInjective = Result.Validation.bValidated ? (Result.Validation.bPostInjective ? 1 : 0) : -1;

	EmitTransferPart(Ctx, Rec, "coarse", Result.Source.Positions, Result.Source.Indices, Result.Source.UVs,
		TArray<int32>(), /*NumSplit*/ -1, PreInjective);
	EmitTransferPart(Ctx, Rec, "fine", Result.Transfer.Positions, Result.Transfer.Indices, Result.Transfer.VertexUVs,
		Result.Transfer.FaceChartIndices, Result.Transfer.Positions.Num() - InputMesh.Vertices.Num(), PostInjective,
		Result.Transfer.ChartPackTransforms);

	Rec->Emit(DeferDone.HeldDone.empty()
		? JOULE::Events::Done(Result.Summary.NumSlits, Result.Summary.Joule.IsEmpty() ? 0.0 : Result.Summary.Joule.Last(),
			Result.Summary.TotalMs / GMsPerSecond)
		: std::move(DeferDone.HeldDone));
}

JOULE::FJOULEResult JOULE::JOULEOptimize(const FJOULEMesh& InputMesh, const FJOULEConfig& Config)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::Optimize);
	FJOULEResult Result;

	const FBuildContext Ctx(Config);

	FJOULEMesh NormalizedMesh = InputMesh;
	FVector3d Center   = FVector3d::ZeroVector;
	double    InvScale = 1.0;
	NormalizeToUnit(NormalizedMesh, Center, InvScale);
	FMesh Mesh = ToInternalMesh(NormalizedMesh);

	TSharedPtr<FJouleVizCaptureSink> Sink;
	FVizSink* Rec = nullptr;
	if (Config.Run.bRecordViz)
	{
		Sink = MakeShared<FJouleVizCaptureSink>();
		Sink->Capture->Label = FString::Printf(TEXT("JOULE res=%d cuts=%d"), Config.Run.Res, Config.Run.MaxCuts);
		Sink->Capture->SourceMesh = InputMesh;
		FJouleVizHistory::Get().Add(Sink->Capture);
		Rec = Sink.Get();
	}

	// The pipeline's own done event is held back until the transfer has streamed
	FDeferDoneSink DeferDone(Rec);
	FVizSink* PipeRec = Rec ? &DeferDone : nullptr;

	const double TimeStart = FPlatformTime::Seconds();
	const FCutPipelineParams Params{Config.Run.Res, Config.Run.MaxCuts,
		Config.Run.GeomIter, Config.Run.ProbeIters, Config.Run.Thres, Config.Run.WScaf};
	FCutPipelineResult Res = RunCutPipeline(Ctx, Mesh, Params, PipeRec);
	const double TimePipeline = FPlatformTime::Seconds();

	FillSummary(Ctx, Mesh, Res, Result);
	const std::vector<FMesh*> Finals = FinalCharts(Mesh, Res);

	BakeProjections(Ctx, Rec, Mesh, Res, Finals);
	const double TimeProjection = FPlatformTime::Seconds();

	BackProjectNPP(Ctx, NormalizedMesh, Mesh, Res, Result, Config.Run.bValidateTransfer, Center, InvScale);
	const double TimeTransfer = FPlatformTime::Seconds();

	ExportFields(Ctx, Res, Finals, InvScale, Result);

	Result.Summary.ReduceMs     = Res.ReduceSeconds * GMsPerSecond;
	Result.Summary.SolveMs      = (TimePipeline - TimeStart) * GMsPerSecond - Result.Summary.ReduceMs;
	Result.Summary.ProjectionMs = (TimeProjection - TimePipeline) * GMsPerSecond;
	Result.Summary.TransferMs   = (TimeTransfer - TimeProjection) * GMsPerSecond;
	Result.Summary.TotalMs      = (TimeTransfer - TimeStart) * GMsPerSecond;

	JOULE_LOG(Display, Time, "Build %.2fs [reduce %.2fs, rec-solve %.2fs, projection %.2fs, transfer %.2fs]",
		Result.Summary.TotalMs / GMsPerSecond, Result.Summary.ReduceMs / GMsPerSecond, Result.Summary.SolveMs / GMsPerSecond,
		Result.Summary.ProjectionMs / GMsPerSecond, Result.Summary.TransferMs / GMsPerSecond);

	if (Rec)
	{
		EmitVizTransfer(Ctx, Rec, DeferDone, InputMesh, Result);
	}

	DenormalizeResult(Result, Center, InvScale);

	return Result;
}
