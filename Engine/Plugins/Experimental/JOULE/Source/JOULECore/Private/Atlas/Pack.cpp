// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Atlas/Pack.h"

#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/HoistIsland.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"

#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

static constexpr double GPackPadFrac = 0.03;
static constexpr double GBinFracMin  = 0.7;
static constexpr double GBinFracMax  = 1.6001;
static constexpr double GBinFracStep = 0.05;
static constexpr double GPackInf = 1e300;
static constexpr double GTinyArea = 1e-12;
static constexpr double GMinBinWidth = 1e-9;
static constexpr double GSkylineTol = 1e-9;
static constexpr double GSkylineTieTol = 1e-12;

struct FPackCell
{
	/** Normalized UVs, min at the origin */
	JOULE::MatX Uv;

	/** Rest geometry, indexed exactly like Uv */
	JOULE::MatX Rest;

	/** Faces, in the cell's own vertex indexing */
	JOULE::MatXi F;

	/** UV bbox width */
	double W = 0.0;

	/** UV bbox height */
	double H = 0.0;
};

struct FTallerCell
{
	/** Per-cell heights the compared indices point into */
	const std::vector<double>& Heights;

	/** True when cell A is taller than cell B */
	bool operator()(int32 A, int32 B) const
	{
		return Heights[A] > Heights[B];
	}
};

struct FSkylineSegment
{
	/** Left edge of the span */
	double X     = 0.0;

	/** Height the span is currently topped out at */
	double Top   = 0.0;

	/** Horizontal extent of the span */
	double Width = 0.0;

	/** Lexicographic (X, Top, Width) order */
	bool operator<(const FSkylineSegment& Other) const
	{
		if (X != Other.X)
		{
			return X < Other.X;
		}

		if (Top != Other.Top)
		{
			return Top < Other.Top;
		}

		return Width < Other.Width;
	}
};

static double ChartUVArea(const JOULE::MatX& Uv, const JOULE::MatXi& F)
{
	double Area = 0;

	for (int32 Tri = 0; Tri < F.rows(); ++Tri)
	{
		JOULE::Vec2 P0 = Uv.row(F(Tri, 0));
		JOULE::Vec2 P1 = Uv.row(F(Tri, 1));
		JOULE::Vec2 P2 = Uv.row(F(Tri, 2));
		Area += 0.5 * std::abs((P1.x() - P0.x()) * (P2.y() - P0.y()) - (P1.y() - P0.y()) * (P2.x() - P0.x()));
	}

	return Area;
}

static double ChartRestArea(const JOULE::MatX& Vr, const JOULE::MatXi& F)
{
	double Area = 0;

	for (int32 Tri = 0; Tri < F.rows(); ++Tri)
	{
		Eigen::RowVector3d E1 = Vr.row(F(Tri, 1)) - Vr.row(F(Tri, 0));
		Eigen::RowVector3d E2 = Vr.row(F(Tri, 2)) - Vr.row(F(Tri, 0));
		Area += 0.5 * E1.cross(E2).norm();
	}

	return Area;
}

static std::vector<int32> AllFaces(int32 NumF)
{
	std::vector<int32> Faces(NumF);

	for (int32 Face = 0; Face < NumF; ++Face)
	{
		Faces[Face] = Face;
	}

	return Faces;
}

static void AppendPackCell(int32 Src, const JOULE::MatX& Uv, const JOULE::MatX& Vr, const JOULE::MatXi& F,
                           const std::vector<int32>& KeptFaces, std::vector<FPackCell>& Cells,
                           std::vector<int32>& CellSrc, std::vector<double>& CellScale, std::vector<JOULE::Vec2>& CellMin)
{
	if (KeptFaces.empty())
	{
		return;
	}

	std::vector<int32> VMap(Uv.rows(), -1);
	int32 NumVerts = 0;

	for (int32 Face : KeptFaces)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 Vert = F(Face, Corner);
			if (VMap[Vert] < 0)
			{
				VMap[Vert] = NumVerts++;
			}
		}
	}

	JOULE::MatX SubUv(NumVerts, 2);
	JOULE::MatX SubRest(NumVerts, 3);

	for (int32 Vert = 0; Vert < Uv.rows(); ++Vert)
	{
		if (VMap[Vert] >= 0)
		{
			SubUv.row(VMap[Vert]) = Uv.row(Vert);
			SubRest.row(VMap[Vert]) = Vr.row(Vert);
		}
	}

	JOULE::MatXi SubF(static_cast<int32>(KeptFaces.size()), 3);

	for (int32 i = 0; i < static_cast<int32>(KeptFaces.size()); ++i)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			SubF(i, Corner) = VMap[F(KeptFaces[i], Corner)];
		}
	}

	const double Scale = std::sqrt(std::max(ChartRestArea(SubRest, SubF), GTinyArea) / std::max(ChartUVArea(SubUv, SubF), GTinyArea));
	JOULE::MatX Normalized = SubUv * Scale;
	JOULE::Vec2 Min = Normalized.colwise().minCoeff();
	Normalized.rowwise() -= Min.transpose();

	Cells.push_back({Normalized, SubRest, SubF, Normalized.col(0).maxCoeff(), Normalized.col(1).maxCoeff()});
	CellSrc.push_back(Src);
	CellScale.push_back(Scale);
	CellMin.push_back(Min);
}

