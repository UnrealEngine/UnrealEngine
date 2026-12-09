// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Projection/Projection.h"
#include "JOULECore/Internal/JOULE/Chart/ProjectionAssets.h"
#include "JOULECore/Internal/JOULE/Chart/SolvedChartSet.h"
#include "JOULECore/Internal/JOULE/Core/ClosestPoint.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/ChartField.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Field/JouleField.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Async/ParallelFor.h"

#include <Eigen/Dense>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <utility>
#include <vector>

static constexpr double GInf = std::numeric_limits<double>::infinity();

static constexpr int32 GMenuMethods[JOULE::GNumProjMethods] = {
	static_cast<int32>(JOULE::EProjMethod::Identity), static_cast<int32>(JOULE::EProjMethod::Planar),
	static_cast<int32>(JOULE::EProjMethod::Sdf), static_cast<int32>(JOULE::EProjMethod::Skeleton),
	static_cast<int32>(JOULE::EProjMethod::Curvfit)};

static constexpr double GUnitEps = 1e-12;
static constexpr double GProjRadiusMin = 0.5;
static constexpr double GProjRadiusMax = 6.0;
static constexpr int32 GCellSampMin = 1;
static constexpr int32 GCellSampMax = 4;
static constexpr int32 GSdfCornersMin = 8;
static constexpr int32 GSdfCornersCap = 32;
static constexpr int32 GSdfMaxLevel   = 2;

static JOULE::Vec3 Unit(const JOULE::Vec3& Dir)
{
	const double Norm = Dir.norm();
	return Norm > GUnitEps ? JOULE::Vec3(Dir / Norm) : Dir;
}

static JOULE::Vec3 TriRestNormal(const JOULE::FMesh& Mesh, int32 Tri)
{
	const JOULE::Vec3 A = Mesh.VRest.row(Mesh.F(Tri, 0)).transpose();
	const JOULE::Vec3 B = Mesh.VRest.row(Mesh.F(Tri, 1)).transpose();
	const JOULE::Vec3 C = Mesh.VRest.row(Mesh.F(Tri, 2)).transpose();
	return Unit((B - A).cross(C - A));
}

static double SignedDistanceAt(const JOULE::FMesh& Mesh, const JOULE::Vec3& P)
{
	const JOULE::FClosestHit Hit = JOULE::ClosestPointUv(Mesh.VRest, Mesh.F, P);
	const double Sign = (P - Hit.Foot).dot(TriRestNormal(Mesh, Hit.Tri)) >= 0 ? 1.0 : -1.0;
	return Sign * Hit.Dist;
}

static std::vector<double> SampleCellSdf(const JOULE::FMesh& Mesh, const JOULE::Vec3& Origin, double CellWidth,
                                         int32 Cx, int32 Cy, int32 Cz)
{
	std::vector<double> Params;
	Params.reserve(3 + static_cast<size_t>(Cx) * Cy * Cz);
	Params.push_back(Cx);
	Params.push_back(Cy);
	Params.push_back(Cz);

	const int32 IntervalsX = std::max(1, Cx - 1);
	const int32 IntervalsY = std::max(1, Cy - 1);
	const int32 IntervalsZ = std::max(1, Cz - 1);

	for (int32 i = 0; i < Cx; ++i)
	{
		for (int32 j = 0; j < Cy; ++j)
		{
			for (int32 k = 0; k < Cz; ++k)
			{
				const JOULE::Vec3 P(Origin(0) + (Cx > 1 ? static_cast<double>(i) / IntervalsX : 0.0) * CellWidth,
				             Origin(1) + (Cy > 1 ? static_cast<double>(j) / IntervalsY : 0.0) * CellWidth,
				             Origin(2) + (Cz > 1 ? static_cast<double>(k) / IntervalsZ : 0.0) * CellWidth);
				Params.push_back(SignedDistanceAt(Mesh, P));
			}
		}
	}

	return Params;
}

static double MicroPhi(const std::vector<double>& Params, int32 Cy, int32 Cz, int32 i, int32 j, int32 k)
{
	return Params[3 + ((static_cast<int64>(i) * Cy + j) * Cz + k)];
}

