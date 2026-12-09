// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Export/PostProcessField.h"

#include "JOULECore/Internal/JOULE/Core/ClosestPoint.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/TriBVH.h"
#include "JOULECore/Internal/JOULE/Export/Dilation.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULE/Core/JouleConfig.h"
#include "Async/ParallelFor.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"

#include <Eigen/Dense>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

static constexpr double GPostProcessWeightGrowth = 4.0;
static constexpr double GPostProcessKeepWeight = 0.1;
static constexpr int32 GPostProcessPrivateIterations = 4;
static constexpr int32 GPostProcessBlendSteps = 12;
static constexpr int32 GPostProcessGridCells = 256;
static constexpr int32 GPostProcessGridRings = 8;
static constexpr double GPostProcessBaryEps = 1e-9;

struct FPostProcessGrid
{
	/** Sample positions as fractions of a leaf */
	std::vector<JOULE::Vec3> Frac;

	/** Trilinear corner weights per sample */
	std::vector<std::array<double, 8>> Weights;
};

struct FPostProcessLeaf
{
	/** Row in the dilation source */
	int32 Source = INDEX_NONE;

	/** Min corner in the surface's space */
	JOULE::Vec3 Lo = JOULE::Vec3::Zero();

	/** Side in the surface's space */
	double Side = 0.0;

	/** Surface elements bound to the leaf */
	std::vector<int32> Elems;

	/** Grid samples within the dilation's reach */
	std::vector<int32> Kept;
};

struct FPostProcessSamples
{
	/** Per kept sample, the uv the field gives */
	std::vector<JOULE::Vec2> Uv;

	/** Per kept sample, the uv it is pulled to */
	std::vector<JOULE::Vec2> Target;

	/** Per kept sample, whether its uv lies on the surface's uv */
	std::vector<char> Inside;

	/** Kept samples off the surface's uv */
	int32 Outside = 0;
};

struct FUvRegion
{
	/** Surface uvs lifted to z = 0 */
	JOULE::MatX Uv;

	/** Surface triangles with uv area */
	JOULE::MatXi F;

	/** Tree over those triangles */
	JOULE::FTriBVH Bvh;

	/** Min corner of the uv grid */
	JOULE::Vec2 GridLo = JOULE::Vec2::Zero();

	/** Grid cell size */
	JOULE::Vec2 GridCell = JOULE::Vec2::Ones();

	/** Per grid cell, first entry in GridTris */
	std::vector<int32> GridStart;

	/** Triangles per grid cell, in cell order */
	std::vector<int32> GridTris;
};

static void CornerWeights(const JOULE::Vec3& Frac, double Out[8])
{
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		Out[Corner] = (((Corner >> 2) & 1) ? Frac.x() : 1.0 - Frac.x())
		            * (((Corner >> 1) & 1) ? Frac.y() : 1.0 - Frac.y())
		            * ((Corner & 1) ? Frac.z() : 1.0 - Frac.z());
	}
}

static FPostProcessGrid BuildGrid(int32 PerAxis)
{
	// The bake's own grid: closed, so the corners and faces the texels hold are what gets checked
	FPostProcessGrid Grid;
	const double Step = PerAxis > 1 ? 1.0 / (PerAxis - 1) : 0.0;
	for (int32 i = 0; i < PerAxis; ++i)
	{
		for (int32 j = 0; j < PerAxis; ++j)
		{
			for (int32 k = 0; k < PerAxis; ++k)
			{
				Grid.Frac.emplace_back(PerAxis > 1 ? i * Step : 0.5, PerAxis > 1 ? j * Step : 0.5, PerAxis > 1 ? k * Step : 0.5);
				std::array<double, 8> Weights;
				CornerWeights(Grid.Frac.back(), Weights.data());
				Grid.Weights.push_back(Weights);
			}
		}
	}

	return Grid;
}

