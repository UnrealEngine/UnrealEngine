// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Transfer/BackProject/ComponentMatch.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/TriBVH.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <utility>
#include <vector>

static constexpr double GMatchTieRel = 1e-6;
static constexpr int32 GMatchMaxTies = 4;
static constexpr double GMatchAreaFloor = 1e-30;

namespace JOULE
{
	void FMeshComponents::Build(int32 NumVerts, const MatXi& F)
	{
		std::vector<int32> Parent(NumVerts);
		for (int32 Vert = 0; Vert < NumVerts; ++Vert)
		{
			Parent[Vert] = Vert;
		}
		const auto Find = [&Parent](int32 V)
		{
			while (Parent[V] != V)
			{
				Parent[V] = Parent[Parent[V]];
				V = Parent[V];
			}
			return V;
		};

		const int32 NumTris = static_cast<int32>(F.rows());
		for (int32 Tri = 0; Tri < NumTris; ++Tri)
		{
			Parent[Find(F(Tri, 0))] = Find(F(Tri, 1));
			Parent[Find(F(Tri, 1))] = Find(F(Tri, 2));
		}

		OfVert.assign(NumVerts, -1);
		Num = 0;
		std::vector<int32> IdOfRoot(NumVerts, -1);
		for (int32 Vert = 0; Vert < NumVerts; ++Vert)
		{
			const int32 Root = Find(Vert);
			if (IdOfRoot[Root] < 0)
			{
				IdOfRoot[Root] = Num++;
			}
			OfVert[Vert] = IdOfRoot[Root];
		}

		OfTri.resize(NumTris);
		for (int32 Tri = 0; Tri < NumTris; ++Tri)
		{
			OfTri[Tri] = OfVert[F(Tri, 0)];
		}
	}

	FVertexTriangles::FVertexTriangles(const MatXi& F)
	{
		Corners.resize(static_cast<size_t>(F.rows()) * 3);
		for (int32 Tri = 0; Tri < static_cast<int32>(F.rows()); ++Tri)
		{
			Corners[static_cast<size_t>(Tri) * 3] = F(Tri, 0);
			Corners[static_cast<size_t>(Tri) * 3 + 1] = F(Tri, 1);
			Corners[static_cast<size_t>(Tri) * 3 + 2] = F(Tri, 2);
		}
		Index();
	}

