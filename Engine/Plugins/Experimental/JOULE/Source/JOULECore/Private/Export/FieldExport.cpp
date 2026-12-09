// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Export/FieldExport.h"
#include "JOULECore/Internal/JOULE/Chart/SolvedChartSet.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/RunFrame.h"
#include "JOULECore/Internal/JOULE/Export/Dilation.h"
#include "JOULECore/Internal/JOULE/Export/PostProcessField.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/ChartField.h"
#include "JOULECore/Internal/JOULE/Field/FieldEvaluate.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Field/JouleField.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldLattice.h"
#include "JOULECore/Internal/JOULE/Lattice/Prolongation.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"

#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Optimizer.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"
#include "Math/NumericLimits.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

static constexpr float GFieldUvSlack = 1e-4f;
static constexpr double GFieldTinyUvArea = 1e-12;
static constexpr double GFieldCarryInset = 0.01;
static constexpr double GFieldCarryUntouchedRank = -0.5;
static constexpr int32 GFieldMomentMaxSide = 64;

static void AccumulateMoments(JOULE::FJOULEFieldMoments& InOut, const JOULE::Vec3& P, double Weight)
{
	InOut.Area += Weight;
	InOut.Sum[0] += Weight * P.x();
	InOut.Sum[1] += Weight * P.y();
	InOut.Sum[2] += Weight * P.z();
	InOut.Scatter[0] += Weight * P.x() * P.x();
	InOut.Scatter[1] += Weight * P.x() * P.y();
	InOut.Scatter[2] += Weight * P.x() * P.z();
	InOut.Scatter[3] += Weight * P.y() * P.y();
	InOut.Scatter[4] += Weight * P.y() * P.z();
	InOut.Scatter[5] += Weight * P.z() * P.z();
}

static void AccumulateEdgeMoments(JOULE::FJOULEFieldMoments& InOut, const JOULE::Vec3& P, double Weight)
{
	InOut.EdgeLength += Weight;
	InOut.EdgeSum[0] += Weight * P.x();
	InOut.EdgeSum[1] += Weight * P.y();
	InOut.EdgeSum[2] += Weight * P.z();
	InOut.EdgeScatter[0] += Weight * P.x() * P.x();
	InOut.EdgeScatter[1] += Weight * P.x() * P.y();
	InOut.EdgeScatter[2] += Weight * P.x() * P.z();
	InOut.EdgeScatter[3] += Weight * P.y() * P.y();
	InOut.EdgeScatter[4] += Weight * P.y() * P.z();
	InOut.EdgeScatter[5] += Weight * P.z() * P.z();
}

static std::vector<JOULE::FJOULEFieldMoments> BuildLatticeMoments(const JOULE::FMesh& Surface, const JOULE::FFieldLattice& Lattice,
                                                                 const std::vector<std::array<JOULE::Vec3, 2>>& SourceBoundaryEdges)
{
	std::vector<JOULE::FJOULEFieldMoments> Moments(Lattice.NumLeaves);

	const int32 FineDepth = Lattice.DeepestLeaf;
	const double FineCells = static_cast<double>(1 << FineDepth);
	const double ToUnitRoot = Lattice.Scale / Lattice.Res;

	for (int32 Tri = 0; Tri < Surface.NumFaces(); ++Tri)
	{
		const JOULE::Vec3 A = (Surface.VRest.row(Surface.F(Tri, 0)).transpose() - Lattice.PMin) * ToUnitRoot;
		const JOULE::Vec3 B = (Surface.VRest.row(Surface.F(Tri, 1)).transpose() - Lattice.PMin) * ToUnitRoot;
		const JOULE::Vec3 C = (Surface.VRest.row(Surface.F(Tri, 2)).transpose() - Lattice.PMin) * ToUnitRoot;
		const double Area = 0.5 * (B - A).cross(C - A).norm();
		if (Area <= 0.0)
		{
			continue;
		}

		// Enough equal sub-triangles along each edge that none spans a fine cell, so every cell the triangle crosses is hit
		const double Longest = std::max({(B - A).norm(), (C - B).norm(), (A - C).norm()});
		const int32 Side = std::clamp(static_cast<int32>(std::ceil(Longest * FineCells)) + 1, 1, GFieldMomentMaxSide);
		const double Weight = Area / (static_cast<double>(Side) * Side);

		for (int32 i = 0; i < Side; ++i)
		{
			for (int32 j = 0; j < Side - i; ++j)
			{
				// The lower sub-triangle's centroid and, where one exists, the upper one sharing its hypotenuse
				const int32 Halves = i + j < Side - 1 ? 2 : 1;
				for (int32 Half = 0; Half < Halves; ++Half)
				{
					const double Third = Half ? 2.0 / 3.0 : 1.0 / 3.0;
					const JOULE::Vec3 P = A + (B - A) * ((i + Third) / Side) + (C - A) * ((j + Third) / Side);

					const int32 Leaf = Lattice.LeafAtFineCell(FineDepth,
						static_cast<int32>(std::floor(P.x() * FineCells)),
						static_cast<int32>(std::floor(P.y() * FineCells)),
						static_cast<int32>(std::floor(P.z() * FineCells)));
					if (Leaf >= 0)
					{
						AccumulateMoments(Moments[Leaf], P, Weight);
					}
				}
			}
		}
	}

	// The open edges of the coarse mesh before any cut, so a chart seam never reads as the geometry ending
	for (const std::array<JOULE::Vec3, 2>& Edge : SourceBoundaryEdges)
	{
		const JOULE::Vec3 A = (Edge[0] - Lattice.PMin) * ToUnitRoot;
		const JOULE::Vec3 B = (Edge[1] - Lattice.PMin) * ToUnitRoot;
		const double Length = (B - A).norm();
		if (Length <= 0.0)
		{
			continue;
		}

		const int32 Segments = std::clamp(static_cast<int32>(std::ceil(Length * FineCells)) + 1, 1, GFieldMomentMaxSide);
		const double Weight = Length / Segments;

		for (int32 i = 0; i < Segments; ++i)
		{
			const JOULE::Vec3 P = A + (B - A) * ((i + 0.5) / Segments);

			const int32 Leaf = Lattice.LeafAtFineCell(FineDepth,
				static_cast<int32>(std::floor(P.x() * FineCells)),
				static_cast<int32>(std::floor(P.y() * FineCells)),
				static_cast<int32>(std::floor(P.z() * FineCells)));
			if (Leaf >= 0)
			{
				AccumulateEdgeMoments(Moments[Leaf], P, Weight);
			}
		}
	}

	return Moments;
}