static JOULE::Vec2 ElementUv(const JOULE::FJouleCache& Cache, const JOULE::FMesh& Surface, int32 Elem)
{
	const int32 Tri = Cache.Binding.ElemTri(Elem);
	JOULE::Vec2 Uv = JOULE::Vec2::Zero();
	for (int32 k = 0; k < 3; ++k)
	{
		Uv += Cache.Binding.ElemBary(Elem, k) * JOULE::Vec2(Surface.V.row(Surface.F(Tri, k)));
	}

	return Uv;
}

static bool UvInsideTriangle(const JOULE::Vec2& P, const JOULE::Vec2& A, const JOULE::Vec2& B, const JOULE::Vec2& C)
{
	const double D = (B.x() - A.x()) * (C.y() - A.y()) - (C.x() - A.x()) * (B.y() - A.y());
	if (D == 0.0)
	{
		return false;
	}
	const double L1 = ((B.x() - P.x()) * (C.y() - P.y()) - (C.x() - P.x()) * (B.y() - P.y())) / D;
	const double L2 = ((C.x() - P.x()) * (A.y() - P.y()) - (A.x() - P.x()) * (C.y() - P.y())) / D;

	return L1 >= -GPostProcessBaryEps && L2 >= -GPostProcessBaryEps && 1.0 - L1 - L2 >= -GPostProcessBaryEps;
}

static void BuildUvGrid(FUvRegion& Region)
{
	const int32 Cells = GPostProcessGridCells;
	const JOULE::Vec2 Lo = Region.Uv.leftCols<2>().colwise().minCoeff().transpose();
	const JOULE::Vec2 Hi = Region.Uv.leftCols<2>().colwise().maxCoeff().transpose();
	Region.GridLo = Lo;
	Region.GridCell = ((Hi - Lo) / Cells).cwiseMax(1e-12);

	// Two passes over the triangle boxes: counts, then the flat lists
	std::vector<int32> Count(Cells * Cells + 1, 0);
	std::vector<std::array<int32, 4>> Box(Region.F.rows());
	for (int32 Tri = 0; Tri < static_cast<int32>(Region.F.rows()); ++Tri)
	{
		JOULE::Vec2 TriLo = JOULE::Vec2::Constant(std::numeric_limits<double>::max());
		JOULE::Vec2 TriHi = -TriLo;
		for (int32 k = 0; k < 3; ++k)
		{
			const JOULE::Vec2 Uv = Region.Uv.row(Region.F(Tri, k)).head<2>().transpose();
			TriLo = TriLo.cwiseMin(Uv);
			TriHi = TriHi.cwiseMax(Uv);
		}
		const JOULE::Vec2 CellLo = ((TriLo - Lo).cwiseQuotient(Region.GridCell)).cwiseMax(0.0).cwiseMin(Cells - 1);
		const JOULE::Vec2 CellHi = ((TriHi - Lo).cwiseQuotient(Region.GridCell)).cwiseMax(0.0).cwiseMin(Cells - 1);
		Box[Tri] = {static_cast<int32>(CellLo.x()), static_cast<int32>(CellLo.y()), static_cast<int32>(CellHi.x()), static_cast<int32>(CellHi.y())};
		for (int32 y = Box[Tri][1]; y <= Box[Tri][3]; ++y)
		{
			for (int32 x = Box[Tri][0]; x <= Box[Tri][2]; ++x)
			{
				++Count[y * Cells + x + 1];
			}
		}
	}
	for (int32 Cell = 0; Cell < Cells * Cells; ++Cell)
	{
		Count[Cell + 1] += Count[Cell];
	}
	Region.GridStart = Count;
	Region.GridTris.assign(Count.back(), INDEX_NONE);
	std::vector<int32> Fill(Count.begin(), Count.end() - 1);
	for (int32 Tri = 0; Tri < static_cast<int32>(Region.F.rows()); ++Tri)
	{
		for (int32 y = Box[Tri][1]; y <= Box[Tri][3]; ++y)
		{
			for (int32 x = Box[Tri][0]; x <= Box[Tri][2]; ++x)
			{
				Region.GridTris[Fill[y * Cells + x]++] = Tri;
			}
		}
	}
}