static JOULE::Vec3 SdfStep(const JOULE::Vec3& Origin, double CellWidth, const std::vector<double>& Params, const JOULE::Vec3& Q)
{
	const int32 Cx = static_cast<int32>(Params[0]);
	const int32 Cy = static_cast<int32>(Params[1]);
	const int32 Cz = static_cast<int32>(Params[2]);
	const int32 Intervals[3] = {std::max(1, Cx - 1), std::max(1, Cy - 1), std::max(1, Cz - 1)};

	int32 Sub[3];
	double Loc[3];
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const double Frac = std::min(1.0, std::max(0.0, (Q(Axis) - Origin(Axis)) / CellWidth));
		const double T = Frac * Intervals[Axis];
		const int32 S = std::max(0, std::min(Intervals[Axis] - 1, static_cast<int32>(std::floor(T))));
		Sub[Axis] = S;
		Loc[Axis] = T - S;
	}

	double Phi = 0;
	JOULE::Vec3 GradFrac = JOULE::Vec3::Zero();
	for (int32 Dx = 0; Dx < 2; ++Dx)
	{
		for (int32 Dy = 0; Dy < 2; ++Dy)
		{
			for (int32 Dz = 0; Dz < 2; ++Dz)
			{
				const double Wx = Dx ? Loc[0] : 1 - Loc[0];
				const double Wy = Dy ? Loc[1] : 1 - Loc[1];
				const double Wz = Dz ? Loc[2] : 1 - Loc[2];
				const double Sx = Dx ? 1.0 : -1.0;
				const double Sy = Dy ? 1.0 : -1.0;
				const double Sz = Dz ? 1.0 : -1.0;

				const double V = MicroPhi(Params, Cy, Cz, Sub[0] + Dx, Sub[1] + Dy, Sub[2] + Dz);
				Phi += V * Wx * Wy * Wz;
				GradFrac(0) += V * Sx * Wy * Wz;
				GradFrac(1) += V * Wx * Sy * Wz;
				GradFrac(2) += V * Wx * Wy * Sz;
			}
		}
	}

	// d/dworld
	const JOULE::Vec3 Grad(GradFrac(0) * Intervals[0] / CellWidth, GradFrac(1) * Intervals[1] / CellWidth, GradFrac(2) * Intervals[2] / CellWidth);
	const double GradNorm = Grad.norm();
	return GradNorm > GUnitEps ? JOULE::Vec3(Q - Phi * (Grad / GradNorm)) : Q;
}

static void PcaAxes(const JOULE::MatX& Points, JOULE::Vec3& OutMajor, JOULE::Vec3& OutMid, JOULE::Vec3& OutMinor)
{
	const JOULE::Vec3 Center = Points.colwise().mean().transpose();
	const JOULE::MatX Centered = Points.rowwise() - Center.transpose();
	Eigen::JacobiSVD<JOULE::MatX> Svd(Centered, Eigen::ComputeThinV);

	const JOULE::MatX& V = Svd.matrixV();
	OutMajor = V.col(0);
	OutMid = V.cols() > 1 ? JOULE::Vec3(V.col(1)) : JOULE::Vec3::UnitY();
	OutMinor = V.cols() > 2 ? JOULE::Vec3(V.col(2)) : OutMajor.cross(OutMid).normalized();
}

static std::vector<double> BakePlanar(const JOULE::MatX& Points)
{
	const JOULE::Vec3 Center = Points.colwise().mean().transpose();
	JOULE::Vec3 Major;
	JOULE::Vec3 Mid;
	JOULE::Vec3 Minor;

	// The normal = smallest singular direction
	PcaAxes(Points, Major, Mid, Minor);

	return {Minor(0), Minor(1), Minor(2), Minor.dot(Center)};
}