static JOULE::FJOULEFieldMoments LeafMoments(const JOULE::FFieldLattice& Lattice, const std::vector<JOULE::FJOULEFieldMoments>& Moments,
                                             int32 Depth, const JOULE::MatXi& LeafI, int32 Leaf)
{
	const auto Found = Lattice.CellLeaf.find(JOULE::FFieldLattice::CellKey(Depth, LeafI(Leaf, 0), LeafI(Leaf, 1), LeafI(Leaf, 2)));

	return Found != Lattice.CellLeaf.end() ? Moments[Found->second] : JOULE::FJOULEFieldMoments();
}

static JOULE::MatXi FieldSurfaceTriangles(const JOULE::FMesh& Surface)
{
	// A triangle without uv area places no projection: a collapsed chart parks every vertex at one uv
	std::vector<int32> Kept;
	for (int32 Tri = 0; Tri < Surface.NumFaces(); ++Tri)
	{
		const JOULE::Vec2 A = Surface.V.row(Surface.F(Tri, 0)).transpose();
		const JOULE::Vec2 B = Surface.V.row(Surface.F(Tri, 1)).transpose();
		const JOULE::Vec2 C = Surface.V.row(Surface.F(Tri, 2)).transpose();
		const double Area = 0.5 * std::abs((B.x() - A.x()) * (C.y() - A.y()) - (B.y() - A.y()) * (C.x() - A.x()));
		if (Area > GFieldTinyUvArea)
		{
			Kept.push_back(Tri);
		}
	}

	JOULE::MatXi Out(static_cast<int32>(Kept.size()), 3);
	for (int32 i = 0; i < static_cast<int32>(Kept.size()); ++i)
	{
		Out.row(i) = Surface.F.row(Kept[i]);
	}

	return Out;
}

static std::vector<char> SurfaceLeafMask(const JOULE::FJouleCache& Cache)
{
	const JOULE::MatXi& LeafCorner = Cache.Coupling.LeafCorner;
	std::map<std::array<int32, 8>, int32> LeafOfCorners;
	for (int32 Leaf = 0; Leaf < LeafCorner.rows(); ++Leaf)
	{
		std::array<int32, 8> Key;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Key[Corner] = LeafCorner(Leaf, Corner);
		}
		LeafOfCorners.emplace(Key, Leaf);
	}

	// A leaf the surface crosses holds quadrature points; the rest is the tree's balancing padding
	std::vector<char> Mask(LeafCorner.rows(), 0);
	for (int32 Elem = 0; Elem < Cache.Binding.NumElems; ++Elem)
	{
		std::array<int32, 8> Key;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Key[Corner] = Cache.Binding.CornerIdx(Elem, Corner);
		}
		const auto Found = LeafOfCorners.find(Key);
		if (Found != LeafOfCorners.end())
		{
			Mask[Found->second] = 1;
		}
	}

	return Mask;
}