double JOULE::SkylinePack(const std::vector<double>& CellW, const std::vector<double>& CellH,
                   const std::vector<int32>& Order, double BinW, double Pad, bool bSkipEmpty,
                   std::vector<Vec2>& OutPlace)
{
	const int32 N = static_cast<int32>(CellW.size());
	std::vector<FSkylineSegment> Sky{{0, 0, BinW}};
	OutPlace.assign(N, Vec2(0, 0));

	for (int32 CellIdx : Order)
	{
		if (bSkipEmpty && CellW[CellIdx] <= 0 && CellH[CellIdx] <= 0)
		{
			OutPlace[CellIdx] = Vec2(0, 0);
			continue;
		}

		const double Cw = CellW[CellIdx] + Pad;
		const double Ch = CellH[CellIdx] + Pad;
		double Bx = 0;
		double By = GPackInf;
		bool bAny = false;

		for (const FSkylineSegment& Seg : Sky)
		{
			const double X = Seg.X;
			if (X + Cw > BinW + GSkylineTol)
			{
				continue;
			}

			double Y = 0;
			for (const FSkylineSegment& Under : Sky)
			{
				if (Under.X + Under.Width <= X + GSkylineTol || Under.X >= X + Cw - GSkylineTol)
				{
					continue;
				}

				Y = std::max(Y, Under.Top);
			}

			if (!bAny || Y < By - GSkylineTieTol || (std::abs(Y - By) < GSkylineTieTol && X < Bx))
			{
				bAny = true;
				By = Y;
				Bx = X;
			}
		}

		if (!bAny)
		{
			Bx = 0;
			By = 0;
			for (const FSkylineSegment& Seg : Sky)
			{
				By = std::max(By, Seg.Top);
			}
		}

		OutPlace[CellIdx] = Vec2(Bx, By);

		// Splice: raise [Bx, Bx + Cw] to By + Ch
		const double Xr = Bx + Cw;
		const double Top = By + Ch;

		std::vector<FSkylineSegment> Spliced;
		for (const FSkylineSegment& Seg : Sky)
		{
			const double Sx = Seg.X;
			const double Sy = Seg.Top;
			const double Se = Seg.X + Seg.Width;
			if (Sx < Bx - GSkylineTol)
			{
				Spliced.push_back({Sx, Sy, std::min(Se, Bx) - Sx});
			}

			if (Se > Xr + GSkylineTol)
			{
				Spliced.push_back({std::max(Sx, Xr), Sy, Se - std::max(Sx, Xr)});
			}
		}

		Spliced.push_back({Bx, Top, Cw});
		std::sort(Spliced.begin(), Spliced.end());

		std::vector<FSkylineSegment> Merged{Spliced[0]};

		for (size_t i = 1; i < Spliced.size(); ++i)
		{
			const bool bSameTop = std::abs(Spliced[i].Top - Merged.back().Top) < GSkylineTol;
			const bool bAdjacent = std::abs(Merged.back().X + Merged.back().Width - Spliced[i].X) < GSkylineTol;
			if (bSameTop && bAdjacent)
			{
				Merged.back().Width += Spliced[i].Width;
			}
			else
			{
				Merged.push_back(Spliced[i]);
			}
		}

		Sky = Merged;
	}

	double H = 0;
	for (const FSkylineSegment& Seg : Sky)
	{
		H = std::max(H, Seg.Top);
	}

	return H;
}