static std::vector<double> BakeSkeleton(const JOULE::MatX& Points)
{
	const JOULE::Vec3 Center = Points.colwise().mean().transpose();
	JOULE::Vec3 Axis;
	JOULE::Vec3 Mid;
	JOULE::Vec3 Minor;
	PcaAxes(Points, Axis, Mid, Minor);

	// Orthonormal basis of the perpendicular plane
	const JOULE::Vec3 U = Mid;
	const JOULE::Vec3 V = Minor;

	const int32 NumPts = static_cast<int32>(Points.rows());
	JOULE::MatX A(NumPts, 3);
	JOULE::VecX Rhs(NumPts);
	JOULE::VecX AxisCoord(NumPts);

	for (int32 i = 0; i < NumPts; ++i)
	{
		const JOULE::Vec3 Rel = Points.row(i).transpose() - Center;
		const double S = Rel.dot(Axis);
		AxisCoord(i) = S;
		const JOULE::Vec3 Perp = Rel - S * Axis;
		const double X = Perp.dot(U);
		const double Y = Perp.dot(V);

		// x^2+y^2 = 2cx*x + 2cy*y + (R^2 - c^2)
		A(i, 0) = X;
		A(i, 1) = Y;
		A(i, 2) = 1.0;
		Rhs(i) = X * X + Y * Y;
	}

	const JOULE::Vec3 Sol = A.completeOrthogonalDecomposition().solve(Rhs);
	const double CircleX = Sol(0) / 2;
	const double CircleY = Sol(1) / 2;
	const double R2 = Sol(2) + CircleX * CircleX + CircleY * CircleY;
	const double R = R2 > 0 ? std::sqrt(R2) : 0.0;

	// The axis passes through the circle centre
	const JOULE::Vec3 AxisPt = Center + CircleX * U + CircleY * V;
	const double S0 = AxisCoord.minCoeff();
	const double S1 = AxisCoord.maxCoeff();

	return {AxisPt(0), AxisPt(1), AxisPt(2), Axis(0), Axis(1), Axis(2), S0, S1, R};
}

static std::vector<double> BakeCurvfit(const JOULE::MatX& Points, const JOULE::MatX& Normals)
{
	const JOULE::Vec3 Origin = Points.colwise().mean().transpose();
	JOULE::Vec3 E1;
	JOULE::Vec3 E2;
	JOULE::Vec3 N;
	PcaAxes(Points, E1, E2, N);

	// Orient outward
	if ((Normals * N).mean() < 0)
	{
		N = -N;
		E2 = -E2;
	}

	const int32 NumPts = static_cast<int32>(Points.rows());
	JOULE::MatX A(NumPts, 6);
	JOULE::VecX W(NumPts);

	for (int32 i = 0; i < NumPts; ++i)
	{
		const JOULE::Vec3 Rel = Points.row(i).transpose() - Origin;
		const double U = Rel.dot(E1);
		const double V = Rel.dot(E2);

		A(i, 0) = U * U;
		A(i, 1) = U * V;
		A(i, 2) = V * V;
		A(i, 3) = U;
		A(i, 4) = V;
		A(i, 5) = 1.0;
		W(i) = Rel.dot(N);
	}

	const Eigen::Matrix<double, 6, 1> Quad = A.completeOrthogonalDecomposition().solve(W);

	return {Origin(0), Origin(1), Origin(2), E1(0), E1(1), E1(2), E2(0), E2(1), E2(2), N(0), N(1), N(2),
	        Quad(0), Quad(1), Quad(2), Quad(3), Quad(4), Quad(5)};
}