static bool UvContained(const FUvRegion& Region, const JOULE::Vec2& P)
{
	const JOULE::Vec2 Cell = (P - Region.GridLo).cwiseQuotient(Region.GridCell);
	if (Cell.minCoeff() < 0.0 || Cell.maxCoeff() >= GPostProcessGridCells)
	{
		return false;
	}
	const int32 Index = static_cast<int32>(Cell.y()) * GPostProcessGridCells + static_cast<int32>(Cell.x());
	for (int32 k = Region.GridStart[Index]; k < Region.GridStart[Index + 1]; ++k)
	{
		const int32 Tri = Region.GridTris[k];
		if (UvInsideTriangle(P, Region.Uv.row(Region.F(Tri, 0)).head<2>().transpose(), Region.Uv.row(Region.F(Tri, 1)).head<2>().transpose(), Region.Uv.row(Region.F(Tri, 2)).head<2>().transpose()))
		{
			return true;
		}
	}

	return false;
}

static bool NearestOnGrid(const FUvRegion& Region, const JOULE::Vec2& P, int32& OutTri, JOULE::Vec3& OutBary, double& OutDistance2)
{
	// Rings of cells outwards from the sample's; a ring farther than the best foot so far cannot beat it
	const int32 Cells = GPostProcessGridCells;
	const JOULE::Vec2 Cell = (P - Region.GridLo).cwiseQuotient(Region.GridCell);
	const int32 Cx = std::clamp(static_cast<int32>(std::floor(Cell.x())), 0, Cells - 1);
	const int32 Cy = std::clamp(static_cast<int32>(std::floor(Cell.y())), 0, Cells - 1);
	const double CellSize = Region.GridCell.minCoeff();
	OutTri = INDEX_NONE;
	OutDistance2 = std::numeric_limits<double>::max();
	for (int32 Ring = 0; Ring <= GPostProcessGridRings; ++Ring)
	{
		const double RingDistance = (Ring - 1) * CellSize;
		if (OutTri != INDEX_NONE && RingDistance > 0.0 && RingDistance * RingDistance > OutDistance2)
		{
			break;
		}
		for (int32 y = Cy - Ring; y <= Cy + Ring; ++y)
		{
			for (int32 x = Cx - Ring; x <= Cx + Ring; ++x)
			{
				if (x < 0 || y < 0 || x >= Cells || y >= Cells || (std::abs(x - Cx) != Ring && std::abs(y - Cy) != Ring))
				{
					continue;
				}
				const int32 Index = y * Cells + x;
				for (int32 k = Region.GridStart[Index]; k < Region.GridStart[Index + 1]; ++k)
				{
					const int32 Tri = Region.GridTris[k];
					JOULE::Vec3 Foot;
					JOULE::Vec3 Bary;
					JOULE::ClosestOnTriangle(JOULE::Vec3(P.x(), P.y(), 0.0), Region.Uv.row(Region.F(Tri, 0)).transpose(), Region.Uv.row(Region.F(Tri, 1)).transpose(), Region.Uv.row(Region.F(Tri, 2)).transpose(), Foot, Bary);
					const double Distance2 = (Foot.head<2>() - P).squaredNorm();
					if (Distance2 < OutDistance2)
					{
						OutDistance2 = Distance2;
						OutTri = Tri;
						OutBary = Bary;
					}
				}
			}
		}
	}

	return OutTri != INDEX_NONE;
}

