// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Voxel/AdaptiveGrid.h"
#include "HAL/Platform.h"

#include <chrono>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	static constexpr int32 GCornerOffsets[8][3] = {{0,0,0},{0,0,1},{0,1,0},{0,1,1},{1,0,0},{1,0,1},{1,1,0},{1,1,1}};
	static constexpr size_t GAdaptParallelMinWork = 1024;
	static constexpr double GPi = 3.14159265358979323846;
	static constexpr double GLeafFitRidge = 1e-9;
	static constexpr int32 GCollarMaxSteps = 6;
	static constexpr double GWeldLocalCells = 2.0;
	static constexpr int32 GWeldLocalRings  = 2;
	static constexpr double GMapNudgeFrac = 0.05;
	static constexpr double GMapFitRidge = 1e-12;
	static constexpr double GMapChildConvergeFrac = 0.5;

	struct FLeaf
	{
		int32 Depth;
		int32 I[3];

		/** Source triangle of every fragment that landed here (tree phase only). */
		std::vector<int32> Tris;

		/** The leaf's 8 corner slot ids, local order a*4+b*2+c; filled by the weld. */
		int32 Corner[8];
	};

	struct FTriGeo
	{
		/** Rest position of corner 0 */
		Vec3 A = Vec3::Zero();

		/** Rest position of corner 1 */
		Vec3 B = Vec3::Zero();

		/** Rest position of corner 2 */
		Vec3 C = Vec3::Zero();

		/** Lower corner of the rest bounding box */
		Vec3 Lo = Vec3::Zero();

		/** Upper corner of the rest bounding box */
		Vec3 Hi = Vec3::Zero();
	};

	struct FFrag
	{
		int32 Tri;
		double Area;
		Vec3 Centroid;
	};

	struct FProlongRow
	{
		std::vector<int32> Master;
		std::vector<double> Weight;
	};

	struct FRefineContext
	{
		const MatX& VRest;
		const MatXi& F;
		const std::vector<double>& TriAreas;
		const std::vector<Vec3>& TriNormals;

		/** Per-triangle rest corners and bounding box */
		const std::vector<FTriGeo>& TriGeo;

		Vec3 PMin = Vec3::Zero();

		/** Root box width (Res / Scale). */
		double RootWidth = 0.0;

		double InvNorm  = 0.0;
		double Tau      = 0.0;
		double ErrFloor = 0.0;
		double EpsAbs   = 0.0;

		/** cos(AdaptMaxNormalDeg); < -1 disables the cone gate. */
		double ConeCos = -2.0;

		int32 MaxDepth = 0;
		int32 MinTri   = 0;
		int32 Patience = 0;

		/** Uniform-depth mode target depth; -1 = use the error gate. */
		int32 ForceDepth = -1;

		/** Fork the octant descent onto the task graph where a subtree is big enough. */
		bool bParallelRefine = false;

		/** Cell -> deepest carried leaf at/below it (depth floor from the carried subdivision). */
		const std::unordered_map<uint64, int32>& CarriedDepth;

		/** 2:1 balance depth requirements, accumulated across passes. */
		const std::unordered_map<uint64, int32>& BalanceFloor;
	};

	struct FRefineTask
	{
		/** Leaves emitted by this walk, in DFS order. */
		std::vector<FLeaf> Leaves;

		/** Clip-polygon scratch, reused across FragmentInBox calls. */
		std::vector<Vec3> ClipScratch;

		/** Non-monotone split count and the worst children/parent excess this walk saw. */
		int32 NonMonotoneCount        = 0;
		double WorstNonMonotoneExcess = 0.0;
	};
	
	using FClock = std::chrono::steady_clock;

	static uint64 CellKey(int32 Depth, int32 X, int32 Y, int32 Z)
	{
		return FFieldLattice::CellKey(Depth, X, Y, Z);
	}

	static uint64 NodeKey(int32 X, int32 Y, int32 Z)
	{
		return (static_cast<uint64>(X) << 40) ^ (static_cast<uint64>(Y) << 20) ^ static_cast<uint64>(Z);
	}

	static double MsBetween(FClock::time_point From, FClock::time_point To)
	{
		return std::chrono::duration<double, std::milli>(To - From).count();
	}

	static void GmatUnit(double X, double Y, double Z, Mat38& OutG)
	{
		int32 Corner = 0;
		for (int32 a = 0; a < 2; ++a)
		{
			const double BasisX = a ? X : 1 - X;
			const double SignX  = a ? 1.0 : -1.0;
			for (int32 b = 0; b < 2; ++b)
			{
				const double BasisY = b ? Y : 1 - Y;
				const double SignY  = b ? 1.0 : -1.0;
				for (int32 c = 0; c < 2; ++c)
				{
					const double BasisZ = c ? Z : 1 - Z;
					const double SignZ  = c ? 1.0 : -1.0;

					OutG(0, Corner) = SignX * BasisY * BasisZ;
					OutG(1, Corner) = SignY * BasisX * BasisZ;
					OutG(2, Corner) = SignZ * BasisX * BasisY;
					++Corner;
				}
			}
		}
	}

	static double LeafFitResidual(const std::vector<Vec3>& TriNormals, const std::vector<FFrag>& Frags, const Vec3& Lo, const Vec3& Hi, double InvNorm)
	{
		const int32 FragCount = static_cast<int32>(Frags.size());
		if (FragCount == 0)
		{
			return 0.0;
		}

		const Vec3 Width = (Hi - Lo).cwiseMax(1e-30);
		Eigen::MatrixXd WeightMat(FragCount, 8);
		Eigen::MatrixXd NormalMat(FragCount, 3);

		for (int32 i = 0; i < FragCount; ++i)
		{
			const Vec3& Normal = TriNormals[Frags[i].Tri];

			// Fragment centroid: inside [Lo,Hi] by construction.
			const Vec3 Centroid = Frags[i].Centroid;

			// sqrt(fragment area): weight by the area PRESENT here.
			const double SqrtArea = std::sqrt(Frags[i].Area);

			Vec3 Frac = ((Centroid - Lo).array() / Width.array()).matrix();
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Frac(Axis) = std::min(1.0, std::max(0.0, Frac(Axis)));
			}

			int32 Corner = 0;
			for (int32 a = 0; a < 2; ++a)
			{
				for (int32 b = 0; b < 2; ++b)
				{
					for (int32 c = 0; c < 2; ++c)
					{
						WeightMat(i, Corner++) = SqrtArea * (a ? Frac(0) : 1 - Frac(0)) * (b ? Frac(1) : 1 - Frac(1)) * (c ? Frac(2) : 1 - Frac(2));
					}
				}
			}

			NormalMat.row(i) = (SqrtArea * Normal).transpose();
		}

		const Eigen::Matrix<double, 8, 8> AtA = WeightMat.transpose() * WeightMat + GLeafFitRidge * Eigen::Matrix<double, 8, 8>::Identity();
		const Eigen::Matrix<double, 8, 3> U = AtA.ldlt().solve(WeightMat.transpose() * NormalMat);

		return (WeightMat * U - NormalMat).squaredNorm() * InvNorm;
	}


	static void CellBox(const Vec3& PMin, double RootWidth, int32 Depth, const int32 I[3], Vec3& OutLo, Vec3& OutHi)
	{
		const double Width = RootWidth / (1LL << Depth);

		for (int32 k = 0; k < 3; ++k)
		{
			OutLo(k) = PMin(k) + I[k] * Width;
			OutHi(k) = OutLo(k) + Width;
		}
	}

	static int32 ClampFineCell(double Q, int32 FineDepth)
	{
		const int32 Cell = static_cast<int32>(std::floor(Q));
		return std::min((1 << FineDepth) - 1, std::max(0, Cell));
	}

	static int32 LeafAtPoint(const std::unordered_map<uint64, int32>& CellLeaf, int32 FineDepth,
	                         const Vec3& PMin, double Scale, int32 Res, const Vec3& P)
	{
		const Vec3 Q = (P - PMin) * Scale * (1 << FineDepth) / Res;
		return FFieldLattice::LeafAtFineCell(CellLeaf, FineDepth, ClampFineCell(Q(0), FineDepth), ClampFineCell(Q(1), FineDepth), ClampFineCell(Q(2), FineDepth));
	}

	static int32 ResolveLeaf(const std::unordered_map<uint64, int32>& CellLeaf, int32 FineDepth,
	                         const Vec3& PMin, double Scale, int32 Res, const std::vector<Vec3>& TriCentroids,
	                         const Vec3& P, int32 Tri, int32& StrandedCount, int32& UnrescuedCount)
	{
		const int32 Leaf = LeafAtPoint(CellLeaf, FineDepth, PMin, Scale, Res, P);
		if (Leaf >= 0)
		{
			return Leaf;
		}

		++StrandedCount;

		const int32 CentroidLeaf = Tri >= 0 ? LeafAtPoint(CellLeaf, FineDepth, PMin, Scale, Res, TriCentroids[Tri]) : -1;
		if (CentroidLeaf >= 0)
		{
			return CentroidLeaf;
		}

		++UnrescuedCount;
		return 0;
	}

	static bool CornerOfLeaf(const FLeaf& Leaf, int32 FineDepth, const int32 P[3], int32& OutCorner)
	{
		const int32 Shift = FineDepth - Leaf.Depth;
		int32 Off[3];
		
		for (int32 k = 0; k < 3; ++k)
		{
			const int32 Lo = Leaf.I[k] << Shift;
			const int32 Hi = (Leaf.I[k] + 1) << Shift;
			
			if (P[k] == Lo)
			{
				Off[k] = 0;
			}
			else if (P[k] == Hi)
			{
				Off[k] = 1;
			}
			else
			{
				return false;
			}
		}

		OutCorner = Off[0] * 4 + Off[1] * 2 + Off[2];
		return true;
	}

	static int32 FindOctantRoot(int32 Parents[8], int32 Octant)
	{
		while (Parents[Octant] != Octant)
		{
			Octant = Parents[Octant] = Parents[Parents[Octant]];
		}

		return Octant;
	}

	static void RequireDepthFloor(std::unordered_map<uint64, int32>& BalanceFloor, const int32 I[3], int32 Depth, int32 Need)
	{
		for (int32 AncestorDepth = 0; AncestorDepth <= Depth; ++AncestorDepth)
		{
			const int32 Shift = Depth - AncestorDepth;
			const uint64 Key = CellKey(AncestorDepth, I[0] >> Shift, I[1] >> Shift, I[2] >> Shift);
			const auto Found = BalanceFloor.find(Key);
			if (Found == BalanceFloor.end() || Found->second < Need)
			{
				BalanceFloor[Key] = Need;
			}
		}
	}

	static const std::unordered_map<int32, double>& ResolveMasters(int32 Node, const std::vector<FProlongRow>& RawRows,
	                                                               const std::vector<char>& IsMaster,
	                                                               const std::vector<int32>& MasterIds,
	                                                               std::vector<std::unordered_map<int32, double>>& Resolved)
	{
		if (!Resolved[Node].empty() || IsMaster[Node])
		{
			if (IsMaster[Node] && Resolved[Node].empty())
			{
				Resolved[Node][MasterIds[Node]] = 1.0;
			}

			return Resolved[Node];
		}

		std::unordered_map<int32, double>& Acc = Resolved[Node];

		for (size_t k = 0; k < RawRows[Node].Master.size(); ++k)
		{
			const int32 Ref = RawRows[Node].Master[k];
			const double Weight = RawRows[Node].Weight[k];
			const std::unordered_map<int32, double>& Sub = ResolveMasters(Ref, RawRows, IsMaster, MasterIds, Resolved);

			for (const auto& [MasterDof, SubWeight] : Sub)
			{
				Acc[MasterDof] += Weight * SubWeight;
			}
		}

		if (Acc.empty())
		{
			// Safety net; should not happen for a well-formed row.
			Acc[0] = 1.0;
		}

		return Acc;
	}

	static double TriRestArea(const MatX& VRest, const MatXi& F, int32 Tri)
	{
		const Vec3 A = VRest.row(F(Tri, 0)).transpose();
		const Vec3 B = VRest.row(F(Tri, 1)).transpose();
		const Vec3 C = VRest.row(F(Tri, 2)).transpose();

		return JOULE::Geometry::TriArea3(A, B, C);
	}

	std::shared_ptr<const FFieldLattice> BuildFieldLattice(FMesh& Mesh);
}
