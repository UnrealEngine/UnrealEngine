// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Topology/Tutte.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/ChartField.h"
#include "JOULECore/Internal/JOULE/Mesh/FieldTopology.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"

#include <Eigen/SparseLU>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <vector>

namespace JOULE
{
	inline constexpr double GDivEps = 1e-30;
	inline constexpr double GStiffFactor           = 1e4;
	inline constexpr double GIllConditionedArea    = 1e-14;
	inline constexpr double GDegenerateArea        = 1e-16;
	inline constexpr int32  GConformTutteMaxPasses = 32;

	static double AngleAtVertex(const MatX& VRest, int32 A, int32 B, int32 C)
	{
		const Eigen::RowVector3d Edge1 = VRest.row(B) - VRest.row(A);
		const Eigen::RowVector3d Edge2 = VRest.row(C) - VRest.row(A);
		const double CosAngle = Edge1.dot(Edge2) / (Edge1.norm() * Edge2.norm() + GDivEps);

		return std::acos(std::max(-1.0, std::min(1.0, CosAngle)));
	}

	EInitTutte InitTutte(FMesh& Mesh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(InitTutte);
		static const double GPi = std::acos(-1.0);

		// Must have a boundary  loop
		std::vector<FBoundaryLoop> Loops = BoundaryLoops(Mesh);
		if (Loops.empty())
		{
			JOULE_LOG(Error, Tutte, "Failed to initialize mesh with %u faces", Mesh.NumFaces());
			return EInitTutte::NoBoundary;
		}

		// Pick the first one
		const std::vector<int32>* Boundary = &Loops[0].Verts;
		for (const FBoundaryLoop& Loop : Loops)
		{
			if (Loop.Verts.size() > Boundary->size())
			{
				Boundary = &Loop.Verts;
			}
		}

		const int32 VertCount = Mesh.NumVerts();
		const int32 BoundaryCount = static_cast<int32>(Boundary->size());
		MatX UV = MatX::Zero(VertCount, 2);

		std::vector<double> ArcLenAcc(BoundaryCount, 0.0);
		double TotalLen = 0.0;

		for (int32 i = 0; i < BoundaryCount; ++i)
		{
			const int32 VertA = (*Boundary)[i];
			const int32 VertB = (*Boundary)[(i + 1) % BoundaryCount];
			const double SegLen = (Mesh.VRest.row(VertA) - Mesh.VRest.row(VertB)).norm();

			if (i + 1 < BoundaryCount)
			{
				ArcLenAcc[i + 1] = ArcLenAcc[i] + SegLen;
			}
			TotalLen += SegLen;
		}

		const double Radius = TotalLen / (2.0 * GPi);

		for (int32 i = 0; i < BoundaryCount; ++i)
		{
			const double Angle = ArcLenAcc[i] * 2.0 * GPi / TotalLen;
			const int32 Vert = (*Boundary)[i];
			UV(Vert, 0) = Radius * std::cos(Angle);
			UV(Vert, 1) = Radius * std::sin(Angle);
		}

		std::vector<char> IsBoundary(VertCount, 0);
		for (int32 Vert : *Boundary)
		{
			IsBoundary[Vert] = 1;
		}

		std::vector<int32> Interior;
		std::vector<int32> InteriorIndex(VertCount, -1);

		for (int32 Vert = 0; Vert < VertCount; ++Vert)
		{
			if (!IsBoundary[Vert])
			{
				InteriorIndex[Vert] = static_cast<int32>(Interior.size());
				Interior.push_back(Vert);
			}
		}

		const int32 InteriorCount = static_cast<int32>(Interior.size());
		if (InteriorCount > 0)
		{
			std::map<FEdge, double> TanAcc;

			for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
			{
				const int32 VertA = Mesh.F(Tri, 0);
				const int32 VertB = Mesh.F(Tri, 1);
				const int32 VertC = Mesh.F(Tri, 2);

				const double TanA = std::tan(AngleAtVertex(Mesh.VRest, VertA, VertB, VertC) / 2);
				const double TanB = std::tan(AngleAtVertex(Mesh.VRest, VertB, VertC, VertA) / 2);
				const double TanC = std::tan(AngleAtVertex(Mesh.VRest, VertC, VertA, VertB) / 2);

				TanAcc[{VertA, VertB}] += TanA;
				TanAcc[{VertA, VertC}] += TanA;
				TanAcc[{VertB, VertA}] += TanB;
				TanAcc[{VertB, VertC}] += TanB;
				TanAcc[{VertC, VertA}] += TanC;
				TanAcc[{VertC, VertB}] += TanC;
			}

			std::vector<Trip> Triplets;
			MatX Rhs = MatX::Zero(InteriorCount, 2);

			for (int32 Row = 0; Row < InteriorCount; ++Row)
			{
				const int32 Vert = Interior[Row];
				double WeightSum = 0.0;

				for (int32 Neighbor : Mesh.VNeighbor[Vert])
				{
					const double Len = (Mesh.VRest.row(Vert) - Mesh.VRest.row(Neighbor)).norm();
					const double Weight = TanAcc[{Vert, Neighbor}] / (Len + GDivEps);
					WeightSum += Weight;

					if (IsBoundary[Neighbor])
					{
						Rhs.row(Row) += Weight * UV.row(Neighbor);
					}
					else
					{
						Triplets.emplace_back(Row, InteriorIndex[Neighbor], -Weight);
					}
				}

				Triplets.emplace_back(Row, Row, WeightSum);
			}

			SpMat Lii(InteriorCount, InteriorCount);
			Lii.setFromTriplets(Triplets.begin(), Triplets.end());

			Eigen::SparseLU<SpMat> Solver;
			Solver.compute(Lii);
			if (Solver.info() != Eigen::Success)
			{
				JOULE_LOG(Error, Tutte, "Interior Laplacian solve failed (%d interior verts)", InteriorCount);
				return EInitTutte::SolveFailed;
			}

			const MatX Sol = Solver.solve(Rhs);

			for (int32 Row = 0; Row < InteriorCount; ++Row)
			{
				UV.row(Interior[Row]) = Sol.row(Row);
			}
		}

		Mesh.V = UV;
		Mesh.FixedVerts.clear();
		Mesh.FixedVerts.insert((*Boundary)[0]);

		return EInitTutte::Ok;
	}