static JOULE::Vec3 Project(int32 Method, const std::vector<double>& Params, const JOULE::Vec3& CellOrigin, double CellWidth, const JOULE::Vec3& Q)
{
	switch (static_cast<JOULE::EProjMethod>(Method))
	{
		case JOULE::EProjMethod::Identity:
		{
			return Q;
		}

		case JOULE::EProjMethod::Planar:
		{
			const JOULE::Vec3 N(Params[0], Params[1], Params[2]);
			return Q - (N.dot(Q) - Params[3]) * N;
		}

		case JOULE::EProjMethod::Sdf:
		{
			// No inline SDF for this cell
			if (Params.size() < 4)
			{
				return Q;
			}

			return SdfStep(CellOrigin, CellWidth, Params, Q);
		}

		case JOULE::EProjMethod::Skeleton:
		{
			const JOULE::Vec3 Center(Params[0], Params[1], Params[2]);
			const JOULE::Vec3 Axis(Params[3], Params[4], Params[5]);
			const double S0 = Params[6];
			const double S1 = Params[7];
			const double R = Params[8];

			const double S = std::max(S0, std::min(S1, (Q - Center).dot(Axis)));
			const JOULE::Vec3 Foot = Center + S * Axis;
			return Foot + R * Unit(Q - Foot);
		}

		case JOULE::EProjMethod::Curvfit:
		{
			const JOULE::Vec3 Origin(Params[0], Params[1], Params[2]);
			const JOULE::Vec3 E1(Params[3], Params[4], Params[5]);
			const JOULE::Vec3 E2(Params[6], Params[7], Params[8]);
			const JOULE::Vec3 N(Params[9], Params[10], Params[11]);
			const double Qa = Params[12];
			const double Qb = Params[13];
			const double Qc = Params[14];
			const double Qd = Params[15];
			const double Qe = Params[16];
			const double Qf = Params[17];
			const JOULE::Vec3 Rel = Q - Origin;
			const double U = Rel.dot(E1);
			const double V = Rel.dot(E2);
			const double W = Rel.dot(N);

			const double H = Qa * U * U + Qb * U * V + Qc * V * V + Qd * U + Qe * V + Qf;
			const double Hu = 2 * Qa * U + Qb * V + Qd;
			const double Hv = Qb * U + 2 * Qc * V + Qe;
			const double F = W - H;
			const double G2 = Hu * Hu + Hv * Hv + 1.0;
			const double Step = F / G2;
			const double U2 = U + Step * Hu;
			const double V2 = V + Step * Hv;
			const double W2 = W - Step;
			return Origin + U2 * E1 + V2 * E2 + W2 * N;
		}

		default:
		{
			return Q;
		}
	}
}

struct FSelSample
{
	/** Uniform in-cell query point */
	JOULE::Vec3 Q;

	/** Its reference closest surface point */
	JOULE::Vec3 Foot;
};

static double ScoreMethod(int32 Method, const std::vector<double>& Params, const std::vector<FSelSample>& Samples,
                          const JOULE::Vec3& CellOrigin, double CellWidth)
{
	double Err = 0;
	for (const FSelSample& Sample : Samples)
	{
		Err += (Project(Method, Params, CellOrigin, CellWidth, Sample.Q) - Sample.Foot).norm();
	}

	return Err / std::max<size_t>(Samples.size(), 1);
}

static int32 ProjMethodNumParams(int32 Method)
{
	switch (static_cast<JOULE::EProjMethod>(Method))
	{
	case JOULE::EProjMethod::Planar:   return 4;
	case JOULE::EProjMethod::Skeleton: return 9;
	case JOULE::EProjMethod::Curvfit:  return 18;
	default:                    return 0;
	}
}

static int32 NumFloats(int32 Method, const std::vector<double>& Params)
{
	if (Method == static_cast<int32>(JOULE::EProjMethod::Sdf))
	{
		return Params.size() >= 3 ? static_cast<int32>(Params[0] * Params[1] * Params[2]) : 0;
	}

	return ProjMethodNumParams(Method);
}

struct FBendGreater
{
	/** Per-axis bend magnitude, indexed by axis */
	const double* Bend;

	/** Orders the bigger bend first */
	bool operator()(int32 A, int32 B) const
	{
		return Bend[A] > Bend[B];
	}
};

static std::array<int32, 3> SdfShapeOfLevel(int32 Lvl, const int32* Rank)
{
	std::array<int32, 3> Shape{2, 2, 2};

	if (Lvl >= 1)
	{
		Shape[Rank[0]] = 4;
	}

	if (Lvl >= 2)
	{
		Shape[Rank[1]] = 4;
	}

	return Shape;
}

static double SdfPenalizedScore(const std::vector<double>& Params, double Err, double LambdaPerFloat)
{
	return Err + LambdaPerFloat * (Params.size() >= 3 ? Params[0] * Params[1] * Params[2] : 0.0);
}