void JOULE::PackAtlas(const FMesh& Main, const std::vector<FHoistIsland>& Islands,
               MatX& OutV, MatX& OutRest, MatXi& OutF, VecXi& OutChart, std::vector<FAtlasCell>* CellsOut)
{
	const int32 NumI = static_cast<int32>(Islands.size());

	std::vector<FPackCell> Cells;
	std::vector<int32> CellSrc;
	std::vector<double> CellScale;
	std::vector<Vec2> CellMin;

	AppendPackCell(-1, Main.V, Main.VRest, Main.F, AllFaces(Main.NumFaces()),
	               Cells, CellSrc, CellScale, CellMin);

	for (int32 i = 0; i < NumI; ++i)
	{
		const FMesh& Island = Islands[i].Chart.Mesh;
		AppendPackCell(i, Island.V, Island.VRest, Island.F, AllFaces(Island.NumFaces()), Cells, CellSrc, CellScale, CellMin);
	}

	const int32 N = static_cast<int32>(Cells.size());

	double MaxDim = 0;
	for (const FPackCell& Cell : Cells)
	{
		MaxDim = std::max({MaxDim, Cell.W, Cell.H});
	}

	const double Pad = GPackPadFrac * MaxDim;

	std::vector<double> CellW(N);
	std::vector<double> CellH(N);

	for (int32 i = 0; i < N; ++i)
	{
		CellW[i] = Cells[i].W;
		CellH[i] = Cells[i].H;
	}

	std::vector<int32> Order(N);
	for (int32 i = 0; i < N; ++i)
	{
		Order[i] = i;
	}

	std::sort(Order.begin(), Order.end(), FTallerCell{CellH});

	double TotalArea = 0;
	for (const FPackCell& Cell : Cells)
	{
		TotalArea += (Cell.W + Pad) * (Cell.H + Pad);
	}

	// Search bin width for the tightest (min area) atlas
	std::vector<Vec2> BestPlace;
	double BestArea = GPackInf;
	double BestW    = 0;
	double MinW     = 0;

	for (const FPackCell& Cell : Cells)
	{
		MinW = std::max(MinW, Cell.W + Pad);
	}

	for (double Frac = GBinFracMin; Frac <= GBinFracMax; Frac += GBinFracStep)
	{
		const double BinW = std::max(std::sqrt(TotalArea) * Frac, MinW);
		std::vector<Vec2> Place;
		const double H = SkylinePack(CellW, CellH, Order, BinW, Pad, false, Place);

		if (BinW * H < BestArea)
		{
			BestArea = BinW * H;
			BestW = BinW;
			BestPlace = Place;
		}
	}

	if (BestPlace.empty() && N > 0)
	{
		BestW = std::max(MinW, GMinBinWidth);
		BestPlace.assign(N, Vec2(0, 0));
		SkylinePack(CellW, CellH, Order, BestW, Pad, false, BestPlace);
	}

	// Assemble combined atlas mesh
	int32 NumV = 0;
	int32 NumF = 0;

	for (const FPackCell& Cell : Cells)
	{
		NumV += static_cast<int32>(Cell.Uv.rows());
		NumF += static_cast<int32>(Cell.F.rows());
	}

	OutV.resize(NumV, 2);
	OutRest.resize(NumV, 3);
	OutF.resize(NumF, 3);
	OutChart.resize(NumV);

	int32 VertOffset = 0;
	int32 FaceOffset = 0;

	for (int32 Ci = 0; Ci < N; ++Ci)
	{
		const FPackCell& Cell = Cells[Ci];
		const Vec2 Off = BestPlace[Ci];

		for (int32 Vert = 0; Vert < Cell.Uv.rows(); ++Vert)
		{
			OutV.row(VertOffset + Vert) = Cell.Uv.row(Vert) + Off.transpose();
			OutRest.row(VertOffset + Vert) = Cell.Rest.row(Vert);
			OutChart(VertOffset + Vert) = Ci;
		}

		for (int32 Tri = 0; Tri < Cell.F.rows(); ++Tri)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				OutF(FaceOffset + Tri, k) = VertOffset + Cell.F(Tri, k);
			}
		}

		VertOffset += static_cast<int32>(Cell.Uv.rows());
		FaceOffset += static_cast<int32>(Cell.F.rows());
	}

	// Per-cell raw-UV -> atlas transform (atlas = uv*S - Mn + Off) for the viewer's atlaschart overlay.
	if (CellsOut)
	{
		CellsOut->clear();
		for (int32 Ci = 0; Ci < N; ++Ci)
		{
			CellsOut->push_back({CellSrc[Ci], CellScale[Ci], CellMin[Ci].x(), CellMin[Ci].y(), BestPlace[Ci].x(), BestPlace[Ci].y()});
		}
	}

	JOULE_LOG(Display, Atlas, "Packed %d charts (%zu islands) -> %g-wide, occupancy %g%%", N, Islands.size(), BestW, 100.0 * TotalArea / BestArea);
}