	struct FConformEdgeKey
	{
		/** Lower vertex id */
		int32 U = 0;

		/** Higher vertex id */
		int32 V = 0;

		bool operator<(const FConformEdgeKey& Rhs) const
		{
			return U < Rhs.U || (!(Rhs.U < U) && V < Rhs.V);
		}
	};

	int32 ConformTutteConditioning(FChart& Chart)
	{
		FMesh& Mesh = Chart.Mesh;
		FFieldTopology& Topology = Chart.Topology;
		const int32 NumF0 = Mesh.NumFaces();
		if (NumF0 == 0)
		{
			return 0;
		}

		const auto Stiffness = [&](int32 Tri) -> double
		{
			const Vec3 A = Mesh.VRest.row(Mesh.F(Tri, 0));
			const Vec3 B = Mesh.VRest.row(Mesh.F(Tri, 1));
			const Vec3 C = Mesh.VRest.row(Mesh.F(Tri, 2));
			const double Area = 0.5 * (B - A).cross(C - A).norm();
			if (Area <= 0.0) { return std::numeric_limits<double>::max(); }
			const double MaxEdge2 = std::max((B - A).squaredNorm(), std::max((C - B).squaredNorm(), (A - C).squaredNorm()));
			return MaxEdge2 / (Area * Area);
		};

		std::vector<double> AllStiff;
		AllStiff.reserve(NumF0);
		for (int32 Tri = 0; Tri < NumF0; ++Tri) { AllStiff.push_back(Stiffness(Tri)); }

		std::nth_element(AllStiff.begin(), AllStiff.begin() + AllStiff.size() / 2, AllStiff.end());
		const double MedianStiff = AllStiff.empty() ? 0.0 : AllStiff[AllStiff.size() / 2];
		const double StiffCap = MedianStiff * GStiffFactor;

		const auto IsIllConditioned = [&](int32 Tri) -> bool
		{
			const Vec3 A = Mesh.VRest.row(Mesh.F(Tri, 0));
			const Vec3 B = Mesh.VRest.row(Mesh.F(Tri, 1));
			const Vec3 C = Mesh.VRest.row(Mesh.F(Tri, 2));
			const double Area = 0.5 * (B - A).cross(C - A).norm();
			return Area < GIllConditionedArea || (StiffCap > 0.0 && Stiffness(Tri) > StiffCap);
		};

		int32 TotalCollapsed = 0;
		int32 LastSkipped = 0;

		for (int32 Pass = 0; Pass < GConformTutteMaxPasses; ++Pass)
		{
			const int32 NumV = Mesh.NumVerts();
			const int32 NumF = Mesh.NumFaces();

			std::vector<std::vector<int32>> V2F(NumV);
			std::map<FConformEdgeKey, std::vector<int32>> E2F;

			for (int32 Tri = 0; Tri < NumF; ++Tri)
			{
				for (int32 k = 0; k < 3; ++k)
				{
					const int32 A = Mesh.F(Tri, k);
					const int32 B = Mesh.F(Tri, (k + 1) % 3);
					V2F[A].push_back(Tri);
					E2F[{std::min(A, B), std::max(A, B)}].push_back(Tri);
				}
			}

			std::vector<char> IsBnd(NumV, 0);

			for (const auto& [EdgeKey, EdgeFaces] : E2F)
			{
				if (EdgeFaces.size() == 1)
				{
					IsBnd[EdgeKey.U] = 1;
					IsBnd[EdgeKey.V] = 1;
				}
			}

			const auto Ring = [&](int32 Vert, std::set<int32>& OutRing)
			{
				for (int32 Face : V2F[Vert])
				{
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						const int32 Nbr = Mesh.F(Face, Corner);
						if (Nbr != Vert) { OutRing.insert(Nbr); }
					}
				}
			};

			std::vector<int32> Remap(NumV);
			for (int32 Vert = 0; Vert < NumV; ++Vert) { Remap[Vert] = Vert; }

			// 1-ring lock => collapses in a pass stay independent
			std::vector<char> Touched(NumV, 0);
			int32 Collapsed = 0;
			int32 Skipped = 0;

			for (int32 Tri = 0; Tri < NumF; ++Tri)
			{
				if (!IsIllConditioned(Tri))
				{
					continue;
				}

				std::array<int32, 3> Order = {0, 1, 2};
				std::array<double, 3> ELen;
				for (int32 k = 0; k < 3; ++k)
				{
					ELen[k] = (Mesh.VRest.row(Mesh.F(Tri, k)) - Mesh.VRest.row(Mesh.F(Tri, (k + 1) % 3))).squaredNorm();
				}

				std::sort(Order.begin(), Order.end(), [&](int32 A, int32 B) { return ELen[A] < ELen[B]; });

				bool bCollapsedThis = false;
				for (int32 OrderIdx = 0; OrderIdx < 3 && !bCollapsedThis; ++OrderIdx)
				{
					const int32 U = Mesh.F(Tri, Order[OrderIdx]);
					const int32 W = Mesh.F(Tri, (Order[OrderIdx] + 1) % 3);

					if (Touched[U] || Touched[W])
					{
						continue;
					}

					if (IsBnd[U] != IsBnd[W])
					{
						continue;
					}

					const auto EF = E2F.find({std::min(U, W), std::max(U, W)});
					if (EF == E2F.end())
					{
						continue;
					}

					const std::vector<int32>& Fs = EF->second;
					const bool bBndEdge = IsBnd[U] && IsBnd[W];

					if (bBndEdge ? (Fs.size() != 1) : (Fs.size() != 2))
					{
						continue;
					}

					std::set<int32> RU, RW;
					Ring(U, RU);
					Ring(W, RW);
					std::vector<int32> Shared;
					std::set_intersection(RU.begin(), RU.end(), RW.begin(), RW.end(), std::back_inserter(Shared));

					std::set<int32> Opp;
					for (int32 Face : Fs)
					{
						for (int32 Corner = 0; Corner < 3; ++Corner)
						{
							const int32 OppVert = Mesh.F(Face, Corner);
							if (OppVert != U && OppVert != W)
							{
								Opp.insert(OppVert);
							}
						}
					}

					if (Shared.size() != Opp.size() || !std::equal(Shared.begin(), Shared.end(), Opp.begin()))
					{
						continue;
					}

					// Keep the pinned endpoint if either is pinned (boundary class already equal); else keep U.
					int32 Keep = U, Gone = W;
					if (Mesh.FixedVerts.count(W) && !Mesh.FixedVerts.count(U))
					{
						Keep = W;
						Gone = U;
					}

					bool bBad = false;
					for (int32 Face : V2F[Gone])
					{
						if (std::find(Fs.begin(), Fs.end(), Face) != Fs.end())
						{
							continue;
						}

						std::array<int32, 3> Nt = {Mesh.F(Face, 0), Mesh.F(Face, 1), Mesh.F(Face, 2)};
						for (int32 Corner = 0; Corner < 3; ++Corner) { if (Nt[Corner] == Gone) { Nt[Corner] = Keep; } }
						if (Nt[0] == Nt[1] || Nt[1] == Nt[2] || Nt[0] == Nt[2])
						{
							bBad = true; break;
						}

						const Vec3 A = Mesh.VRest.row(Nt[0]);
						const Vec3 B = Mesh.VRest.row(Nt[1]);
						const Vec3 C = Mesh.VRest.row(Nt[2]);
						const Vec3 Nn = (B - A).cross(C - A);
						const double Area = 0.5 * Nn.norm();

						if (Area < GDegenerateArea)
						{
							bBad = true;
							break;
						}

						const double MaxEdge2 = std::max((B - A).squaredNorm(), std::max((C - B).squaredNorm(), (A - C).squaredNorm()));
						if (MaxEdge2 > 0.0 && Area >= Geometry::GWellShapedAreaRel * MaxEdge2)
						{
							const Vec3 O0 = Mesh.VRest.row(Mesh.F(Face, 0));
							const Vec3 O1 = Mesh.VRest.row(Mesh.F(Face, 1));
							const Vec3 O2 = Mesh.VRest.row(Mesh.F(Face, 2));

							if (Nn.dot((O1 - O0).cross(O2 - O0)) <= 0.0)
							{
								bBad = true;
								break;
							}
						}
					}

					if (bBad)
					{
						continue;
					}

					Remap[Gone] = Keep;
					const std::map<int32, std::array<int32, 3>>::const_iterator Ov = Topology.VoxOverrides().find(Gone);
					if (Ov != Topology.VoxOverrides().end() && !Topology.VoxOverrides().count(Keep))
					{
						Topology.SetVoxOverride(Keep, Ov->second);
					}

					Touched[U] = 1;
					Touched[W] = 1;
					for (int32 Nbr : RU) { Touched[Nbr] = 1; }
					for (int32 Nbr : RW) { Touched[Nbr] = 1; }

					++Collapsed;
					bCollapsedThis = true;
				}

				if (!bCollapsedThis)
				{
					++Skipped;
				}
			}

			LastSkipped = Skipped;

			if (Collapsed == 0)
			{
				break;
			}

			// Apply the pass's remap: rebuild F (drop collapsed faces), compact verts + all vertex-indexed arrays.
			std::vector<std::array<int32, 3>> Kept;
			Kept.reserve(NumF);

			for (int32 Tri = 0; Tri < NumF; ++Tri)
			{
				const int32 A = Remap[Mesh.F(Tri, 0)];
				const int32 B = Remap[Mesh.F(Tri, 1)];
				const int32 C = Remap[Mesh.F(Tri, 2)];
				if (A == B || B == C || A == C)
				{
					continue;
				}

				Kept.push_back({A, B, C});
			}

			std::vector<int32> NewIdx(NumV, -1);
			int32 NumNew = 0;

			for (const std::array<int32, 3>& KeptTri : Kept)
			{
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					if (NewIdx[KeptTri[Corner]] < 0)
					{
						NewIdx[KeptTri[Corner]] = NumNew++;
					}
				}
			}