static std::vector<double> BakeSdfLadder(const JOULE::FMesh& Mesh, const std::vector<FSelSample>& Samples,
                                         const JOULE::Vec3& CellOrigin, double CellWidth, double LambdaPerFloat, int32 SdfMaxCorners)
{
	const JOULE::Vec3 CellCentre(CellOrigin(0) + 0.5 * CellWidth, CellOrigin(1) + 0.5 * CellWidth, CellOrigin(2) + 0.5 * CellWidth);
	const double Phi0 = SignedDistanceAt(Mesh, CellCentre);

	double Bend[3];
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		JOULE::Vec3 Lo = CellCentre;
		JOULE::Vec3 Hi = CellCentre;
		Lo(Axis) = CellOrigin(Axis);
		Hi(Axis) = CellOrigin(Axis) + CellWidth;
		Bend[Axis] = std::abs(SignedDistanceAt(Mesh, Lo) - 2 * Phi0 + SignedDistanceAt(Mesh, Hi));
	}

	int32 Rank[3] = {0, 1, 2};
	std::sort(Rank, Rank + 3, FBendGreater{Bend});

	std::vector<double> BestParams = SampleCellSdf(Mesh, CellOrigin, CellWidth, 2, 2, 2);
	double BestErr = ScoreMethod(static_cast<int32>(JOULE::EProjMethod::Sdf), BestParams, Samples, CellOrigin, CellWidth);
	double BestPen = SdfPenalizedScore(BestParams, BestErr, LambdaPerFloat);

	for (int32 Lvl = 1; Lvl <= GSdfMaxLevel; ++Lvl)
	{
		const std::array<int32, 3> Shape = SdfShapeOfLevel(Lvl, Rank);
		if (Shape[0] * Shape[1] * Shape[2] > SdfMaxCorners)
		{
			break;
		}

		std::vector<double> LvlParams = SampleCellSdf(Mesh, CellOrigin, CellWidth, Shape[0], Shape[1], Shape[2]);
		const double LvlErr = ScoreMethod(static_cast<int32>(JOULE::EProjMethod::Sdf), LvlParams, Samples, CellOrigin, CellWidth);
		const double LvlPen = SdfPenalizedScore(LvlParams, LvlErr, LambdaPerFloat);

		// Greedy: stop climbing when it stops paying
		if (LvlPen < BestPen)
		{
			BestParams = std::move(LvlParams);
			BestErr = LvlErr;
			BestPen = LvlPen;
		}
		else
		{
			break;
		}
	}

	return BestParams;
}