static JOULE::FJOULEField ExportField(const JOULE::FBuildContext& Ctx, JOULE::FChart& SurfaceChart,
                                      const std::vector<std::array<JOULE::Vec3, 2>>& SourceBoundaryEdges,
                                      const JOULE::MatX& Carried, const std::vector<char>& Determined,
                                      double DilateDistance, double DilateAgreeUV, bool DilateFillUndetermined)
{
	JOULE::FJOULEField Out;

	JOULE::FMesh& Surface = SurfaceChart.Mesh;
	const JOULE::MatX USlot = JOULE::FieldCornerUvSlots(Ctx, SurfaceChart, Surface.V);
	const JOULE::FJouleCache& Cache = SurfaceChart.Cache(Ctx);
	const JOULE::VecXi& LeafDepth   = Cache.Coupling.LeafDepth;
	const JOULE::MatXi& LeafI       = Cache.Coupling.LeafI;
	const JOULE::MatXi& LeafCorner  = Cache.Coupling.LeafCorner;

	const int32 LeafCount = static_cast<int32>(LeafDepth.size());
	if (LeafCount == 0 || LeafI.rows() != LeafCount || LeafCorner.rows() != LeafCount || USlot.rows() == 0)
	{
		return Out;
	}

	Out.PMin  = FVector3d(Cache.Coupling.PMin.x(), Cache.Coupling.PMin.y(), Cache.Coupling.PMin.z());
	Out.Scale = Cache.Coupling.Scale;
	Out.Res   = Cache.Res;

	FVector2f SlotMin(TNumericLimits<float>::Max(), TNumericLimits<float>::Max());
	FVector2f SlotMax(TNumericLimits<float>::Lowest(), TNumericLimits<float>::Lowest());

	// Only leaves the surface crosses are sources: the balancing padding around them carries no surface, its
	// corners are nobody's, and where several uv regions meet in space no single value there is right, so the
	// dilation grows into that space itself, within the distance and on the side its lineage says
	const std::vector<char> HasSurface = SurfaceLeafMask(Cache);
	std::vector<int32> SourceLeafIds;
	for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
	{
		if (HasSurface[Leaf])
		{
			SourceLeafIds.push_back(Leaf);
		}
	}
	const int32 SourceLeaves = static_cast<int32>(SourceLeafIds.size());
	if (SourceLeaves == 0)
	{
		return Out;
	}

	JOULE::FDilationField Source;
	Source.LeafDepth.resize(SourceLeaves);
	Source.LeafI.resize(SourceLeaves, 3);
	Source.LeafCorner.resize(SourceLeaves, 8);
	for (int32 i = 0; i < SourceLeaves; ++i)
	{
		Source.LeafDepth(i) = LeafDepth(SourceLeafIds[i]);
		Source.LeafI.row(i) = LeafI.row(SourceLeafIds[i]);
		Source.LeafCorner.row(i) = LeafCorner.row(SourceLeafIds[i]);
	}
	// A determined slot is the piece's own value, hanging ones included: the union lattice's prolongation would
	// average its masters across a cut
	Source.CornerValues = USlot;
	for (int32 Slot = 0; Slot < static_cast<int32>(Source.CornerValues.rows()) && Slot < static_cast<int32>(Carried.rows()); ++Slot)
	{
		if (Slot < static_cast<int32>(Determined.size()) && Determined[Slot] && !std::isnan(Carried(Slot, 0)))
		{
			Source.CornerValues.row(Slot) = Carried.row(Slot);
		}
	}
	Source.Origin       = Cache.Coupling.PMin;
	Source.SurfaceV     = Surface.VRest;
	Source.SurfaceUv    = Surface.V;
	Source.SurfaceF     = FieldSurfaceTriangles(Surface);
	if (static_cast<int32>(Determined.size()) == static_cast<int32>(USlot.rows()))
	{
		Source.SlotDetermined = Determined;
	}

	// Every sample inside a source leaf lands on the surface's uv before the dilation grows from it
	if (Ctx.Config.Field.bPostProcess)
	{
		const double PostStart = FPlatformTime::Seconds();
		const JOULE::FPostProcessStats Post = JOULE::PostProcessField(Ctx, SurfaceChart, SourceLeafIds, DilateDistance, Source);
		JOULE_LOG(Display, Field, "Field post-process: %d leaves near a uv boundary, %d samples within the dilation reach, %d sample(s) in %d leaf(s) off the surface's uv -> %d after %d leaf(s) took corners of their own (%d blended to their anchor, corners moved up to %.5f), %.0f ms (gather %.0f, first pass %.0f, private %.0f)",
			Post.Leaves, Post.Samples, Post.OutsideBefore, Post.LeavesBefore,
			Post.OutsideAfter, Post.LeavesBoxed, Post.LeavesBlended, Post.PrivateMoveMax, (FPlatformTime::Seconds() - PostStart) * 1000.0, Post.GatherMs, Post.PassMs, Post.PrivateMs);
	}

	for (int32 Slot = 0; Slot < static_cast<int32>(Source.CornerValues.rows()); ++Slot)
	{
		const FVector2f Uv(static_cast<float>(Source.CornerValues(Slot, 0)), static_cast<float>(Source.CornerValues(Slot, 1)));

		SlotMin = FVector2f::Min(SlotMin, Uv);
		SlotMax = FVector2f::Max(SlotMax, Uv);
	}

	// The dilation's frame: the lattice root doubled about its centre until the ring around it holds the radius, so
	// grown cells can reach past the surface's bounds; a lattice cell keeps its size one level down per doubling
	const JOULE::VecXi LatticeDepth = Source.LeafDepth;
	const JOULE::MatXi LatticeI = Source.LeafI;
	const double LatticeWidth = static_cast<double>(Out.Res) / Out.Scale;
	int32 RootShift = 0;
	while (DilateDistance > 0.0 && 0.5 * LatticeWidth * (std::ldexp(1.0, RootShift) - 1.0) < DilateDistance)
	{
		++RootShift;
	}
	if (RootShift > 0)
	{
		const double Offset = 0.5 * LatticeWidth * (std::ldexp(1.0, RootShift) - 1.0);
		Out.PMin -= FVector3d(Offset, Offset, Offset);
		Out.Res <<= RootShift;
		Source.Origin = JOULE::Vec3(Out.PMin.X, Out.PMin.Y, Out.PMin.Z);
		Source.RootShift = RootShift;
		for (int32 i = 0; i < SourceLeaves; ++i)
		{
			const int32 Depth = Source.LeafDepth(i);
			Source.LeafI.row(i).array() += ((1 << RootShift) - 1) << (Depth - 1);
			Source.LeafDepth(i) = Depth + RootShift;
		}
		JOULE_LOG(Display, Field, "Field frame: lattice root doubled %d time(s) about its centre for a dilation radius of %.4g; box %.4f + %.6g at res %d",
			RootShift, DilateDistance, Out.PMin.X, Out.Scale, Out.Res);
	}

	// Surface geometry per leaf, so the bake can fit a plane per brick; dilation carries a grown leaf's source along
	const JOULE::FFieldLattice& Lattice = SurfaceChart.Lattice(Ctx);
	const std::vector<JOULE::FJOULEFieldMoments> LatticeMoments = BuildLatticeMoments(Surface, Lattice, SourceBoundaryEdges);

	// The fill runs even without growth: the solver's undetermined corners are its unknowns either way
	JOULE::FDilationSettings DilationSettings;
	DilationSettings.Distance = DilateDistance;
	DilationSettings.RootSize = static_cast<double>(Out.Res) / Out.Scale;
	DilationSettings.AgreeUV = DilateAgreeUV;
	DilationSettings.bFillUndetermined = DilateFillUndetermined;

	const double DilateStart = FPlatformTime::Seconds();
	const JOULE::FDilationField Dilated = JOULE::DilateField(Source, DilationSettings);
	const JOULE::FDilationField* Emitted = &Dilated;
	{

		FString PerDepth;
		for (int32 Depth = Source.LeafDepth.minCoeff(); Depth <= Source.LeafDepth.maxCoeff(); ++Depth)
		{
			const int32 Before = static_cast<int32>((Source.LeafDepth.array() == Depth).count());
			const int32 After = static_cast<int32>((Dilated.LeafDepth.array() == Depth).count());
			PerDepth += FString::Printf(TEXT(" d%d %d->%d"), Depth, Before, After);
		}

		JOULE_LOG(Display, Field, "Field dilate: %.4g = %d..%d cell(s) at depth %d..%d, %d -> %d leaves, %d -> %d corner values, %.0f ms (mark %.0f, grow %.0f, solve %.0f, pull %.0f); per depth%ls; %d face(s) refused as cut, %d as unrelated; %d undetermined source slot(s) filled, %d free corner(s) of which %d pinned to the nearest of %d sheet(s), the rest filled in %d cg iteration(s); %d grown cell(s) across a slit given %d corner(s) of their own",
			DilateDistance,
			JOULE::DilationRadiusAtDepth(DilationSettings, Source.LeafDepth.minCoeff()), JOULE::DilationRadiusAtDepth(DilationSettings, Source.LeafDepth.maxCoeff()),
			Source.LeafDepth.minCoeff(), Source.LeafDepth.maxCoeff(),
			SourceLeaves, static_cast<int32>(Dilated.LeafDepth.size()),
			static_cast<int32>(Source.CornerValues.rows()), static_cast<int32>(Dilated.CornerValues.rows()),
			(FPlatformTime::Seconds() - DilateStart) * 1000.0, Dilated.MarkMs, Dilated.GrowMs, Dilated.SolveMs, Dilated.PullMs,
			*PerDepth, Dilated.RefusedCut, Dilated.RefusedUnrelated,
			Dilated.Undetermined, Dilated.Unknowns, Dilated.PullTargets, Dilated.Sheets, Dilated.SolveIterations, Dilated.SplitCells, Dilated.SplitCorners);
	}

	const int32 EmitLeaves = static_cast<int32>(Emitted->LeafDepth.size());
	Out.CornerUVs.SetNumUninitialized(static_cast<int32>(Emitted->CornerValues.rows()));
	for (int32 Slot = 0; Slot < Out.CornerUVs.Num(); ++Slot)
	{
		Out.CornerUVs[Slot] = FVector2f(static_cast<float>(Emitted->CornerValues(Slot, 0)),
			static_cast<float>(Emitted->CornerValues(Slot, 1)));
	}

	double MomentArea = 0.0;
	double MomentEdgeLength = 0.0;
	int32 LeavesWithGeometry = 0;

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

		const int32 SourceLeaf = Emitted->LeafSource.empty() ? Leaf : Emitted->LeafSource[Leaf];
		OutLeaf.Moments = LeafMoments(Lattice, LatticeMoments, LatticeDepth(SourceLeaf), LatticeI, SourceLeaf);

		MomentArea += Leaf < SourceLeaves ? OutLeaf.Moments.Area : 0.0;
		MomentEdgeLength += Leaf < SourceLeaves ? OutLeaf.Moments.EdgeLength : 0.0;
		LeavesWithGeometry += OutLeaf.Moments.Area > 0.0 ? 1 : 0;
	}

	JOULE_LOG(Display, Field, "Field moments: %d of %d leaves carry geometry (%d fitted, the rest carried), area %.6f of the unit root box, %d source boundary edges of length %.6f",
		LeavesWithGeometry, EmitLeaves, SourceLeaves, MomentArea, static_cast<int32>(SourceBoundaryEdges.size()), MomentEdgeLength);

	Out.Leaves.Sort([](const JOULE::FJOULEFieldLeaf& A, const JOULE::FJOULEFieldLeaf& B)
	{
		return JOULE::FJOULEField::CellKey(A.Depth, A.Cell) < JOULE::FJOULEField::CellKey(B.Depth, B.Cell);
	});

	JOULE_LOG(Display, Field, "Field export: %d slots, %d leaves at depth %d..%d, res %d, box %.3f + %.6g; corner uv [%.4f..%.4f][%.4f..%.4f]",
		Out.CornerUVs.Num(), EmitLeaves, Emitted->LeafDepth.minCoeff(), Emitted->LeafDepth.maxCoeff(), Out.Res,
		Out.PMin.X, Out.Scale,
		SlotMin.X, SlotMax.X, SlotMin.Y, SlotMax.Y);

	const JOULE::Vec2 VMin = Surface.V.colwise().minCoeff();
	const JOULE::Vec2 VMax = Surface.V.colwise().maxCoeff();
	const bool bSurfaceInAtlas = VMin.minCoeff() >= -GFieldUvSlack && VMax.maxCoeff() <= 1.0 + GFieldUvSlack;
	if (!bSurfaceInAtlas)
	{
		JOULE_LOG(Warning, Field, "Field surface: uv [%.4f..%.4f][%.4f..%.4f], OUTSIDE the atlas -- the field will not line up with the mesh",
			VMin.x(), VMax.x(), VMin.y(), VMax.y());
	}

	return Out;
}