			MatX NewRest(NumNew, 3);
			const bool bHasUv = (Mesh.V.rows() == NumV && Mesh.V.cols() == 2);
			MatX NewUv;
			if (bHasUv)
			{
				NewUv.resize(NumNew, 2);
			}

			const bool bHasOrigin = (Mesh.Origin.size() == NumV);

			VecXi NewOrigin;
			if (bHasOrigin)
			{
				NewOrigin.resize(NumNew);
			}

			for (int32 Vert = 0; Vert < NumV; ++Vert)
			{
				if (NewIdx[Vert] >= 0)
				{
					NewRest.row(NewIdx[Vert]) = Mesh.VRest.row(Vert);
					if (bHasUv) { NewUv.row(NewIdx[Vert]) = Mesh.V.row(Vert); }
					if (bHasOrigin) { NewOrigin(NewIdx[Vert]) = Mesh.Origin(Vert); }
				}
			}

			MatXi NewF(static_cast<int32>(Kept.size()), 3);

			for (size_t Tri = 0; Tri < Kept.size(); ++Tri)
			{
				NewF.row(static_cast<int32>(Tri)) << NewIdx[Kept[Tri][0]], NewIdx[Kept[Tri][1]], NewIdx[Kept[Tri][2]];
			}

			std::set<int32> NewFixed;