static void SelectCellMethod(const JOULE::FMesh& Mesh, JOULE::FProjectionAssets& Assets, const std::vector<int64>& Cells,
                             int32 CellIdx, int32 K, double LambdaPerFloat, int32 SdfMaxCorners)
{
	const int64 Vf = Cells[CellIdx];
	const int32 Iz = static_cast<int32>(Vf % Assets.CellNz);
	const int32 T2 = static_cast<int32>(Vf / Assets.CellNz);
	const int32 Iy = T2 % Assets.CellNy;
	const int32 Ix = T2 / Assets.CellNy;
	const double CellWidth = 1.0 / Assets.CellScale;

	// Cell box origin
	const JOULE::Vec3 CellOrigin(Assets.CellPMin(0) + Ix * CellWidth, Assets.CellPMin(1) + Iy * CellWidth, Assets.CellPMin(2) + Iz * CellWidth);

	std::vector<FSelSample> Samples;
	Samples.reserve(K * K * K);
	
	JOULE::MatX FootPts(K * K * K, 3);
	JOULE::MatX FootNrm(K * K * K, 3);
	int32 NumFoot = 0;

	for (int32 mi = 0; mi < K; ++mi)
	{
		for (int32 mj = 0; mj < K; ++mj)
		{
			for (int32 mk = 0; mk < K; ++mk)
			{
				const JOULE::Vec3 Q(Assets.CellPMin(0) + (Ix + (mi + 0.5) / K) * CellWidth,
				             Assets.CellPMin(1) + (Iy + (mj + 0.5) / K) * CellWidth,
				             Assets.CellPMin(2) + (Iz + (mk + 0.5) / K) * CellWidth);
				const JOULE::FClosestHit Hit = JOULE::ClosestPointUv(Mesh.VRest, Mesh.F, Q);
				Samples.push_back({Q, Hit.Foot});
				FootPts.row(NumFoot) = Hit.Foot.transpose();
				FootNrm.row(NumFoot) = TriRestNormal(Mesh, Hit.Tri).transpose();
				++NumFoot;
			}
		}
	}

	std::array<std::vector<double>, JOULE::GNumProjMethods> Params;
	Params[static_cast<int32>(JOULE::EProjMethod::Planar)] = NumFoot >= 3 ? BakePlanar(FootPts.topRows(NumFoot)) : std::vector<double>{};
	Params[static_cast<int32>(JOULE::EProjMethod::Skeleton)] = NumFoot >= 4 ? BakeSkeleton(FootPts.topRows(NumFoot)) : std::vector<double>{};
	Params[static_cast<int32>(JOULE::EProjMethod::Curvfit)] = NumFoot >= 6 ? BakeCurvfit(FootPts.topRows(NumFoot), FootNrm.topRows(NumFoot)) : std::vector<double>{};
	Params[static_cast<int32>(JOULE::EProjMethod::Sdf)] = BakeSdfLadder(Mesh, Samples, CellOrigin, CellWidth, LambdaPerFloat, SdfMaxCorners);

	std::array<std::vector<double>, JOULE::GNumProjMethods> MenuParams;

	std::array<double, JOULE::GNumProjMethods> MenuScore;
	MenuScore.fill(GInf);

	int32 BestMethod = static_cast<int32>(JOULE::EProjMethod::Identity);
	double BestPenalized = GInf;

	for (int32 Method : GMenuMethods)
	{
		if ((Method == static_cast<int32>(JOULE::EProjMethod::Planar) || Method == static_cast<int32>(JOULE::EProjMethod::Skeleton) ||
		     Method == static_cast<int32>(JOULE::EProjMethod::Curvfit)) && Params[Method].empty())
		{
			continue;
		}

		const double Err = ScoreMethod(Method, Params[Method], Samples, CellOrigin, CellWidth);
		MenuScore[Method] = Err;
		MenuParams[Method] = Params[Method];

		// Storage-cost-penalized score
		const double Penalized = Err + LambdaPerFloat * NumFloats(Method, Params[Method]);
		if (Penalized < BestPenalized)
		{
			BestPenalized = Penalized;
			BestMethod = Method;
		}
	}

	Assets.CellVf[CellIdx] = Vf;
	Assets.CellMethod[CellIdx] = BestMethod;
	Assets.CellMenuParams[CellIdx] = std::move(MenuParams);
	Assets.CellMenuScore[CellIdx] = MenuScore;
}

static void LogBakeStats(const JOULE::FProjectionAssets& Assets, int32 NumCells, double ProjCost, int32 SdfMaxCorners)
{
	int32 Hist[JOULE::GNumProjMethods] = {0, 0, 0, 0, 0};
	int32 SdfLevel[3] = {0, 0, 0};
	int64 SdfBytes = 0;

	for (int32 i = 0; i < NumCells; ++i)
	{
		Hist[Assets.CellMethod[i]]++;
		if (Assets.CellMethod[i] == static_cast<int32>(JOULE::EProjMethod::Sdf))
		{
			const std::vector<double>& Params = Assets.CellMenuParams[i][static_cast<int32>(JOULE::EProjMethod::Sdf)];
			const int32 NumCorners = Params.size() >= 3 ? static_cast<int32>(Params[0] * Params[1] * Params[2]) : 0;
			SdfLevel[NumCorners >= 32 ? 2 : (NumCorners >= 16 ? 1 : 0)]++;

			SdfBytes += (static_cast<int64>(NumCorners) + 3) * 4;
		}
	}

	JOULE_LOG(Display, Proj, "Cells: methods{id %d planar %d sdf %d skel %d curv %d}",
	          Hist[0], Hist[1], Hist[2], Hist[3], Hist[4]);
	JOULE_LOG(Display, Proj, "Sdf levels{8:%d 16:%d 32:%d} inline-sdf %g KiB (cost lambda=%g max=%d)",
	          SdfLevel[0], SdfLevel[1], SdfLevel[2], SdfBytes / 1024.0, ProjCost, SdfMaxCorners);
}