// The packed coarse surface as a chart: the transfer's source geometry with every piece's decisions unioned onto it
static JOULE::FChart BuildFieldSurface(const JOULE::FBuildContext& Ctx, JOULE::FSolvedChartSet& Set, const JOULE::FJOULEResult& Result)
{
	JOULE::FChart SurfaceChart;
	JOULE::FMesh& Surface = SurfaceChart.Mesh;
	const std::vector<JOULE::FChart*> Finals = Set.Finals();

	const int32 NumVerts = Result.Source.Positions.Num();
	const int32 NumTris  = Result.Source.Indices.Num() / 3;

	Surface.VRest.resize(NumVerts, 3);
	Surface.V.resize(NumVerts, 2);
	Surface.Origin.resize(NumVerts);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		const FVector3d& Position = Result.Source.Positions[Vert];
		const FVector2f& Uv = Result.Source.UVs[Vert];
		Surface.VRest.row(Vert) << Position.X, Position.Y, Position.Z;
		Surface.V.row(Vert) << Uv.X, Uv.Y;
		Surface.Origin(Vert) = Vert;
	}

	Surface.F.resize(NumTris, 3);
	for (int32 Tri = 0; Tri < NumTris; ++Tri)
	{
		Surface.F.row(Tri) << Result.Source.Indices[3 * Tri], Result.Source.Indices[3 * Tri + 1], Result.Source.Indices[3 * Tri + 2];
	}

	// A seam duplicates its vertices, one copy per side; each copy must read the cell on its own side, as the
	// pieces' copies did, or both read whichever cell holds the shared position and one side is measured wrong
	std::map<JOULE::FRestKey, std::vector<int32>> VertsAtRest;
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		VertsAtRest[JOULE::RestKey(Surface.VRest, Vert)].push_back(Vert);
	}
	for (const auto& Entry : VertsAtRest)
	{
		if (Entry.second.size() > 1)
		{
			for (const int32 Vert : Entry.second)
			{
				SurfaceChart.Topology.SetVoxOverride(Vert, { 0, 0, 0 });
			}
		}
	}

	// The pieces also override vertices a seam no longer duplicates (welded lips, points split onto a seam edge)
	for (const JOULE::FChart* Piece : Finals)
	{
		for (const auto& Entry : Piece->Topology.VoxOverrides())
		{
			const auto Found = VertsAtRest.find(JOULE::RestKey(Piece->Mesh.VRest, Entry.first));
			if (Found == VertsAtRest.end())
			{
				continue;
			}
			for (const int32 Vert : Found->second)
			{
				SurfaceChart.Topology.SetVoxOverride(Vert, Entry.second);
			}
		}
	}

	Surface.ComputeFeatures();

	// The solve's lattice frame, so every chart's recorded cut faces keep their meaning
	const JOULE::FFieldLattice& Lattice = Set.Main.Lattice(Ctx);
	SurfaceChart.Field.Frame.Res = Lattice.Res;
	SurfaceChart.Field.Frame.PMin = Lattice.PMin;
	SurfaceChart.Field.Frame.Scale = Lattice.Scale;
	SurfaceChart.Field.Frame.bFrozen = true;

	// Union the decouplings; a piece that refined its own tree means the shared skeleton no longer hosts every cut
	bool bSharedLattice = true;
	for (const JOULE::FChart* Piece : Set.FieldPieces())
	{
		for (const JOULE::FCutFace& Face : Piece->Topology.Cuts().All())
		{
			SurfaceChart.Topology.AddCut(Face);
		}

		for (const std::array<JOULE::Vec3, 2>& Segment : Piece->Topology.OffGridSegments())
		{
			SurfaceChart.Topology.AddOffGridSegment(Segment);
		}

		SurfaceChart.Topology.AddRefineCells(Piece->Topology.RefineCells());
		bSharedLattice = bSharedLattice && Piece->Field.LatticeHandle() == Set.Main.Field.LatticeHandle();
	}

	SurfaceChart.Topology.SortUniqueRefineCells();

	if (bSharedLattice)
	{
		SurfaceChart.Field.ShareLattice(Set.Main.Field.LatticeHandle());
	}

	return SurfaceChart;
}