static bool NearestUvInside(const FUvRegion& Region, const JOULE::Vec2& P, double Inset, double Tolerance, JOULE::Vec2& OutTarget)
{
	// On the surface's uv outright, no search needed
	if (UvContained(Region, P))
	{
		OutTarget = P;
		return true;
	}

	// Near the uv the grid finds the foot; far from it the tree does
	int32 Tri = INDEX_NONE;
	JOULE::Vec3 Bary = JOULE::Vec3::Zero();
	double Distance2 = 0.0;
	if (!NearestOnGrid(Region, P, Tri, Bary, Distance2) && !Region.Bvh.Closest(JOULE::Vec3(P.x(), P.y(), 0.0), Tri, Bary, Distance2))
	{
		OutTarget = P;
		return true;
	}
	if (Distance2 <= Tolerance * Tolerance)
	{
		OutTarget = P;
		return true;
	}

	// Just inside the nearest triangle, towards its centroid
	const JOULE::Vec2 A = Region.Uv.row(Region.F(Tri, 0)).head<2>().transpose();
	const JOULE::Vec2 B = Region.Uv.row(Region.F(Tri, 1)).head<2>().transpose();
	const JOULE::Vec2 C = Region.Uv.row(Region.F(Tri, 2)).head<2>().transpose();
	const JOULE::Vec2 Foot = Bary.x() * A + Bary.y() * B + Bary.z() * C;
	const JOULE::Vec2 Inward = (A + B + C) / 3.0 - Foot;
	const double Reach = Inward.norm();
	OutTarget = Reach > 0.0 ? Foot + Inward * (std::min(Inset, 0.5 * Reach) / Reach) : Foot;

	return false;
}

static void LeafCorners(const JOULE::FDilationField& Source, int32 Leaf, JOULE::Vec2 Out[8])
{
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		Out[Corner] = Source.CornerValues.row(Source.LeafCorner(Leaf, Corner)).transpose();
	}
}

static JOULE::Vec2 SampleUv(const JOULE::Vec2 Corners[8], const std::array<double, 8>& Weights)
{
	JOULE::Vec2 Uv = Weights[0] * Corners[0];
	for (int32 Corner = 1; Corner < 8; ++Corner)
	{
		Uv += Weights[Corner] * Corners[Corner];
	}

	return Uv;
}

static void EvaluateLeaf(const FPostProcessLeaf& Leaf, const FPostProcessGrid& Grid, const JOULE::FDilationField& Source, const FUvRegion& Region,
                         double Inset, double Tolerance, FPostProcessSamples& Out)
{
	const int32 Count = static_cast<int32>(Leaf.Kept.size());
	Out.Uv.resize(Count);
	Out.Target.resize(Count);
	Out.Inside.resize(Count);
	Out.Outside = 0;
	JOULE::Vec2 Corners[8];
	LeafCorners(Source, Leaf.Source, Corners);
	for (int32 i = 0; i < Count; ++i)
	{
		Out.Uv[i] = SampleUv(Corners, Grid.Weights[Leaf.Kept[i]]);
		const bool bInside = NearestUvInside(Region, Out.Uv[i], Inset, Tolerance, Out.Target[i]);
		Out.Inside[i] = bInside ? 1 : 0;
		Out.Outside += bInside ? 0 : 1;
	}
}

static std::vector<int32> OutsidePerLeaf(const std::vector<FPostProcessLeaf>& Leaves, const std::vector<int32>& Which, const FPostProcessGrid& Grid,
                                         const JOULE::FDilationField& Source, const FUvRegion& Region, double Inset, double Tolerance)
{
	std::vector<int32> Outside(Which.size(), 0);
	TArray<FPostProcessSamples> Contexts;
	ParallelForWithTaskContext(Contexts, static_cast<int32>(Which.size()), [&](FPostProcessSamples& Samples, int32 i)
	{
		EvaluateLeaf(Leaves[Which[i]], Grid, Source, Region, Inset, Tolerance, Samples);
		Outside[i] = Samples.Outside;
	});

	return Outside;
}

