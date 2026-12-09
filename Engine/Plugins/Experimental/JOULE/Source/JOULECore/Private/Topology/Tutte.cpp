// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Topology/Tutte.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"

#include <Eigen/SparseLU>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <vector>

namespace JOULE
{
	inline constexpr double GDivEps = 1e-30;
	inline constexpr double GTutteLenFloorRel = 1e-3;
	inline constexpr double GTutteResidualRel = 1e-6;
	inline constexpr double GTutteSqueezeRel = 1e-12;
	inline constexpr int32 GTuttePassFloored = 1;
	inline constexpr int32 GTuttePassUniform = 2;
	inline constexpr int32 GTuttePassCount = 3;
	inline constexpr const char* GTuttePassNames[GTuttePassCount] = {"mean-value", "floored mean-value", "uniform"};

	static double AngleAtVertex(const MatX& VRest, int32 A, int32 B, int32 C)
	{
		const Eigen::RowVector3d Edge1 = VRest.row(B) - VRest.row(A);
		const Eigen::RowVector3d Edge2 = VRest.row(C) - VRest.row(A);
		const double CosAngle = Edge1.dot(Edge2) / (Edge1.norm() * Edge2.norm() + GDivEps);

		return std::acos(std::max(-1.0, std::min(1.0, CosAngle)));
	}

	static int32 SqueezedFaces(const FMesh& Mesh, const MatX& BoundaryUv, const MatX& Sol, const std::vector<int32>& Interior)
	{
		MatX Uv = BoundaryUv;
		for (int32 Row = 0; Row < static_cast<int32>(Interior.size()); ++Row)
		{
			Uv.row(Interior[Row]) = Sol.row(Row);
		}

		std::vector<double> Areas(Mesh.NumFaces());
		double AreaSum = 0.0;
		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			const Vec2 A = Uv.row(Mesh.F(Tri, 0)).transpose();
			const Vec2 E1 = Vec2(Uv.row(Mesh.F(Tri, 1)).transpose()) - A;
			const Vec2 E2 = Vec2(Uv.row(Mesh.F(Tri, 2)).transpose()) - A;
			Areas[Tri] = 0.5 * (E1.x() * E2.y() - E1.y() * E2.x());
			AreaSum += std::abs(Areas[Tri]);
		}

		const double Floor = GTutteSqueezeRel * AreaSum / std::max(1, Mesh.NumFaces());
		int32 Squeezed = 0;
		for (const double Area : Areas)
		{
			Squeezed += std::abs(Area) <= Floor ? 1 : 0;
		}