JOULE::FProjectionAssets JOULE::BakeProjection(const FBuildContext& Ctx, FChart& Chart)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::BakeProjection);
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::Projection);

	FProjectionAssets Assets;

	const FJOULEConfig& Settings = Ctx.Config;
	if (!Settings.Projection.bBake)
	{
		return Assets;
	}

	Assets.bBaked = true;

	FMesh& Mesh = Chart.Mesh;
	FJouleCache& Cache = Chart.Cache(Ctx);
	Assets.Res   = Cache.Res;
	Assets.Scale = Cache.Coupling.Scale;
	Assets.PMin  = Cache.Coupling.PMin;
	Assets.VTilde = Mesh.V;

	double R = Settings.Projection.Radius;
	R = std::max(GProjRadiusMin, std::min(GProjRadiusMax, R));
	const int32 Dilate = static_cast<int32>(std::ceil(R));

	const Vec3 AabbMin = Mesh.VRest.colwise().minCoeff().transpose();
	const Vec3 AabbMax = Mesh.VRest.colwise().maxCoeff().transpose();
	const double CellWidth = 1.0 / Assets.Scale;

	Assets.CellScale = Assets.Scale;
	Assets.CellPMin = AabbMin - Vec3::Constant(Dilate * CellWidth);
	Assets.CellNx = std::max(1, static_cast<int32>(std::ceil((AabbMax(0) - AabbMin(0)) * Assets.Scale)) + 2 * Dilate);
	Assets.CellNy = std::max(1, static_cast<int32>(std::ceil((AabbMax(1) - AabbMin(1)) * Assets.Scale)) + 2 * Dilate);
	Assets.CellNz = std::max(1, static_cast<int32>(std::ceil((AabbMax(2) - AabbMin(2)) * Assets.Scale)) + 2 * Dilate);

	EnsureFieldStateful(Ctx, Cache, Chart.Field.Session);

	if (Chart.Field.Session.UState.rows() != Cache.Coupling.NumMasters)
	{
		AnchorUstate(Ctx, Chart, Mesh.V);
	}

	Assets.UPrime = Chart.Field.Session.UState;

	int32 K = Settings.Projection.CellSamp;
	K = std::max(GCellSampMin, std::min(GCellSampMax, K));

	const double ProjCost = Settings.Projection.Cost;
	int32 SdfMaxCorners = Settings.Projection.SdfMax;
	SdfMaxCorners = std::max(GSdfCornersMin, std::min(GSdfCornersCap, SdfMaxCorners));

	const double LambdaPerFloat = ProjCost * CellWidth;

	std::vector<int64> Cells;
	Cells.reserve(static_cast<size_t>(Assets.CellNx) * Assets.CellNy * Assets.CellNz);

	for (int32 ix = 0; ix < Assets.CellNx; ++ix)
	{
		for (int32 iy = 0; iy < Assets.CellNy; ++iy)
		{
			for (int32 iz = 0; iz < Assets.CellNz; ++iz)
			{
				Cells.push_back(Assets.CellIndex(ix, iy, iz));
			}
		}
	}

	const int32 NumCells = static_cast<int32>(Cells.size());

	Assets.CellVf.resize(NumCells);
	Assets.CellMethod.resize(NumCells);
	Assets.CellMenuParams.resize(NumCells);
	Assets.CellMenuScore.resize(NumCells);

	JOULE_LOG(Display, Proj, "Bake: R=%g grid %dx%dx%d (%d cells) samp K=%d inline-sdf",
	          R, Assets.CellNx, Assets.CellNy, Assets.CellNz, NumCells, K);
	JOULE_LOG(Display, Proj, "Stateful U' n_dof=%lld", static_cast<int64>(Assets.UPrime.rows()));

	ParallelFor(NumCells, [&](int32 CellIdx)
	{
		SelectCellMethod(Mesh, Assets, Cells, CellIdx, K, LambdaPerFloat, SdfMaxCorners);
	});

	LogBakeStats(Assets, NumCells, ProjCost, SdfMaxCorners);

	return Assets;
}

// The atlas chart the recording registered for a piece: -1 when the piece was not registered (or nothing was recorded)
static int32 AtlasChartOfPiece(const JOULE::FSolvedChartSet& Set, int32 PieceIndex, int32 NumFinals, int32& OutTopo)
{
	OutTopo = -1;
	const bool bMainIsFinal = Set.ChartMeshes.empty();
	for (int32 Chart = 0; Chart < static_cast<int32>(Set.AtlasCharts.size()); ++Chart)
	{
		const JOULE::FChartRef& Ref = Set.AtlasCharts[Chart];
		const bool bMain = Ref.Src < 0 && bMainIsFinal && PieceIndex == 0;
		const bool bIsland = Ref.Src >= 0 && PieceIndex == NumFinals + Ref.Src;
		if (bMain || bIsland)
		{
			OutTopo = Ref.Topo;
			return Chart;
		}
	}

	return -1;
}

