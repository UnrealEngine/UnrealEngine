// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Field/MapResidual.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeCarry.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeCore.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"

#include <Eigen/Dense>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	static constexpr int32 GMapMinLeafSamples = 4;
	static constexpr double GMapGradSliverSine = 1e-6;
	static constexpr double GMapHarmMinAreaShare = 0.01;

	struct FMapSample
	{
		/** Fit position (un-nudged) */
		Vec3 P;

		/** Binding/partition position (side-aware) */
		Vec3 Nudged;

		/** Map value there */
		Vec2 Uv;

		/** Area share this sample carries */
		double Weight;

		/** Source triangle */
		int32 Tri;
	};

	struct FLeafSamples
	{
		/** Samples whose nudged position resolves to this leaf */
		std::vector<FMapSample> Samples;
	};

	struct FMapLeafFrame
	{
		/** Grid origin */
		Vec3 PMin = Vec3::Zero();

		/** Root box width */
		double RootWidth = 0.0;

		/** Deepest leaf depth */
		int32 MaxLeafDepth = 0;

		/** (Depth, cell) -> leaf index */
		std::unordered_map<uint64, int32> LeafAt;
	};

	static FMapLeafFrame MapLeafFrame(const FLatticeCarry& Carry)
	{
		FMapLeafFrame Frame;
		Frame.PMin = Carry.Stamp.PMin;
		Frame.RootWidth = Carry.Stamp.Res / Carry.Stamp.Scale;

		const int32 LeafCount = static_cast<int32>(Carry.Leaves.size());
		Frame.LeafAt.reserve(LeafCount);
		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			const std::array<int32, 4>& LeafCell = Carry.Leaves[Leaf];
			Frame.LeafAt[CellKey(LeafCell[0], LeafCell[1], LeafCell[2], LeafCell[3])] = Leaf;
			Frame.MaxLeafDepth = std::max(Frame.MaxLeafDepth, LeafCell[0]);
		}

		return Frame;
	}

	static std::vector<FLeafSamples> CollectMapSamples(const FMesh& Mesh, const MatX& V, const FMapLeafFrame& Frame, int32 LeafCount)
	{
		const double FineWidth = Frame.RootWidth / static_cast<double>(1 << Frame.MaxLeafDepth);
		const int32 FineCells  = 1 << Frame.MaxLeafDepth;

		std::vector<FLeafSamples> PerLeaf(LeafCount);

		static const double Bary[7][3] = {
			{1, 0, 0},
			{0, 1, 0},
			{0, 0, 1},
			{0.5, 0.5, 0},
			{0.5, 0, 0.5},
			{0, 0.5, 0.5},
			{1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0}
		};

		static const double BaryWeight[7] = {1, 1, 1, 1, 1, 1, 2};

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			const Vec3 Pa = Mesh.VRest.row(Mesh.F(Tri, 0)).transpose();
			const Vec3 Pb = Mesh.VRest.row(Mesh.F(Tri, 1)).transpose();
			const Vec3 Pc = Mesh.VRest.row(Mesh.F(Tri, 2)).transpose();
			const Vec2 Ua = V.row(Mesh.F(Tri, 0)).head<2>();
			const Vec2 Ub = V.row(Mesh.F(Tri, 1)).head<2>();
			const Vec2 Uc = V.row(Mesh.F(Tri, 2)).head<2>();
			const Vec3 Centroid = (Pa + Pb + Pc) / 3.0;
			const double Area = 0.5 * (Pb - Pa).cross(Pc - Pa).norm();

			for (int32 k = 0; k < 7; ++k)
			{
				FMapSample Sample;
				Sample.P = Bary[k][0] * Pa + Bary[k][1] * Pb + Bary[k][2] * Pc;
				Sample.Uv = Bary[k][0] * Ua + Bary[k][1] * Ub + Bary[k][2] * Uc;
				Sample.Weight = Area * BaryWeight[k] / 8.0;
				Sample.Tri = Tri;
				const Vec3 ToCentroid = Centroid - Sample.P;
				const double Len = ToCentroid.norm();
				Sample.Nudged = Sample.P + (Len > 1e-12 ? Vec3(ToCentroid / Len * FineWidth * GMapNudgeFrac) : Vec3::Zero());

				int32 Cell[3];
				bool bInside = true;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					Cell[Axis] = static_cast<int32>(std::floor((Sample.Nudged(Axis) - Frame.PMin(Axis)) / FineWidth));
					bInside = bInside && Cell[Axis] >= 0 && Cell[Axis] < FineCells;
				}

				if (!bInside)
				{
					continue;
				}

				for (int32 Depth = Frame.MaxLeafDepth; Depth >= 0; --Depth)
				{
					const int32 Shift = Frame.MaxLeafDepth - Depth;
					const auto Found = Frame.LeafAt.find(CellKey(Depth, Cell[0] >> Shift, Cell[1] >> Shift, Cell[2] >> Shift));
					if (Found != Frame.LeafAt.end())
					{
						PerLeaf[Found->second].Samples.push_back(Sample);
						break;
					}
				}
			}
		}

		return PerLeaf;
	}

	static void MapFitBasis(const Vec3& P, const Vec3& Lo, const Vec3& Extent, double OutBasis[8])
	{
		const Vec3 X = (P - Lo).cwiseQuotient(Extent);
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			OutBasis[Corner] = ((Corner & 4) ? X(0) : 1.0 - X(0)) * ((Corner & 2) ? X(1) : 1.0 - X(1)) * ((Corner & 1) ? X(2) : 1.0 - X(2));
		}
	}

	static double MapFitRms(const std::vector<const FMapSample*>& Samples, const Vec3& Lo, const Vec3& Hi)
	{
		if (Samples.size() < GMapMinLeafSamples)
		{
			return 0.0;
		}

		Eigen::Matrix<double, 8, 8> AtA = GMapFitRidge * Eigen::Matrix<double, 8, 8>::Identity();
		Eigen::Matrix<double, 8, 2> Rhs = Eigen::Matrix<double, 8, 2>::Zero();
		const Vec3 Extent = (Hi - Lo).cwiseMax(1e-30);

		for (const FMapSample* Sample : Samples)
		{
			double Basis[8];
			MapFitBasis(Sample->P, Lo, Extent, Basis);
			for (int32 Row = 0; Row < 8; ++Row)
			{
				for (int32 Col = 0; Col < 8; ++Col)
				{
					AtA(Row, Col) += Sample->Weight * Basis[Row] * Basis[Col];
				}
				Rhs(Row, 0) += Sample->Weight * Basis[Row] * Sample->Uv(0);
				Rhs(Row, 1) += Sample->Weight * Basis[Row] * Sample->Uv(1);
			}
		}

		const Eigen::Matrix<double, 8, 2> Coef = AtA.ldlt().solve(Rhs);
		double Num = 0.0;
		double Den = 0.0;

		for (const FMapSample* Sample : Samples)
		{
			double Basis[8];
			MapFitBasis(Sample->P, Lo, Extent, Basis);

			Vec2 Fit = Vec2::Zero();
			double ErrSq = 0.0;
			for (int32 Channel = 0; Channel < 2; ++Channel)
			{
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					Fit(Channel) += Basis[Corner] * Coef(Corner, Channel);
				}
				const double Err = Sample->Uv(Channel) - Fit(Channel);
				ErrSq += Err * Err;
			}
			Num += Sample->Weight * ErrSq;
			Den += Sample->Weight;
		}

		return Den > 0.0 ? std::sqrt(Num / Den) : 0.0;
	}

	static double MapChildFitRms(const FLeafSamples& Leaf, const Vec3& Lo, const Vec3& Hi)
	{
		const Vec3 Mid = 0.5 * (Lo + Hi);
		double Num = 0.0;
		double Den = 0.0;

		for (int32 Octant = 0; Octant < 8; ++Octant)
		{
			Vec3 ChildLo;
			Vec3 ChildHi;
			for (int32 k = 0; k < 3; ++k)
			{
				const bool bHigh = (Octant >> (2 - k)) & 1;
				ChildLo(k) = bHigh ? Mid(k) : Lo(k);
				ChildHi(k) = bHigh ? Hi(k) : Mid(k);
			}

			std::vector<const FMapSample*> Subset;
			double SubsetWeight = 0.0;

			for (const FMapSample& Sample : Leaf.Samples)
			{
				if ((Sample.Nudged.array() >= ChildLo.array() - 1e-12).all()
				    && (Sample.Nudged.array() <= ChildHi.array() + 1e-12).all())
				{
					Subset.push_back(&Sample);
					SubsetWeight += Sample.Weight;
				}
			}

			const double ChildRms = MapFitRms(Subset, ChildLo, ChildHi);
			Num += ChildRms * ChildRms * SubsetWeight;
			Den += SubsetWeight;
		}

		return Den > 0.0 ? std::sqrt(Num / Den) : 0.0;
	}

	static double MapLeafGradL2(const FMesh& Mesh, const MatX& V, const FLeafSamples& Leaf)
	{
		std::unordered_map<int32, double> TriWeight;
		for (const FMapSample& Sample : Leaf.Samples)
		{
			TriWeight[Sample.Tri] += Sample.Weight;
		}

		// Area-weighted L2 mean of the per-triangle rest-to-uv Jacobian, slivers left out
		double Num = 0.0;
		double Den = 0.0;
		for (const auto& [Tri, Weight] : TriWeight)
		{
			const Vec3 E1 = (Mesh.VRest.row(Mesh.F(Tri, 1)) - Mesh.VRest.row(Mesh.F(Tri, 0))).transpose();
			const Vec3 E2 = (Mesh.VRest.row(Mesh.F(Tri, 2)) - Mesh.VRest.row(Mesh.F(Tri, 0))).transpose();
			const Vec2 U1 = (V.row(Mesh.F(Tri, 1)) - V.row(Mesh.F(Tri, 0))).head<2>().transpose();
			const Vec2 U2 = (V.row(Mesh.F(Tri, 2)) - V.row(Mesh.F(Tri, 0))).head<2>().transpose();
			const double TwiceArea = E1.cross(E2).norm();
			const double Len1 = E1.norm();
			if (TwiceArea <= GMapGradSliverSine * Len1 * E2.norm())
			{
				continue;
			}

			const Vec3 T1 = E1 / Len1;
			const Vec3 T2 = E1.cross(E2).cross(E1).normalized();
			Eigen::Matrix2d Rest;
			Rest << Len1, E2.dot(T1),
			        0.0, E2.dot(T2);
			Eigen::Matrix2d Uv;
			Uv << U1.x(), U2.x(),
			      U1.y(), U2.y();
			const Eigen::Matrix2d Jacobian = Uv * Rest.inverse();

			Num += Weight * Jacobian.squaredNorm();
			Den += Weight;
		}

		return Den > 0.0 ? std::sqrt(Num / Den) : 0.0;
	}

	static double MapBeta(double Rms, double Width, double GradL2)
	{
		return GradL2 > 0.0 ? Rms / (Width * GradL2) : 0.0;
	}

	struct FMapSDHarm
	{
		/** A reference SD exists for every triangle */
		bool bValid = false;

		/** Area-weighted median of SD over reference SD across the chart */
		double MedianRatio = 1.0;

		/** Per-triangle SD ratio over the chart median, minus one */
		VecX Worse;
	};

	struct FMapRatioArea
	{
		/** SD over reference SD */
		double Ratio = 0.0;

		/** Rest area */
		double Area = 0.0;
	};

	static FMapSDHarm MapSDHarm(const FMesh& Mesh, const VecX& RefSD, const MatX& V)
	{
		FMapSDHarm Harm;
		const int32 FaceCount = Mesh.NumFaces();
		if (FaceCount == 0 || RefSD.size() != FaceCount)
		{
			return Harm;
		}

		const VecX Now = SD::EnergyPerElem(Mesh, V);
		std::vector<FMapRatioArea> Entries;
		Entries.reserve(FaceCount);
		VecX Ratio = VecX::Zero(FaceCount);
		for (int32 Tri = 0; Tri < FaceCount; ++Tri)
		{
			const double Ref = RefSD(Tri);
			if (!(Ref > 0.0) || !std::isfinite(Now(Tri)))
			{
				continue;
			}

			const Vec3 E1 = (Mesh.VRest.row(Mesh.F(Tri, 1)) - Mesh.VRest.row(Mesh.F(Tri, 0))).transpose();
			const Vec3 E2 = (Mesh.VRest.row(Mesh.F(Tri, 2)) - Mesh.VRest.row(Mesh.F(Tri, 0))).transpose();
			Ratio(Tri) = Now(Tri) / Ref;
			Entries.push_back({Ratio(Tri), 0.5 * E1.cross(E2).norm()});
		}

		if (Entries.empty())
		{
			return Harm;
		}

		// Area-weighted median takes the chart-wide drift out
		std::sort(Entries.begin(), Entries.end(), [](const FMapRatioArea& A, const FMapRatioArea& B) { return A.Ratio < B.Ratio; });
		double Total = 0.0;
		for (const FMapRatioArea& Entry : Entries)
		{
			Total += Entry.Area;
		}
		double Running = 0.0;
		Harm.MedianRatio = Entries.back().Ratio;
		for (const FMapRatioArea& Entry : Entries)
		{
			Running += Entry.Area;
			if (Running >= 0.5 * Total)
			{
				Harm.MedianRatio = Entry.Ratio;
				break;
			}
		}

		Harm.Worse = VecX::Zero(FaceCount);
		if (Harm.MedianRatio > 0.0)
		{
			for (int32 Tri = 0; Tri < FaceCount; ++Tri)
			{
				Harm.Worse(Tri) = Ratio(Tri) > 0.0 ? Ratio(Tri) / Harm.MedianRatio - 1.0 : 0.0;
			}
		}
		Harm.bValid = true;

		return Harm;
	}

	static double MapLeafHarm(const FLeafSamples& Leaf, const FMapSDHarm& Harm)
	{
		if (!Harm.bValid)
		{
			return 0.0;
		}

		std::unordered_map<int32, double> TriWeight;
		double Total = 0.0;
		for (const FMapSample& Sample : Leaf.Samples)
		{
			TriWeight[Sample.Tri] += Sample.Weight;
			Total += Sample.Weight;
		}

		// Worst triangle carrying a real share of the leaf, slivers alone cannot set it
		double Worst = -std::numeric_limits<double>::infinity();
		double WorstAny = -std::numeric_limits<double>::infinity();
		for (const auto& [Tri, Weight] : TriWeight)
		{
			WorstAny = std::max(WorstAny, Harm.Worse(Tri));
			if (Weight >= GMapHarmMinAreaShare * Total)
			{
				Worst = std::max(Worst, Harm.Worse(Tri));
			}
		}

		return std::isfinite(Worst) ? Worst : WorstAny;
	}

	int32 RefineOnMapResidual(const FBuildContext& Ctx, FChart& Chart, const MatX& V)
	{
		const FJOULEConfig& Settings = Ctx.Config;
		const FMesh& Mesh = Chart.Mesh;
		const FLatticeCarry& Carry = Chart.Field.Carry;
		if (Carry.Leaves.empty() || V.rows() != Mesh.VRest.rows() || V.cols() < 2)
		{
			return 0;
		}

		const double BetaTol  = Settings.Refine.MapBetaTol;
		const double HarmTol  = Settings.Refine.SDHarmTol;
		const int32 LeafCount = static_cast<int32>(Carry.Leaves.size());

		const FMapLeafFrame Frame = MapLeafFrame(Carry);
		const std::vector<FLeafSamples> PerLeaf = CollectMapSamples(Mesh, V, Frame, LeafCount);
		const FMapSDHarm Harm = MapSDHarm(Mesh, Chart.Field.Session.RefSD, V);

		std::set<uint64> Already;
		for (const std::array<int32, 4>& Refine : Chart.Topology.RefineCells())
		{
			Already.insert(CellKey(Refine[0], Refine[1], Refine[2], Refine[3]));
		}

		std::vector<std::array<int32, 4>> NewCells;

		int32 Scored        = 0;
		int32 Over          = 0;
		int32 Marked        = 0;
		int32 PlateauCount  = 0;
		int32 MarkedHarmed  = 0;
		int32 PlateauHarmed = 0;
		int32 UnderHarmed   = 0;
		double MarkedWorst  = 0.0;
		double PlateauWorst = 0.0;

		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			if (PerLeaf[Leaf].Samples.size() < GMapMinLeafSamples)
			{
				continue;
			}

			const std::array<int32, 4>& LeafCell = Carry.Leaves[Leaf];
			if (LeafCell[0] >= Settings.Refine.MapMaxDepth)
			{
				continue;
			}

			++Scored;

			const int32 I[3] = {LeafCell[1], LeafCell[2], LeafCell[3]};
			Vec3 Lo;
			Vec3 Hi;
			CellBox(Frame.PMin, Frame.RootWidth, LeafCell[0], I, Lo, Hi);

			std::vector<const FMapSample*> All;
			All.reserve(PerLeaf[Leaf].Samples.size());
			for (const FMapSample& Sample : PerLeaf[Leaf].Samples)
			{
				All.push_back(&Sample);
			}

			const double Rms = MapFitRms(All, Lo, Hi);
			const double Width = Hi.x() - Lo.x();
			const double GradL2 = MapLeafGradL2(Mesh, V, PerLeaf[Leaf]);
			const double LeafHarm = MapLeafHarm(PerLeaf[Leaf], Harm);
			const bool bOver = Settings.Refine.bMapGateSDHarm ? LeafHarm > HarmTol : MapBeta(Rms, Width, GradL2) > BetaTol;
			if (!bOver)
			{
				UnderHarmed += LeafHarm > HarmTol ? 1 : 0;
				continue;
			}

			++Over;

			const double ChildRms = MapChildFitRms(PerLeaf[Leaf], Lo, Hi);
			if (MapBeta(ChildRms, 0.5 * Width, GradL2) < BetaTol || ChildRms < GMapChildConvergeFrac * Rms)
			{
				if (Already.insert(CellKey(LeafCell[0], LeafCell[1], LeafCell[2], LeafCell[3])).second)
				{
					NewCells.push_back(LeafCell);
					++Marked;
					MarkedHarmed += LeafHarm > HarmTol ? 1 : 0;
					MarkedWorst = std::max(MarkedWorst, LeafHarm);
				}
			}
			else
			{
				++PlateauCount;
				PlateauHarmed += LeafHarm > HarmTol ? 1 : 0;
				PlateauWorst = std::max(PlateauWorst, LeafHarm);
			}
		}

		if (!NewCells.empty())
		{
			Chart.Topology.AddRefineCells(NewCells);
		}

		JOULE_LOG(Display, RefineMap, "%d surface leaves scored: %d over %hs %.3g -> %d marked (+1 level), %d plateau (intra-cell tear)",
			Scored, Over, Settings.Refine.bMapGateSDHarm ? "SD harm" : "beta", Settings.Refine.bMapGateSDHarm ? HarmTol : BetaTol, Marked, PlateauCount);

		if (Harm.bValid)
		{
			JOULE_LOG(Display, RefineMap, "SD harm vs field-live reference: chart median ratio %.3f | leaves worse than %.0f%%: %d marked (worst %.0f%%), %d plateau (worst %.0f%%), %d under beta",
				Harm.MedianRatio, 100.0 * HarmTol, MarkedHarmed, 100.0 * MarkedWorst, PlateauHarmed, 100.0 * PlateauWorst, UnderHarmed);
		}

		return Marked;
	}
}