		return Squeezed;
	}

	static double LoopRestLength(const FMesh& Mesh, const std::vector<int32>& Loop)
	{
		double Length = 0.0;
		for (size_t i = 0; i < Loop.size(); ++i)
		{
			Length += (Mesh.VRest.row(Loop[i]) - Mesh.VRest.row(Loop[(i + 1) % Loop.size()])).norm();
		}

		return Length;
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

		// The outer loop is the longest; a hole can still have more vertices
		const std::vector<int32>* Boundary = &Loops[0].Verts;
		double BoundaryLength = LoopRestLength(Mesh, *Boundary);
		for (const FBoundaryLoop& Loop : Loops)
		{
			const double Length = LoopRestLength(Mesh, Loop.Verts);
			if (Length > BoundaryLength)
			{
				Boundary = &Loop.Verts;
				BoundaryLength = Length;
			}
		}

		// Inner loops get a temporary fan vertex each, so the embedding sees a disk
		MatX Rest = Mesh.VRest;
		std::vector<std::array<int32, 3>> Faces(Mesh.NumFaces());
		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			Faces[Tri] = {Mesh.F(Tri, 0), Mesh.F(Tri, 1), Mesh.F(Tri, 2)};
		}

		for (const FBoundaryLoop& Loop : Loops)
		{
			if (&Loop.Verts == Boundary)
			{
				continue;
			}

			const int32 LoopCount = static_cast<int32>(Loop.Verts.size());
			const int32 Fan = static_cast<int32>(Rest.rows());
			Eigen::RowVector3d Centre = Eigen::RowVector3d::Zero();
			for (const int32 Vert : Loop.Verts)
			{
				Centre += Mesh.VRest.row(Vert);
			}

			Rest.conservativeResize(Fan + 1, 3);
			Rest.row(Fan) = Centre / std::max(1, LoopCount);
			for (int32 i = 0; i < LoopCount; ++i)
			{
				Faces.push_back({Loop.Verts[(i + 1) % LoopCount], Loop.Verts[i], Fan});
			}
		}

		const int32 VertCount = static_cast<int32>(Rest.rows());
		std::vector<std::vector<int32>> Neighbors(VertCount);
		for (const std::array<int32, 3>& Face : Faces)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				Neighbors[Face[Corner]].push_back(Face[(Corner + 1) % 3]);
				Neighbors[Face[Corner]].push_back(Face[(Corner + 2) % 3]);
			}
		}

		for (std::vector<int32>& Ring : Neighbors)
		{
			std::sort(Ring.begin(), Ring.end());
			Ring.erase(std::unique(Ring.begin(), Ring.end()), Ring.end());
		}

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

		// A vertex no face uses stays at the origin, out of the system
		for (int32 Vert = 0; Vert < VertCount; ++Vert)
		{
			IsBoundary[Vert] = IsBoundary[Vert] || Neighbors[Vert].empty();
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

			for (const std::array<int32, 3>& Face : Faces)
			{
				const int32 VertA = Face[0];
				const int32 VertB = Face[1];
				const int32 VertC = Face[2];

				const double TanA = std::tan(AngleAtVertex(Rest, VertA, VertB, VertC) / 2);
				const double TanB = std::tan(AngleAtVertex(Rest, VertB, VertC, VertA) / 2);
				const double TanC = std::tan(AngleAtVertex(Rest, VertC, VertA, VertB) / 2);

				TanAcc[{VertA, VertB}] += TanA;
				TanAcc[{VertA, VertC}] += TanA;
				TanAcc[{VertB, VertA}] += TanB;
				TanAcc[{VertB, VertC}] += TanB;
				TanAcc[{VertC, VertA}] += TanC;
				TanAcc[{VertC, VertB}] += TanC;
			}

			std::vector<Trip> Triplets;
			MatX Rhs;
			MatX Sol;
			bool bSolved = false;
			Eigen::SparseLU<SpMat> Solver;

			// Mean-value weights, then floored edge lengths, then uniform; each still a convex embedding
			for (int32 Pass = 0; Pass < GTuttePassCount; ++Pass)
			{
				const bool bUniform = Pass == GTuttePassUniform;
				Triplets.clear();
				Rhs = MatX::Zero(InteriorCount, 2);

				for (int32 Row = 0; Row < InteriorCount; ++Row)
				{
					const int32 Vert = Interior[Row];
					double WeightSum = 0.0;

					double LenFloor = 0.0;
					if (Pass == GTuttePassFloored)
					{
						for (int32 Neighbor : Neighbors[Vert])
						{
							LenFloor += (Rest.row(Vert) - Rest.row(Neighbor)).norm();
						}

						LenFloor *= GTutteLenFloorRel / std::max<size_t>(1, Neighbors[Vert].size());
					}

					for (int32 Neighbor : Neighbors[Vert])
					{
						// Repeated corners make a vertex its own neighbour
						if (Neighbor == Vert)
						{
							continue;
						}

						const double Len = std::max((Rest.row(Vert) - Rest.row(Neighbor)).norm(), LenFloor);
						const double Weight = bUniform ? 1.0 : TanAcc[{Vert, Neighbor}] / (Len + GDivEps);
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

				// An inaccurate factorization counts as a failure too
				SpMat Lii(InteriorCount, InteriorCount);
				Lii.setFromTriplets(Triplets.begin(), Triplets.end());
				Solver.compute(Lii);
				if (Solver.info() == Eigen::Success)
				{
					Sol = Solver.solve(Rhs);
					bSolved = (Lii * Sol - Rhs).norm() <= GTutteResidualRel * std::max(Rhs.norm(), GDivEps);
				}

				// Sliver rest weights can crush faces flat in a solvable system; the next pass starts better
				if (bSolved && Pass < GTuttePassUniform && SqueezedFaces(Mesh, UV, Sol, Interior) > 0)
				{
					JOULE_LOG(
						Warning,
						Tutte,
						"Embedding with %hs weights squeezes faces flat (%d interior verts)",
						GTuttePassNames[Pass],
						InteriorCount
					);
					bSolved = false;
					continue;
				}

				if (bSolved)
				{
					break;
				}

				JOULE_LOG(
					Warning,
					Tutte,
					"Interior Laplacian solve failed with %hs weights (%d interior verts)",
					GTuttePassNames[Pass],
					InteriorCount
				);
			}

			if (!bSolved)
			{
				return EInitTutte::SolveFailed;
			}

			for (int32 Row = 0; Row < InteriorCount; ++Row)
			{
				UV.row(Interior[Row]) = Sol.row(Row);
			}
		}

		Mesh.V = UV.topRows(Mesh.NumVerts());
		Mesh.FixedVerts.clear();
		Mesh.FixedVerts.insert((*Boundary)[0]);

		return EInitTutte::Ok;
	}
}