/** Surface area of the piece reaching each of its slots */
static std::vector<double> PieceSlotReach(const JOULE::FJouleCache& Cache)
{
	std::vector<double> Reach(Cache.Coupling.Prolong.NumSlots, 0.0);
	const int32 SurfaceElems = std::min(Cache.Binding.SurfaceElemCount, Cache.Binding.NumElems);
	for (int32 Elem = 0; Elem < SurfaceElems; ++Elem)
	{
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Reach[Cache.Binding.CornerIdx(Elem, Corner)] += Cache.Binding.Area(Elem);
		}
	}

	return Reach;
}

static JOULE::MatX CarryFieldState(const JOULE::FBuildContext& Ctx, JOULE::FChart& SurfaceChart, const std::vector<JOULE::FChart*>& Pieces,
                                   std::vector<char>& OutDetermined)
{
	JOULE::FMesh& Surface = SurfaceChart.Mesh;
	JOULE::FJouleCache& Cache = SurfaceChart.Cache(Ctx);
	JOULE::EnsureFieldStateful(Ctx, Cache, SurfaceChart.Field.Session);

	const JOULE::FProlongation& Prolong = Cache.Coupling.Prolong;
	const JOULE::VecXi& LeafDepth = Cache.Coupling.LeafDepth;
	const JOULE::MatXi& LeafI = Cache.Coupling.LeafI;
	const JOULE::MatXi& LeafCorner = Cache.Coupling.LeafCorner;
	const int32 NumMasters = Cache.Coupling.NumMasters;
	const int32 LeafCount = static_cast<int32>(LeafDepth.size());

	// A master is the slot whose prolongation row is itself
	std::vector<int32> SlotMaster(Prolong.NumSlots, INDEX_NONE);
	for (int32 Slot = 0; Slot < Prolong.NumSlots; ++Slot)
	{
		const int32 First = Prolong.RowPtr[Slot];
		if (Prolong.RowPtr[Slot + 1] - First == 1 && Prolong.Weight[First] == 1.0)
		{
			SlotMaster[Slot] = Prolong.Master[First];
		}
	}

	// Positions used by two surface vertices are seam duplicates with two uvs; they cannot anchor a placement
	std::map<JOULE::FRestKey, int32> SurfaceVertAtRest;
	for (int32 Vert = 0; Vert < Surface.NumVerts(); ++Vert)
	{
		const auto Found = SurfaceVertAtRest.find(JOULE::RestKey(Surface.VRest, Vert));
		if (Found == SurfaceVertAtRest.end())
		{
			SurfaceVertAtRest.emplace(JOULE::RestKey(Surface.VRest, Vert), Vert);
		}
		else
		{
			Found->second = INDEX_NONE;
		}
	}

	JOULE::MatX UState = JOULE::MatX::Zero(NumMasters, 2);
	std::vector<char> Filled(NumMasters, 0);
	std::vector<char> Determined(NumMasters, 0);
	std::vector<int32> LeafMatched(LeafCount, 0);

	// Pieces overlapping in space share a slot; the one with the most surface on it owns the value
	std::vector<double> SlotOwnerReach(Prolong.NumSlots, -1.0);
	std::vector<double> MasterOwnerReach(NumMasters, -1.0);
	std::vector<std::vector<double>> CarriedReach;

	// Every surface slot's value as the piece holds it, hanging ones included; a slot still at the solver's initial
	// value was never written and is undetermined
	JOULE::MatX Carried = JOULE::MatX::Constant(Prolong.NumSlots, 2, std::numeric_limits<double>::quiet_NaN());
	OutDetermined.assign(Prolong.NumSlots, 1);
	std::vector<JOULE::FCarriedPiece> CarriedPieces;

	for (JOULE::FChart* Piece : Pieces)
	{
		// A session-less piece is anchored either way; test before the cache so its lattice is not rebuilt for nothing
		const JOULE::MatX& PieceState = Piece->Field.Session.UState;
		if (PieceState.rows() == 0)
		{
			JOULE_LOG(Warning, Field, "Field state: a piece carries no solved state (0 rows), its corners will be anchored");
			continue;
		}

		JOULE::FJouleCache& PieceCache = Piece->Cache(Ctx);
		if (PieceState.rows() != PieceCache.Coupling.NumMasters || PieceState.squaredNorm() == 0.0)
		{
			JOULE_LOG(Warning, Field, "Field state: a piece carries no solved state (%d rows for %d masters), its corners will be anchored",
				static_cast<int32>(PieceState.rows()), PieceCache.Coupling.NumMasters);
			continue;
		}

		const JOULE::FAtlasPlacement Placement = JOULE::RecoverPlacement(Piece->Mesh, Surface.V, SurfaceVertAtRest);
		if (Placement.Matched < 2)
		{
			JOULE_LOG(Warning, Field, "Field state: a piece with %d verts shares %d with the surface, its state cannot be placed",
				Piece->Mesh.NumVerts(), Placement.Matched);
			continue;
		}

		const JOULE::MatX PieceSlots = JOULE::FieldCornerUvSlots(Ctx, *Piece, Piece->Mesh.V);

		std::vector<char> Touched(PieceCache.Coupling.Prolong.NumSlots, 0);
		for (int32 Vert = 0; Vert < PieceCache.Binding.VDof.rows(); ++Vert)
		{
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				Touched[PieceCache.Binding.VDof(Vert, Corner)] = 1;
			}
		}

		std::vector<double> Reach = PieceSlotReach(PieceCache);

		const JOULE::VecXi& PieceDepth = PieceCache.Coupling.LeafDepth;
		const JOULE::MatXi& PieceI = PieceCache.Coupling.LeafI;
		const JOULE::MatXi& PieceCorner = PieceCache.Coupling.LeafCorner;
		std::unordered_map<uint64, int32> PieceLeaf;
		for (int32 Leaf = 0; Leaf < static_cast<int32>(PieceDepth.size()); ++Leaf)
		{
			PieceLeaf.emplace(JOULE::FFieldLattice::CellKey(PieceDepth(Leaf), PieceI(Leaf, 0), PieceI(Leaf, 1), PieceI(Leaf, 2)), Leaf);
		}

		// Same lattice, same leaf, same corner: a piece whose stencil reaches the slot outranks one that only
		// carries it, so at a chart boundary the side that solved the value wins
		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			const auto Found = PieceLeaf.find(JOULE::FFieldLattice::CellKey(LeafDepth(Leaf), LeafI(Leaf, 0), LeafI(Leaf, 1), LeafI(Leaf, 2)));
			if (Found == PieceLeaf.end())
			{
				continue;
			}
			++LeafMatched[Leaf];

			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const int32 Slot = LeafCorner(Leaf, Corner);
				const int32 Master = SlotMaster[Slot];
				const int32 PieceSlot = PieceCorner(Found->second, Corner);
				if (PieceSlot == INDEX_NONE)
				{
					continue;
				}

				const bool bTouched = Touched[PieceSlot] != 0;
				const double Rank = bTouched ? Reach[PieceSlot] : GFieldCarryUntouchedRank;
				const JOULE::Vec2 Placed = Placement.Scale * PieceSlots.row(PieceSlot).transpose() + Placement.Offset;
				if (Rank > SlotOwnerReach[Slot])
				{
					Carried.row(Slot) = Placed.transpose();
					OutDetermined[Slot] = PieceSlots.row(PieceSlot).squaredNorm() > 0.0 ? 1 : 0;
					SlotOwnerReach[Slot] = Rank;
				}

				if (Master == INDEX_NONE || Rank <= MasterOwnerReach[Master])
				{
					continue;
				}

				UState.row(Master) = Placed.transpose();
				Filled[Master] = 1;
				Determined[Master] = bTouched ? 1 : 0;
				MasterOwnerReach[Master] = Rank;
			}
		}

		JOULE::FCarriedPiece Kept;
		Kept.Cache = &PieceCache;
		Kept.Placement = Placement;
		Kept.Slots = PieceSlots;
		Kept.Leaves = std::move(PieceLeaf);
		CarriedPieces.push_back(std::move(Kept));
		CarriedReach.push_back(std::move(Reach));
	}

	// A surface leaf no piece holds at the same depth and cell still lies inside some piece's lattice when the
	// trees were refined apart: each of its corners reads that piece's field at its position, nudged into the
	// leaf so the cell found sits on this leaf's side of any cut
	const JOULE::MatX& SlotPos = Cache.Viz.SlotPos;
	for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
	{
		if (LeafMatched[Leaf] > 0 || SlotPos.rows() != Prolong.NumSlots)
		{
			continue;
		}

		const JOULE::Vec3 Center = 0.5 * (Cache.Coupling.LeafBox.row(Leaf).head<3>() + Cache.Coupling.LeafBox.row(Leaf).tail<3>()).transpose();
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const int32 Slot = LeafCorner(Leaf, Corner);
			if (!std::isnan(Carried(Slot, 0)))
			{
				continue;
			}

			// The piece with the most surface in the leaf found is read
			const JOULE::Vec3 P = SlotPos.row(Slot).transpose();
			const JOULE::Vec3 Inside = P + (Center - P) * GFieldCarryInset;
			double BestReach = -1.0;
			JOULE::Vec2 BestUv = JOULE::Vec2::Zero();
			bool bBestDetermined = false;
			for (size_t PieceIndex = 0; PieceIndex < CarriedPieces.size(); ++PieceIndex)
			{
				const JOULE::FCarriedPiece& Piece = CarriedPieces[PieceIndex];
				const int32 PieceLeaf = JOULE::LocatePieceLeaf(Piece, Inside);
				JOULE::Vec2 Uv;
				bool bDetermined = false;
				if (PieceLeaf == INDEX_NONE || !JOULE::EvaluatePieceField(Piece, PieceLeaf, P, Uv, bDetermined))
				{
					continue;
				}

				double LeafReach = 0.0;
				for (int32 PieceCornerIndex = 0; PieceCornerIndex < 8; ++PieceCornerIndex)
				{
					const int32 PieceSlot = Piece.Cache->Coupling.LeafCorner(PieceLeaf, PieceCornerIndex);
					LeafReach += PieceSlot != INDEX_NONE ? CarriedReach[PieceIndex][PieceSlot] : 0.0;
				}

				if (LeafReach > BestReach)
				{
					BestReach = LeafReach;
					BestUv = Uv;
					bBestDetermined = bDetermined;
				}
			}

			if (BestReach < 0.0)
			{
				continue;
			}

			Carried.row(Slot) = BestUv.transpose();
			OutDetermined[Slot] = bBestDetermined ? 1 : 0;

			const int32 Master = SlotMaster[Slot];
			if (Master != INDEX_NONE && !Filled[Master])
			{
				UState.row(Master) = BestUv.transpose();
				Filled[Master] = 1;
				Determined[Master] = bBestDetermined ? 1 : 0;
			}
		}
	}

	// A slot no piece carried holds nothing to reproduce: an unknown of the fill, not a zero
	for (int32 Slot = 0; Slot < Prolong.NumSlots; ++Slot)
	{
		if (std::isnan(Carried(Slot, 0)))
		{
			OutDetermined[Slot] = 0;
		}
	}

	int32 FilledCount = 0;
	for (int32 Master = 0; Master < NumMasters; ++Master)
	{
		FilledCount += Filled[Master] ? 1 : 0;
	}

	if (FilledCount > 0)
	{
		SurfaceChart.Field.Session.UState = UState;
	}

	return Carried;
}

