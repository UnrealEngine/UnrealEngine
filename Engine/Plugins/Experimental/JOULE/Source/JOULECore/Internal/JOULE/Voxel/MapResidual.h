// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Voxel/LatticeCore.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
	int32 RefineOnMapResidual(const FBuildContext& Ctx, FMesh& Mesh, const MatX& V)
	{
		const FJOULEConfig& Settings = Ctx.Config;
		if (Mesh.Field.Leaves.empty() || V.rows() != Mesh.VRest.rows() || V.cols() < 2)
		{
			return 0;
		}

		const Vec3 PMin        = Mesh.Field.LeavesPMin;
		const double RootWidth = Mesh.Field.LeavesRes / Mesh.Field.LeavesScale;
		const double Tol       = Settings.Refine.MapTol;
		const int32 LeafCount  = static_cast<int32>(Mesh.Field.Leaves.size());

		int32 MaxLeafDepth = 0;
		std::unordered_map<uint64, int32> LeafAt;
		LeafAt.reserve(LeafCount);

		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			const std::array<int32, 4>& LeafCell = Mesh.Field.Leaves[Leaf];
			LeafAt[CellKey(LeafCell[0], LeafCell[1], LeafCell[2], LeafCell[3])] = Leaf;
			MaxLeafDepth = std::max(MaxLeafDepth, LeafCell[0]);
		}

		const double FineWidth = RootWidth / static_cast<double>(1 << MaxLeafDepth);
		const int32 FineCells  = 1 << MaxLeafDepth;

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
		};

		/** The map samples landing in one leaf */
		struct FLeafSamples
		{
			/** Samples whose nudged position resolves to this leaf */
			std::vector<FMapSample> Samples;
		};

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
				const Vec3 ToCentroid = Centroid - Sample.P;
				const double Len = ToCentroid.norm();
				Sample.Nudged = Sample.P + (Len > 1e-12 ? Vec3(ToCentroid / Len * FineWidth * GMapNudgeFrac) : Vec3::Zero());

				int32 Cell[3];
				bool bInside = true;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					Cell[Axis] = static_cast<int32>(std::floor((Sample.Nudged(Axis) - PMin(Axis)) / FineWidth));
					bInside = bInside && Cell[Axis] >= 0 && Cell[Axis] < FineCells;
				}

				if (!bInside)
				{
					continue;
				}

				for (int32 Depth = MaxLeafDepth; Depth >= 0; --Depth)
				{
					const int32 Shift = MaxLeafDepth - Depth;
					const auto Found = LeafAt.find(CellKey(Depth, Cell[0] >> Shift, Cell[1] >> Shift, Cell[2] >> Shift));
					if (Found != LeafAt.end())
					{
						PerLeaf[Found->second].Samples.push_back(Sample);
						break;
					}
				}
			}
		}

		const auto FitRms = [](const std::vector<const FMapSample*>& Samples, const Vec3& Lo, const Vec3& Hi) -> double
		{
			if (Samples.size() < 4)
			{
				return 0.0;
			}

			Eigen::Matrix<double, 8, 8> AtA = GMapFitRidge * Eigen::Matrix<double, 8, 8>::Identity();
			Eigen::Matrix<double, 8, 2> Rhs = Eigen::Matrix<double, 8, 2>::Zero();
			const Vec3 Extent = (Hi - Lo).cwiseMax(1e-30);

			const auto EvalBasis = [&](const Vec3& P, double OutBasis[8])
			{
				const Vec3 X = (P - Lo).cwiseQuotient(Extent);
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					OutBasis[Corner] = ((Corner & 4) ? X(0) : 1.0 - X(0)) * ((Corner & 2) ? X(1) : 1.0 - X(1)) * ((Corner & 1) ? X(2) : 1.0 - X(2));
				}
			};

			for (const FMapSample* Sample : Samples)
			{
				double Basis[8];
				EvalBasis(Sample->P, Basis);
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
				EvalBasis(Sample->P, Basis);

				double ErrSq = 0.0;
				for (int32 Channel = 0; Channel < 2; ++Channel)
				{
					double Fit = 0.0;
					for (int32 Corner = 0; Corner < 8; ++Corner)
					{
						Fit += Basis[Corner] * Coef(Corner, Channel);
					}
					const double Err = Sample->Uv(Channel) - Fit;
					ErrSq += Err * Err;
				}
				Num += Sample->Weight * ErrSq;
				Den += Sample->Weight;
			}

			return Den > 0.0 ? std::sqrt(Num / Den) : 0.0;
		};

		std::set<uint64> Already;
		for (const std::array<int32, 4>& Refine : Mesh.Field.RefineCells)
		{
			Already.insert(CellKey(Refine[0], Refine[1], Refine[2], Refine[3]));
		}

		int32 Scored       = 0;
		int32 Over         = 0;
		int32 Marked       = 0;
		int32 PlateauCount = 0;

		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			if (PerLeaf[Leaf].Samples.size() < 4)
			{
				continue;
			}

			++Scored;

			const std::array<int32, 4>& LeafCell = Mesh.Field.Leaves[Leaf];
			const int32 I[3] = {LeafCell[1], LeafCell[2], LeafCell[3]};
			Vec3 Lo;
			Vec3 Hi;
			CellBox(PMin, RootWidth, LeafCell[0], I, Lo, Hi);

			std::vector<const FMapSample*> All;
			All.reserve(PerLeaf[Leaf].Samples.size());
			for (const FMapSample& Sample : PerLeaf[Leaf].Samples)
			{
				All.push_back(&Sample);
			}

			const double Rms = FitRms(All, Lo, Hi);
			if (Rms <= Tol)
			{
				continue;
			}

			++Over;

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

				for (const FMapSample& Sample : PerLeaf[Leaf].Samples)
				{
					if ((Sample.Nudged.array() >= ChildLo.array() - 1e-12).all()
					    && (Sample.Nudged.array() <= ChildHi.array() + 1e-12).all())
					{
						Subset.push_back(&Sample);
						SubsetWeight += Sample.Weight;
					}
				}

				const double ChildRms = FitRms(Subset, ChildLo, ChildHi);
				Num += ChildRms * ChildRms * SubsetWeight;
				Den += SubsetWeight;
			}

			const double ChildRms = Den > 0.0 ? std::sqrt(Num / Den) : 0.0;
			if (ChildRms < Tol || ChildRms < GMapChildConvergeFrac * Rms)
			{
				if (Already.insert(CellKey(LeafCell[0], LeafCell[1], LeafCell[2], LeafCell[3])).second)
				{
					Mesh.Field.RefineCells.push_back(LeafCell);
					++Marked;
				}
			}
			else
			{
				++PlateauCount;
			}
		}

		JOULE_LOG(Display, RefineMap, "%d surface leaves scored: %d over tol %.4g -> %d marked (+1 level), %d plateau (intra-cell tear)",
			Scored, Over, Tol, Marked, PlateauCount);

		return Marked;
	}
}