void JOULE::PackCharts(const std::vector<MatX>& Vs, const std::vector<MatX>& Rests,
                const std::vector<MatXi>& Fs, const std::vector<VecXi>& Charts,
                MatX& OutV, MatX& OutRest, MatXi& OutF, VecXi& OutChart)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::PackCharts);

	const int32 N = static_cast<int32>(Vs.size());
	std::vector<double> CellW(N, 0.0);
	std::vector<double> CellH(N, 0.0);

	// Per-chart pre-pack UV min (subtracted at placement).
	std::vector<Vec2> CellMin(N, Vec2::Zero());

	for (int32 i = 0; i < N; ++i)
	{
		if (Vs[i].rows() == 0)
		{
			continue;
		}

		const Vec2 Min = Vs[i].colwise().minCoeff();
		const Vec2 Max = Vs[i].colwise().maxCoeff();

		CellW[i] = Max.x() - Min.x();
		CellH[i] = Max.y() - Min.y();
		CellMin[i] = Min;
	}

	double MaxDim = 0;
	for (int32 i = 0; i < N; ++i)
	{
		MaxDim = std::max({MaxDim, CellW[i], CellH[i]});
	}

	const double Pad = GPackPadFrac * MaxDim;

	std::vector<int32> Order(N);
	for (int32 i = 0; i < N; ++i)
	{
		Order[i] = i;
	}

	std::sort(Order.begin(), Order.end(), FTallerCell{CellH});

	double TotalArea = 0;
	for (int32 i = 0; i < N; ++i)
	{
		TotalArea += (CellW[i] + Pad) * (CellH[i] + Pad);
	}

	std::vector<Vec2> BestPlace;
	double BestArea = GPackInf;
	double BestW    = 0;
	double MinW     = 0;

	for (int32 i = 0; i < N; ++i)
	{
		MinW = std::max(MinW, CellW[i] + Pad);
	}

	for (double Frac = GBinFracMin; Frac <= GBinFracMax; Frac += GBinFracStep)
	{
		const double BinW = std::max(std::sqrt(std::max(TotalArea, GTinyArea)) * Frac, MinW);
		std::vector<Vec2> Place;
		const double H = SkylinePack(CellW, CellH, Order, BinW, Pad, true, Place);

		if (BinW * H < BestArea)
		{
			BestArea = BinW * H;
			BestW = BinW;
			BestPlace = Place;
		}
	}

	if (BestPlace.empty() && N > 0)
	{
		BestW = std::max(MinW, GMinBinWidth);
		BestPlace.assign(N, Vec2(0, 0));
		SkylinePack(CellW, CellH, Order, BestW, Pad, true, BestPlace);
	}

	int32 NumV = 0;
	int32 NumF = 0;

	for (int32 i = 0; i < N; ++i)
	{
		NumV += static_cast<int32>(Vs[i].rows());
		NumF += static_cast<int32>(Fs[i].rows());
	}

	OutV.resize(NumV, 2);
	OutRest.resize(NumV, 3);
	OutF.resize(NumF, 3);
	OutChart.resize(NumV);

	int32 VertOffset  = 0;
	int32 FaceOffset  = 0;
	int32 ChartOffset = 0;

	for (int32 i = 0; i < N; ++i)
	{
		const MatX& V = Vs[i];
		const MatXi& F = Fs[i];
		const VecXi& ChartOfVert = Charts[i];
		const Vec2 Off = BestPlace[i] - CellMin[i];
		int32 LocalMax = -1;

		for (int32 Vert = 0; Vert < V.rows(); ++Vert)
		{
			OutV.row(VertOffset + Vert) = V.row(Vert) + Off.transpose();

			if (i < static_cast<int32>(Rests.size()) && Vert < Rests[i].rows())
			{
				OutRest.row(VertOffset + Vert) = Rests[i].row(Vert);
			}
			else
			{
				OutRest.row(VertOffset + Vert).setZero();
			}

			const int32 ChartId = (Vert < ChartOfVert.size()) ? ChartOfVert(Vert) : 0;
			OutChart(VertOffset + Vert) = ChartOffset + ChartId;
			LocalMax = std::max(LocalMax, ChartId);
		}

		for (int32 Tri = 0; Tri < F.rows(); ++Tri)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				OutF(FaceOffset + Tri, k) = VertOffset + F(Tri, k);
			}
		}

		VertOffset += static_cast<int32>(V.rows());
		FaceOffset += static_cast<int32>(F.rows());
		ChartOffset += LocalMax + 1;
	}

	JOULE_LOG(Display, Atlas, "Merged %d charts -> %g-wide, occupancy %g%%", N, BestW, 100.0 * TotalArea / std::max(BestArea, GTinyArea));
}