static void ProbeExportedField(JOULE::FJOULEResult& Result, double DenormScale)
{
	const JOULE::FJOULEResult::FTransfer& Transfer = Result.Transfer;
	const int32 NumFaces = Transfer.Indices.Num() / 3;
	if (NumFaces == 0 || Result.Field.Leaves.IsEmpty() || Transfer.VertexUVs.Num() != Transfer.Positions.Num())
	{
		return;
	}

	// Same sampler and seed as the transfer pass, so the two gaps compare
	std::vector<double> Areas(NumFaces, 0.0);
	double Area3D = 0.0;
	double AreaUv = 0.0;
	for (int32 Face = 0; Face < NumFaces; ++Face)
	{
		const int32 A = Transfer.Indices[3 * Face];
		const int32 B = Transfer.Indices[3 * Face + 1];
		const int32 C = Transfer.Indices[3 * Face + 2];
		Areas[Face] = 0.5 * FVector3d::CrossProduct(Transfer.Positions[B] - Transfer.Positions[A], Transfer.Positions[C] - Transfer.Positions[A]).Length();
		Area3D += Areas[Face];
		const FVector2f E1 = Transfer.VertexUVs[B] - Transfer.VertexUVs[A];
		const FVector2f E2 = Transfer.VertexUVs[C] - Transfer.VertexUVs[A];
		AreaUv += 0.5 * std::abs(static_cast<double>(E1.X) * E2.Y - static_cast<double>(E1.Y) * E2.X);
	}
	const double UvToWorld = AreaUv > 0.0 ? std::sqrt(Area3D / AreaUv) * DenormScale : 0.0;

	const std::vector<JOULE::FSurfaceProbeSample> Samples = JOULE::SampleSurfaceUniform(Areas, JOULE::GFieldTransferProbeSamples, JOULE::GFieldTransferProbeSeed);
	const JOULE::FExportedFieldIndex Index = JOULE::IndexExportedField(Result.Field);
	std::vector<double> Gaps;
	Gaps.reserve(Samples.size());
	int32 Skipped = 0;
	for (const JOULE::FSurfaceProbeSample& Sample : Samples)
	{
		const int32 A = Transfer.Indices[3 * Sample.Face];
		const int32 B = Transfer.Indices[3 * Sample.Face + 1];
		const int32 C = Transfer.Indices[3 * Sample.Face + 2];
		const FVector3d P = Sample.Bary(0) * Transfer.Positions[A] + Sample.Bary(1) * Transfer.Positions[B] + Sample.Bary(2) * Transfer.Positions[C];
		const FVector2f Uv = static_cast<float>(Sample.Bary(0)) * Transfer.VertexUVs[A] + static_cast<float>(Sample.Bary(1)) * Transfer.VertexUVs[B] + static_cast<float>(Sample.Bary(2)) * Transfer.VertexUVs[C];

		const int32 Leaf = JOULE::LocateExportedLeaf(Result.Field, Index, P);
		FVector2f FieldUv = FVector2f::ZeroVector;
		bool bDetermined = false;
		if (Leaf == INDEX_NONE || !JOULE::EvaluateExportedField(Result.Field, Leaf, P, FieldUv, bDetermined) || !bDetermined)
		{
			++Skipped;
			continue;
		}

		Gaps.push_back((FieldUv - Uv).Length() * UvToWorld);
	}

	const JOULE::FGapStats Stats = JOULE::GapStats(Gaps);
	Result.Summary.ExportFieldGapCm[0] = Stats.P50;
	Result.Summary.ExportFieldGapCm[1] = Stats.P90;
	Result.Summary.ExportFieldGapCm[2] = Stats.P99;
	JOULE_LOG(Display, Field, "Field gap on the fine surface: exported field vs transfer uv %.1f / %.1f / %.1f cm p50 / p90 / p99, max %.1f over %d samples (%d skipped: no leaf or undetermined corner)",
		Stats.P50, Stats.P90, Stats.P99, Stats.Max, Stats.Count, Skipped);
}