static void BuildSeamBvh(const JOULE::FMesh& Surface, const JOULE::FDilationField& Source, JOULE::MatX& OutPts, JOULE::MatXi& OutTris, JOULE::FTriBVH& OutBvh)
{
	// An edge one triangle uses in uv bounds the surface's uv: a seam or the mesh's border, where samples can fall off
	std::unordered_map<uint64, int32> EdgeCount;
	for (int32 Tri = 0; Tri < static_cast<int32>(Source.SurfaceF.rows()); ++Tri)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			const int32 A = Source.SurfaceF(Tri, k);
			const int32 B = Source.SurfaceF(Tri, (k + 1) % 3);
			++EdgeCount[JOULE::PackUndirectedEdge(A, B)];
		}
	}
	std::vector<std::array<int32, 2>> Edges;
	for (const auto& Entry : EdgeCount)
	{
		if (Entry.second == 1)
		{
			Edges.push_back({JOULE::UnpackEdgeLo(Entry.first), JOULE::UnpackEdgeHi(Entry.first)});
		}
	}

	OutPts = Surface.VRest;
	OutTris.resize(Edges.size(), 3);
	for (int32 i = 0; i < static_cast<int32>(Edges.size()); ++i)
	{
		OutTris.row(i) << Edges[i][0], Edges[i][1], Edges[i][1];
	}
	if (OutTris.rows() > 0)
	{
		OutBvh.Build(OutPts, OutTris);
	}
}

static std::vector<FPostProcessLeaf> GatherLeaves(const JOULE::FJouleCache& Cache, const JOULE::FMesh& Surface, const std::vector<int32>& SourceLeafIds,
                                                  const JOULE::FDilationField& Source, const FPostProcessGrid& Grid, double Reach)
{
	const JOULE::MatXi& LeafCorner = Cache.Coupling.LeafCorner;
	const int32 CacheLeaves = static_cast<int32>(LeafCorner.rows());
	const double RootSize = static_cast<double>(Cache.Res) / Cache.Coupling.Scale;

	// The surface elements each cache leaf holds
	std::map<std::array<int32, 8>, int32> LeafOfCorners;
	for (int32 Leaf = 0; Leaf < CacheLeaves; ++Leaf)
	{
		std::array<int32, 8> Key;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Key[Corner] = LeafCorner(Leaf, Corner);
		}
		LeafOfCorners.emplace(Key, Leaf);
	}
	std::vector<std::vector<int32>> LeafElems(CacheLeaves);
	const int32 SurfaceElems = std::min(Cache.Binding.SurfaceElemCount, Cache.Binding.NumElems);
	for (int32 Elem = 0; Elem < SurfaceElems; ++Elem)
	{
		std::array<int32, 8> Key;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Key[Corner] = Cache.Binding.CornerIdx(Elem, Corner);
		}
		const auto Found = LeafOfCorners.find(Key);
		if (Found != LeafOfCorners.end())
		{
			LeafElems[Found->second].push_back(Elem);
		}
	}

	// Only what the sampler can reach: samples farther from the surface than the dilation grows are never read, and a
	// leaf farther than that from every uv boundary cannot fall off it
	JOULE::FTriBVH Bvh;
	if (Reach > 0.0)
	{
		Bvh.Build(Surface.VRest, Surface.F);
	}
	JOULE::MatX SeamPts;
	JOULE::MatXi SeamTris;
	JOULE::FTriBVH SeamBvh;
	BuildSeamBvh(Surface, Source, SeamPts, SeamTris, SeamBvh);
	std::vector<int32> All(Grid.Frac.size());
	for (int32 i = 0; i < static_cast<int32>(All.size()); ++i)
	{
		All[i] = i;
	}

	// Every leaf decides on its own against the trees; the ones near a boundary with samples in reach are kept
	const int32 Rows = static_cast<int32>(SourceLeafIds.size());
	std::vector<FPostProcessLeaf> Candidates(Rows);
	ParallelFor(Rows, [&](int32 Row)
	{
		FPostProcessLeaf& Leaf = Candidates[Row];
		Leaf.Side = RootSize / static_cast<double>(1 << Source.LeafDepth(Row));
		Leaf.Lo = Source.Origin + JOULE::Vec3(Source.LeafI(Row, 0), Source.LeafI(Row, 1), Source.LeafI(Row, 2)) * Leaf.Side;
		if (SeamTris.rows() > 0 && !SeamBvh.BoxWithin(Leaf.Lo, Leaf.Lo + JOULE::Vec3::Constant(Leaf.Side), std::max(Reach, Leaf.Side)))
		{
			return;
		}

		// A leaf smaller than the reach holds no point farther than its diagonal from the surface crossing it
		if (Reach > 0.0 && Leaf.Side * std::sqrt(3.0) > Reach)
		{
			for (int32 i = 0; i < static_cast<int32>(Grid.Frac.size()); ++i)
			{
				const JOULE::Vec3 P = Leaf.Lo + Grid.Frac[i] * Leaf.Side;
				if (Bvh.BoxWithin(P, P, Reach))
				{
					Leaf.Kept.push_back(i);
				}
			}
		}
		else
		{
			Leaf.Kept = All;
		}
		Leaf.Source = Leaf.Kept.empty() ? INDEX_NONE : Row;
	});

	std::vector<FPostProcessLeaf> Out;
	for (FPostProcessLeaf& Leaf : Candidates)
	{
		if (Leaf.Source != INDEX_NONE)
		{
			Leaf.Elems = LeafElems[SourceLeafIds[Leaf.Source]];
			Out.push_back(std::move(Leaf));
		}
	}

	return Out;
}

