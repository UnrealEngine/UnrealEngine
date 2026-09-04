// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Transfer/TriBVH.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <map>
#include <vector>

namespace JOULE
{
	struct FMeshComponents
	{
		void Build(int32 NumVerts, const MatXi& F)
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

		/** Vertex -> component */
		std::vector<int32> OfVert;

		/** Triangle -> component */
		std::vector<int32> OfTri;

		/** Number of components */
		int32 Num = 0;
	};

	struct FVertexTriangles
	{
		struct FRange
		{
			const int32* begin() const
			{
				return Begin;
			}

			const int32* end() const
			{
				return End;
			}

			/** First incident triangle */
			const int32* Begin;

			/** One past the last */
			const int32* End;
		};

		explicit FVertexTriangles(const MatXi& F)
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

		explicit FVertexTriangles(std::vector<int32> InCorners)
			: Corners(std::move(InCorners))
		{
			Index();
		}

		int32 NumTris() const
		{
			return static_cast<int32>(Corners.size() / 3);
		}

		int32 Corner(int32 Tri, int32 K) const
		{
			return Corners[static_cast<size_t>(Tri) * 3 + K];
		}

		void Index()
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

		FRange TrisOf(int32 Vert) const
		{
			return FRange{Tris.data() + Offset[Vert], Tris.data() + Offset[Vert + 1]};
		}

		int32 EdgeCorners(int32 Tri, int32 A, int32 B) const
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

		bool Traverses(int32 Tri, int32 A, int32 B) const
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

		int32 EdgeCount(int32 A, int32 B) const
		{
			int32 Count = 0;
			for (int32 Tri : TrisOf(A))
			{
				Count += EdgeCorners(Tri, A, B);
			}

			return Count;
		}

		/** Three vertex ids per triangle */
		std::vector<int32> Corners;

		/** Vertex -> start of its run in Tris (one past the last vertex closes it) */
		std::vector<int32> Offset;

		/** Incident triangles, grouped by vertex */
		std::vector<int32> Tris;
	};

	inline std::vector<double> ConsistentWindingSigns(const MatXi& F, int32& OutNumFlipped)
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

	struct FComponentMatch
	{
		void BuildComponents(int32 NumFineVerts, const MatXi& FineF, int32 NumCoarseVerts, const MatXi& CoarseF)
		{
			Fine.Build(NumFineVerts, FineF);
			Coarse.Build(NumCoarseVerts, CoarseF);
		}

		void Build(const MatX& CoarseRest, const MatXi& CoarseF, const FTriBVH* FineAllBvh)
		{
			if (Fine.Num == 1)
			{
				FineOfCoarse.assign(Coarse.Num, 0);
				NumCoarseFacesOf.assign(1, static_cast<int32>(CoarseF.rows()));
				return;
			}

			std::vector<std::map<int32, int32>> Votes(Coarse.Num);
			for (int32 Vert = 0; Vert < static_cast<int32>(CoarseRest.rows()); ++Vert)
			{
				int32 Tri = -1;
				Vec3 Bary;
				double DistSq = 0.0;
				if (FineAllBvh != nullptr && FineAllBvh->ClosestNear(CoarseRest.row(Vert).transpose(), Tri, Bary, DistSq))
				{
					++Votes[Coarse.OfVert[Vert]][Fine.OfTri[Tri]];
				}
			}

			FineOfCoarse.assign(Coarse.Num, -1);
			for (int32 CoarseComponent = 0; CoarseComponent < Coarse.Num; ++CoarseComponent)
			{
				int32 Best = -1;
				for (const std::pair<const int32, int32>& Entry : Votes[CoarseComponent])
				{
					if (Best < 0 || Entry.second > Votes[CoarseComponent][Best])
					{
						Best = Entry.first;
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

		int32 FineComponentOfCoarseVert(int32 CoarseVert) const
		{
			return FineOfCoarse[Coarse.OfVert[CoarseVert]];
		}

		bool CoarseFaceServes(int32 Face, int32 FineComponent) const
		{
			return FineOfCoarse[Coarse.OfTri[Face]] == FineComponent;
		}

		/** Components of the fine mesh */
		FMeshComponents Fine;

		/** Components of the coarse mesh */
		FMeshComponents Coarse;

		/** Coarse component -> fine component (-1 if it found no fine triangles at all) */
		std::vector<int32> FineOfCoarse;

		/** Per fine component: coarse faces mapped to it; 0 means its host queries use the whole coarse */
		std::vector<int32> NumCoarseFacesOf;
	};
}