void JOULE::ExportResultField(const FBuildContext& Ctx, FSolvedChartSet& Set, const FRunFrame& Frame, FJOULEResult& Result)
{
	const double InvScale = Frame.InvScale;
	const bool bPackedSurface = !Result.Source.Indices.IsEmpty() && Result.Source.UVs.Num() == Result.Source.Positions.Num()
		&& !Result.Transfer.ChartPackTransforms.IsEmpty();
	if (!bPackedSurface)
	{
		JOULE_LOG(Warning, Field, "Transfer left no packed coarse surface (%d verts, %d uvs, %d pack transforms), skipping field export",
			Result.Source.Positions.Num(), Result.Source.UVs.Num(), Result.Transfer.ChartPackTransforms.Num());
		return;
	}

	const double DenormScale = InvScale > 0.0 ? InvScale : 1.0;
	const double DilateDistance = Ctx.Config.Field.bDilate ? Ctx.Config.Field.DilateDistance / DenormScale : 0.0;

	JOULE::FChart Surface = BuildFieldSurface(Ctx, Set, Result);
	const std::vector<std::array<Vec3, 2>>& SourceBoundaryEdges = Set.SourceBoundary.Edges;
	JOULE_LOG(Display, Field, "Field surface: %d verts, %d tris from %zu chart(s) + %zu island(s); %d cut face(s), %zu off-grid segment(s), %zu boundary edge(s), lattice %hs",
		Surface.Mesh.NumVerts(), Surface.Mesh.NumFaces(), Set.Finals().size(), Set.Islands.size(), Surface.Topology.Cuts().Num(),
		Surface.Topology.OffGridSegments().size(), SourceBoundaryEdges.size(),
		Surface.Field.LatticeHandle() ? "shared with the solve" : "rebuilt over the union of cuts");
	if (SourceBoundaryEdges.empty())
	{
		JOULE_LOG(Warning, Field, "Field surface has no source boundary edges, no brick will store a boundary plane");
	}

	// The solved field is the export; the surface never anchors its own
	std::vector<char> Determined;
	const JOULE::MatX Carried = CarryFieldState(Ctx, Surface, Set.FieldPieces(), Determined);

	Result.Field = ExportField(Ctx, Surface, SourceBoundaryEdges, Carried, Determined, DilateDistance, Ctx.Config.Field.DilateUVWeldTolerance,
		Ctx.Config.Field.bDilateFillUndetermined);

	// Volumetric transfer reads its uvs off this field, the gap is zero by construction
	switch (Ctx.Config.Run.TransferMode)
	{
	case EJOULETransferMode::VolumetricApproximate:
		break;
	default:
		ProbeExportedField(Result, DenormScale);
		break;
	}
}