			for (int32 Vert : Mesh.FixedVerts)
			{
				if (Vert >= 0 && Vert < NumV && NewIdx[Vert] >= 0)
				{
					NewFixed.insert(NewIdx[Vert]);
				}
			}

			// The overrides follow the kept vertices
			std::vector<int32> NewToOld(NumNew, -1);
			for (int32 Vert = 0; Vert < NumV; ++Vert)
			{
				if (NewIdx[Vert] >= 0)
				{
					NewToOld[NewIdx[Vert]] = Vert;
				}
			}

			Mesh.VRest = NewRest;
			if (bHasUv)
			{
				Mesh.V = NewUv;
			}

			if (bHasOrigin)
			{
				Mesh.Origin = NewOrigin;
			}

			Mesh.F = NewF;
			Mesh.FixedVerts = NewFixed.empty() ? std::set<int32>{0} : NewFixed;
			Topology.Remap(NewToOld);

			Chart.Field.Invalidate(EFieldInvalidate::TopologyChanged);
			Mesh.ComputeFeatures();

			TotalCollapsed += Collapsed;
		}

		if (TotalCollapsed > 0 || LastSkipped > 0)
		{
			JOULE_LOG(
				Display, TutteConditioning,
				"Collapsed %d ill-conditioned tri(s) (median stiffness %.2e, cap %.2e; %d left: link-blocked / would fold a well-shaped face)",
				TotalCollapsed, MedianStiff, StiffCap, LastSkipped);
		}

		return TotalCollapsed;
	}
}