static void WriteCorners(JOULE::FDilationField& Source, int32 First, const Eigen::Matrix<double, 8, 2>& Corners)
{
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		Source.CornerValues.row(First + Corner) = Corners.row(Corner);
	}
}

static void BoxLeaf(const FPostProcessLeaf& Leaf, JOULE::FDilationField& Source)
{
	// Corners of its own, starting where the shared ones stand
	const int32 First = static_cast<int32>(Source.CornerValues.rows());
	Eigen::Matrix<double, 8, 2> Start;
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		Start.row(Corner) = Source.CornerValues.row(Source.LeafCorner(Leaf.Source, Corner));
	}
	Source.CornerValues.conservativeResize(First + 8, Eigen::NoChange);
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		const int32 Old = Source.LeafCorner(Leaf.Source, Corner);
		Source.LeafCorner(Leaf.Source, Corner) = First + Corner;
		if (!Source.SlotDetermined.empty())
		{
			Source.SlotDetermined.push_back(1);
		}
		if (!Source.SlotKind.empty())
		{
			Source.SlotKind.push_back(Source.SlotKind[Old]);
		}
	}
	WriteCorners(Source, First, Start);
}

static void PrivateClamp(const JOULE::FBuildContext& Ctx, const FPostProcessLeaf& Leaf, const JOULE::FMesh& Surface, const JOULE::FJouleCache& Cache,
                         const FPostProcessGrid& Grid, const FUvRegion& Region, JOULE::FDilationField& Source, FPostProcessSamples& Samples, char& OutBlended, double& OutMove)
{
	const double Inset = Ctx.Config.Field.PostProcessInset;
	const double Tolerance = Ctx.Config.Field.PostProcessTolerance;
	const double BaseWeight = Ctx.Config.Field.PostProcessWeight;
	const int32 Count = static_cast<int32>(Leaf.Kept.size());
	const int32 First = Source.LeafCorner(Leaf.Source, 0);
	Eigen::Matrix<double, 8, 2> Start;
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		Start.row(Corner) = Source.CornerValues.row(First + Corner);
	}
	OutBlended = 0;
	EvaluateLeaf(Leaf, Grid, Source, Region, Inset, Tolerance, Samples);

	// The anchor is the leaf's own surface at its centre: a uv the surface holds by construction
	JOULE::Vec2 Anchor = Samples.Target[Count / 2];
	double AnchorDistance2 = std::numeric_limits<double>::max();
	for (const int32 Elem : Leaf.Elems)
	{
		const double Distance2 = (Cache.Binding.ElemFrac.row(Elem).transpose() - JOULE::Vec3::Constant(0.5)).squaredNorm();
		if (Distance2 < AnchorDistance2)
		{
			AnchorDistance2 = Distance2;
			Anchor = ElementUv(Cache, Surface, Elem);
		}
	}

	// The solved corners are the operand: its samples on the uv held where the solve put them, the ones off pulled
	// harder each pass; no row refits the leaf to its surface
	Eigen::Matrix<double, 8, 2> Corners = Start;
	for (int32 Iteration = 0; Iteration < GPostProcessPrivateIterations && Samples.Outside > 0; ++Iteration)
	{
		Eigen::Matrix<double, 8, 8> AtA = Eigen::Matrix<double, 8, 8>::Zero();
		Eigen::Matrix<double, 8, 2> Rhs = Eigen::Matrix<double, 8, 2>::Zero();
		const double PullWeight = BaseWeight * std::pow(GPostProcessWeightGrowth, Iteration);
		for (int32 i = 0; i < Count; ++i)
		{
			const double Weight = Samples.Inside[i] ? GPostProcessKeepWeight : PullWeight;
			const JOULE::Vec2 Uv = Samples.Inside[i] ? Samples.Uv[i] : Samples.Target[i];
			const std::array<double, 8>& Weights = Grid.Weights[Leaf.Kept[i]];
			for (int32 Row = 0; Row < 8; ++Row)
			{
				for (int32 Col = 0; Col < 8; ++Col)
				{
					AtA(Row, Col) += Weight * Weights[Row] * Weights[Col];
				}
				Rhs.row(Row) += Weight * Weights[Row] * Uv.transpose();
			}
		}
		// Every corner is held where it started with a kept sample's weight: a corner no element or kept sample reaches
		// has no other row, and the bake writes it as a texel all the same
		AtA += GPostProcessKeepWeight * Eigen::Matrix<double, 8, 8>::Identity();
		Rhs += GPostProcessKeepWeight * Start;
		Corners = AtA.ldlt().solve(Rhs);
		WriteCorners(Source, First, Corners);
		EvaluateLeaf(Leaf, Grid, Source, Region, Inset, Tolerance, Samples);
	}

	// Still off: the least blend towards the anchor that brings every sample onto the uv; a sample's uv moves on a
	// straight line to the anchor, so the ones off decide the blend and one full pass confirms it
	if (Samples.Outside > 0)
	{
		OutBlended = 1;
		const Eigen::Matrix<double, 8, 2> Fitted = Corners;
		std::vector<int32> Off;
		for (int32 i = 0; i < Count; ++i)
		{
			if (!Samples.Inside[i])
			{
				Off.push_back(i);
			}
		}
		for (int32 Attempt = 0; Attempt < 2; ++Attempt)
		{
			double Low = 0.0;
			double High = 1.0;
			for (int32 Step = 0; Step < GPostProcessBlendSteps; ++Step)
			{
				const double Mid = 0.5 * (Low + High);
				bool bAllInside = true;
				for (const int32 i : Off)
				{
					const JOULE::Vec2 Uv = (1.0 - Mid) * Samples.Uv[i] + Mid * Anchor;
					JOULE::Vec2 Target;
					bAllInside = bAllInside && NearestUvInside(Region, Uv, Inset, Tolerance, Target);
				}
				(bAllInside ? High : Low) = Mid;
			}
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				Corners.row(Corner) = (1.0 - High) * Fitted.row(Corner) + High * Anchor.transpose();
			}
			WriteCorners(Source, First, Corners);
			const std::vector<JOULE::Vec2> FittedUv = Samples.Uv;
			EvaluateLeaf(Leaf, Grid, Source, Region, Inset, Tolerance, Samples);
			if (Samples.Outside == 0)
			{
				break;
			}

			// A sample the blend took off: second attempt over every sample, from the fitted corners
			Samples.Uv = FittedUv;
			Off.clear();
			for (int32 i = 0; i < Count; ++i)
			{
				Off.push_back(i);
			}
		}
	}

	OutMove = (Corners - Start).rowwise().norm().maxCoeff();
}