void JOULE::BakeProjections(const FBuildContext& Ctx, FSolvedChartSet& Set, FVizSink* Rec)
{
	Set.Projection.clear();
	if (!Ctx.Config.Projection.bBake)
	{
		return;
	}

	const std::vector<FChart*> Pieces = Set.AllPieces();
	const int32 NumFinals = static_cast<int32>(Set.Finals().size());
	Set.Projection.reserve(Pieces.size());

	for (int32 Index = 0; Index < static_cast<int32>(Pieces.size()); ++Index)
	{
		FProjectionAssets Assets = BakeProjection(Ctx, *Pieces[Index]);
		int32 Topo = -1;
		const int32 Chart = AtlasChartOfPiece(Set, Index, NumFinals, Topo);

		if (Assets.bBaked)
		{
			JOULE_LOG(Display, Proj, "Chart %d: baked read-fit U' + %zu inline-sdf cell methods", Chart, Assets.CellVf.size());
		}

		if (Assets.bBaked && Rec && Chart >= 0)
		{
			const int32 Bin = Rec->NextBinId();
			if (Bin >= 0)
			{
				Rec->PutBin(Bin, PackProjectionBin(Assets));
			}

			Rec->Emit(Events::ProjAssets(Chart, Topo, Assets.Res, Assets.Scale, Assets.PMin,
			                             static_cast<int32>(Assets.UPrime.rows()), Assets.CellPMin, Assets.CellScale,
			                             Assets.CellNx, Assets.CellNy, Assets.CellNz, Bin));
		}

		Set.Projection.push_back(std::move(Assets));
	}
}

static void PutU32(std::string& Buf, uint32 Value)
{
	Buf.append(reinterpret_cast<const char*>(&Value), 4);
}

static void PutI32(std::string& Buf, int32 Value)
{
	Buf.append(reinterpret_cast<const char*>(&Value), 4);
}

static void PutF32(std::string& Buf, double Value)
{
	const float F = static_cast<float>(Value);
	Buf.append(reinterpret_cast<const char*>(&F), 4);
}

static void PutF32Vector(std::string& Buf, const std::vector<double>& Values)
{
	PutU32(Buf, static_cast<uint32>(Values.size()));
	for (double Value : Values)
	{
		PutF32(Buf, Value);
	}
}

std::string JOULE::PackProjectionBin(const FProjectionAssets& Assets)
{
	std::string Buf;

	const uint32 NumDof2 = static_cast<uint32>(Assets.UPrime.rows()) * 2;
	const uint32 NumCells = static_cast<uint32>(Assets.CellVf.size());
	const uint32 NumV2 = static_cast<uint32>(Assets.VTilde.rows()) * 2;

	PutU32(Buf, NumDof2);
	PutU32(Buf, NumCells);
	PutU32(Buf, NumV2);

	for (int32 i = 0; i < Assets.UPrime.rows(); ++i)
	{
		PutF32(Buf, Assets.UPrime(i, 0));
		PutF32(Buf, Assets.UPrime(i, 1));
	}

	for (int32 i = 0; i < Assets.VTilde.rows(); ++i)
	{
		PutF32(Buf, Assets.VTilde(i, 0));
		PutF32(Buf, Assets.VTilde(i, 1));
	}

	for (uint32 i = 0; i < NumCells; ++i)
	{
		PutI32(Buf, static_cast<int32>(Assets.CellVf[i]));
		PutI32(Buf, Assets.CellMethod[i]);

		for (int32 Method = 0; Method < JOULE::GNumProjMethods; ++Method)
		{
			PutF32(Buf, Assets.CellMenuScore[i][Method]);
		}

		for (int32 Method = 0; Method < JOULE::GNumProjMethods; ++Method)
		{
			PutF32Vector(Buf, Assets.CellMenuParams[i][Method]);
		}
	}

	return Buf;
}