	void FVertexTriangles::Index()
	{
		int32 NumVerts = 0;
		for (int32 Vert : Corners)
		{
			NumVerts = std::max(NumVerts, Vert + 1);
		}
		Offset.assign(static_cast<size_t>(NumVerts) + 1, 0);
		for (int32 Vert : Corners)
		{
			++Offset[Vert + 1];
		}
		for (int32 Vert = 0; Vert < NumVerts; ++Vert)
		{
			Offset[Vert + 1] += Offset[Vert];
		}
		Tris.resize(Offset.back());
		std::vector<int32> Fill(Offset.begin(), Offset.end() - 1);
		for (int32 Tri = 0; Tri < NumTris(); ++Tri)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Tris[Fill[Corner(Tri, k)]++] = Tri;
			}
		}
	}

	int32 FVertexTriangles::EdgeCorners(int32 Tri, int32 A, int32 B) const
	{
		int32 Count = 0;
		for (int32 k = 0; k < 3; ++k)
		{
			const int32 U = Corner(Tri, k);
			const int32 V = Corner(Tri, (k + 1) % 3);
			Count += (U == A && V == B) || (U == B && V == A) ? 1 : 0;
		}

		return Count;
	}

	bool FVertexTriangles::Traverses(int32 Tri, int32 A, int32 B) const
	{
		for (int32 k = 0; k < 3; ++k)
		{
			if (Corner(Tri, k) == A && Corner(Tri, (k + 1) % 3) == B)
			{
				return true;
			}
		}

		return false;
	}

	std::vector<double> ConsistentWindingSigns(const MatXi& F, int32& OutNumFlipped)
	{
		const int32 NumTris = static_cast<int32>(F.rows());
		const FVertexTriangles Incident(F);

		// Per corner: the one triangle across that edge (-1 unless exactly two share it) and whether it
		// traverses the edge the same way (a winding conflict)
		std::vector<int32> Across(static_cast<size_t>(NumTris) * 3, -1);
		std::vector<char> SameWay(Across.size(), 0);
		for (int32 Tri = 0; Tri < NumTris; ++Tri)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 A = F(Tri, Corner);
				const int32 B = F(Tri, (Corner + 1) % 3);
				int32 Other = -1;
				int32 Count = 0;
				for (int32 Candidate : Incident.TrisOf(A))
				{
					const int32 Corners = Incident.EdgeCorners(Candidate, A, B);
					Count += Corners;
					Other = Corners > 0 && Candidate != Tri ? Candidate : Other;
				}
				if (Count == 2 && Other >= 0)
				{
					const size_t Slot = static_cast<size_t>(Tri) * 3 + Corner;
					Across[Slot] = Other;
					SameWay[Slot] = Incident.Traverses(Other, A, B) ? 1 : 0;
				}
			}
		}

		std::vector<double> Sign(NumTris, 0.0);
		std::vector<int32> Stack;
		OutNumFlipped = 0;
		for (int32 Seed = 0; Seed < NumTris; ++Seed)
		{
			if (Sign[Seed] != 0.0)
			{
				continue;
			}

			Sign[Seed] = 1.0;
			Stack.assign(1, Seed);
			while (!Stack.empty())
			{
				const int32 Tri = Stack.back();
				Stack.pop_back();
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const size_t Slot = static_cast<size_t>(Tri) * 3 + Corner;
					const int32 Other = Across[Slot];
					if (Other < 0 || Sign[Other] != 0.0)
					{
						continue;
					}

					// Consistent neighbours traverse the shared edge in opposite directions
					Sign[Other] = SameWay[Slot] ? -Sign[Tri] : Sign[Tri];
					OutNumFlipped += Sign[Other] != Sign[Tri] ? 1 : 0;
					Stack.push_back(Other);
				}
			}
		}

		return Sign;
	}

	void FComponentMatch::BuildComponents(int32 NumFineVerts, const MatXi& FineF, int32 NumCoarseVerts, const MatXi& CoarseF)
	{
		Fine.Build(NumFineVerts, FineF);
		Coarse.Build(NumCoarseVerts, CoarseF);
	}

	static std::vector<double> ComponentAreas(const FMeshComponents& Components, const MatX& Rest, const MatXi& F)
	{
		std::vector<double> Areas(Components.Num, 0.0);
		for (int32 Tri = 0; Tri < static_cast<int32>(F.rows()); ++Tri)
		{
			const Vec3 A = Rest.row(F(Tri, 0)).transpose();
			const Vec3 B = Rest.row(F(Tri, 1)).transpose();
			const Vec3 C = Rest.row(F(Tri, 2)).transpose();
			Areas[Components.OfTri[Tri]] += 0.5 * (B - A).cross(C - A).norm();
		}

		return Areas;
	}

	void FComponentMatch::Build(const MatX& CoarseRest, const MatXi& CoarseF, const MatX& FineRest, const MatXi& FineF, const FTriBVH* FineAllBvh)
	{
		if (Fine.Num == 1)
		{
			FineOfCoarse.assign(Coarse.Num, 0);
			NumCoarseFacesOf.assign(1, static_cast<int32>(CoarseF.rows()));
			return;
		}

		// A coarse vertex votes for every fine piece as close as the closest: pieces lying on one another share
		// positions, and the first triangle the tree returns would hand a floater to the surface under it
		const double TieDist = GMatchTieRel * (CoarseRest.colwise().maxCoeff() - CoarseRest.colwise().minCoeff()).norm();
		std::vector<std::map<int32, int32>> Votes(Coarse.Num);
		for (int32 Vert = 0; Vert < static_cast<int32>(CoarseRest.rows()); ++Vert)
		{
			const Vec3 P = CoarseRest.row(Vert).transpose();
			int32 Tri = -1;
			Vec3 Bary;
			double DistSq = 0.0;
			if (FineAllBvh == nullptr || !FineAllBvh->ClosestNear(P, Tri, Bary, DistSq))
			{
				continue;
			}

			const double Limit = std::sqrt(DistSq) + TieDist;
			std::vector<int32> Tied = {Fine.OfTri[Tri]};
			for (int32 Round = 0; Round < GMatchMaxTies; ++Round)
			{
				int32 Other = -1;
				double OtherDistSq = 0.0;
				const auto NotTied = [this, &Tied](int32 Face)
				{
					return std::find(Tied.begin(), Tied.end(), Fine.OfTri[Face]) == Tied.end();
				};

				if (!FineAllBvh->ClosestWhere(P, NotTied, Other, Bary, OtherDistSq, Limit * Limit))
				{
					break;
				}

				Tied.push_back(Fine.OfTri[Other]);
			}

			for (const int32 Piece : Tied)
			{
				++Votes[Coarse.OfVert[Vert]][Piece];
			}
		}

		// Most votes wins; among tied pieces the one whose area the coarse piece approximates
		const std::vector<double> FineAreas = ComponentAreas(Fine, FineRest, FineF);
		const std::vector<double> CoarseAreas = ComponentAreas(Coarse, CoarseRest, CoarseF);
		FineOfCoarse.assign(Coarse.Num, -1);
		for (int32 CoarseComponent = 0; CoarseComponent < Coarse.Num; ++CoarseComponent)
		{
			int32 Best = -1;
			double BestMismatch = 0.0;
			for (const std::pair<const int32, int32>& Entry : Votes[CoarseComponent])
			{
				const double Mismatch = std::abs(std::log(std::max(FineAreas[Entry.first], GMatchAreaFloor) / std::max(CoarseAreas[CoarseComponent], GMatchAreaFloor)));
				if (Best < 0 || Entry.second > Votes[CoarseComponent][Best] || (Entry.second == Votes[CoarseComponent][Best] && Mismatch < BestMismatch))
				{
					Best = Entry.first;
					BestMismatch = Mismatch;
				}
			}
			FineOfCoarse[CoarseComponent] = Best;
		}

		NumCoarseFacesOf.assign(Fine.Num, 0);
		for (int32 Face = 0; Face < static_cast<int32>(CoarseF.rows()); ++Face)
		{
			const int32 FineComponent = FineOfCoarse[Coarse.OfTri[Face]];
			if (FineComponent >= 0)
			{
				++NumCoarseFacesOf[FineComponent];
			}
		}
	}
}