JOULE::FPostProcessStats JOULE::PostProcessField(const FBuildContext& Ctx, FChart& SurfaceChart, const std::vector<int32>& SourceLeafIds,
                                                 double Reach, FDilationField& Source)
{
	FPostProcessStats Stats;
	FJouleCache& Cache = SurfaceChart.Cache(Ctx);
	const FMesh& Surface = SurfaceChart.Mesh;
	const int32 PerAxis = std::max(1, Ctx.Config.Field.PostProcessSamples);
	const double Inset = Ctx.Config.Field.PostProcessInset;
	const double Tolerance = Ctx.Config.Field.PostProcessTolerance;
	if (Source.LeafCorner.rows() != static_cast<int32>(SourceLeafIds.size()) || Source.CornerValues.rows() == 0 || Source.SurfaceF.rows() == 0)
	{
		return Stats;
	}

	// The surface's uv as a flat mesh: a grid answers on-or-off, the tree the nearest point when off
	FUvRegion Region;
	Region.Uv = MatX::Zero(Source.SurfaceUv.rows(), 3);
	Region.Uv.leftCols<2>() = Source.SurfaceUv;
	Region.F = Source.SurfaceF;
	Region.Bvh.Build(Region.Uv, Region.F);
	BuildUvGrid(Region);

	const double GatherStart = FPlatformTime::Seconds();
	const FPostProcessGrid Grid = BuildGrid(PerAxis);
	const std::vector<FPostProcessLeaf> Leaves = GatherLeaves(Cache, Surface, SourceLeafIds, Source, Grid, Reach);
	Stats.Leaves = static_cast<int32>(Leaves.size());
	Stats.GatherMs = (FPlatformTime::Seconds() - GatherStart) * 1000.0;

	// One pass over every leaf finds those with a sample off
	const double PassStart = FPlatformTime::Seconds();
	std::vector<int32> Every(Leaves.size());
	for (int32 Index = 0; Index < Stats.Leaves; ++Index)
	{
		Every[Index] = Index;
		Stats.Samples += static_cast<int32>(Leaves[Index].Kept.size());
	}
	const std::vector<int32> PerLeaf = OutsidePerLeaf(Leaves, Every, Grid, Source, Region, Inset, Tolerance);
	std::vector<int32> Affected;
	for (int32 Index = 0; Index < Stats.Leaves; ++Index)
	{
		if (PerLeaf[Index] > 0)
		{
			Affected.push_back(Index);
			Stats.OutsideBefore += PerLeaf[Index];
		}
	}
	Stats.LeavesBefore = static_cast<int32>(Affected.size());
	Stats.PassMs = (FPlatformTime::Seconds() - PassStart) * 1000.0;
	if (Affected.empty())
	{
		return Stats;
	}

	// The leaves still off each take their corners first, so the clamps then write rows of their own side by side
	const double PrivateStart = FPlatformTime::Seconds();
	const std::vector<int32> StillOff = OutsidePerLeaf(Leaves, Affected, Grid, Source, Region, Inset, Tolerance);
	std::vector<int32> Boxed;
	for (int32 i = 0; i < static_cast<int32>(Affected.size()); ++i)
	{
		if (StillOff[i] > 0)
		{
			BoxLeaf(Leaves[Affected[i]], Source);
			Boxed.push_back(Affected[i]);
		}
	}
	Stats.LeavesBoxed = static_cast<int32>(Boxed.size());
	std::vector<char> Blended(Boxed.size(), 0);
	std::vector<double> Moved(Boxed.size(), 0.0);
	std::vector<int32> Left(Boxed.size(), 0);
	TArray<FPostProcessSamples> Contexts;
	ParallelForWithTaskContext(Contexts, static_cast<int32>(Boxed.size()), [&](FPostProcessSamples& Samples, int32 i)
	{
		PrivateClamp(Ctx, Leaves[Boxed[i]], Surface, Cache, Grid, Region, Source, Samples, Blended[i], Moved[i]);
		Left[i] = Samples.Outside;
	});
	for (int32 i = 0; i < static_cast<int32>(Boxed.size()); ++i)
	{
		Stats.LeavesBlended += Blended[i];
		Stats.PrivateMoveMax = std::max(Stats.PrivateMoveMax, Moved[i]);
		Stats.OutsideAfter += Left[i];
	}
	Stats.PrivateMs = (FPlatformTime::Seconds() - PrivateStart) * 1000.0;

	return Stats;
}
