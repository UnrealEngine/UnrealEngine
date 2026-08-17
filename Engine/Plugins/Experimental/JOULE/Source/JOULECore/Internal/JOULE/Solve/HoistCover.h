// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"

#include "HAL/Platform.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <set>
#include <vector>

namespace JOULE
{
	static constexpr int64 GCellKeyRadix = 1024;

	struct FCoverCluster
	{
		std::vector<int> Faces;
	};

	struct FCoverVolume
	{
		std::set<int64> Cells;
	};

	static int64 PackCellKey(int32 i, int32 j, int32 k)
	{
		return (static_cast<int64>(i) * GCellKeyRadix + j) * GCellKeyRadix + k;
	}

	static void UnpackCellKey(int64 Key, int32& OutI, int32& OutJ, int32& OutK)
	{
		OutK = static_cast<int32>(Key % GCellKeyRadix);
		OutJ = static_cast<int32>((Key / GCellKeyRadix) % GCellKeyRadix);
		OutI = static_cast<int32>(Key / (GCellKeyRadix * GCellKeyRadix));
	}

	static std::vector<int> HoistLargestCC(const FMesh& Mesh, const std::vector<int>& Tris)
	{
		std::map<uint64, std::vector<int>> Edge2Tri;
		std::set<int> InSet(Tris.begin(), Tris.end());

		for (int Tri : Tris)
		{
			for (int Corner = 0; Corner < 3; ++Corner)
			{
				Edge2Tri[PackUndirectedEdge(Mesh.F(Tri, Corner), Mesh.F(Tri, (Corner + 1) % 3))].push_back(Tri);
			}
		}

		std::set<int> Seen;
		std::vector<int> Best;

		for (int Seed : Tris)
		{
			if (Seen.count(Seed))
			{
				continue;
			}

			std::vector<int> Comp;
			std::deque<int> Queue{Seed};
			Seen.insert(Seed);

			while (!Queue.empty())
			{
				int Tri = Queue.front();
				Queue.pop_front();
				Comp.push_back(Tri);

				for (int Corner = 0; Corner < 3; ++Corner)
				{
					for (int Neighbor : Edge2Tri[PackUndirectedEdge(Mesh.F(Tri, Corner), Mesh.F(Tri, (Corner + 1) % 3))])
					{
						if (InSet.count(Neighbor) && !Seen.count(Neighbor))
						{
							Seen.insert(Neighbor);
							Queue.push_back(Neighbor);
						}
					}
				}
			}

			if (Comp.size() > Best.size())
			{
				Best = Comp;
			}
		}

		return Best;
	}

	static std::vector<FCoverCluster> RadialCover(FMesh& Mesh, const VecX& Sd, double GapK, double ThrMult)
	{
		const int NumFace = Mesh.NumFaces();
		const MatXi& Vc = SampleVc(Mesh);

		/** One voxel's aggregate: its tri list, area, and area-weighted UV centroid + SD */
		struct FVox
		{
			std::vector<int> Tris;
			double Area = 0;
			Vec2   WeightedCentroid = Vec2::Zero();
			double WeightedSd = 0;
		};

		std::map<int64, FVox> VMap;
		double AreaSum       = 0;
		double WeightedSdSum = 0;
		
		for (int Tri = 0; Tri < NumFace; ++Tri)
		{
			double AreaTri = Mesh.TriArea(Tri);
			Vec2 Centroid = (Mesh.V.row(Mesh.F(Tri, 0)) + Mesh.V.row(Mesh.F(Tri, 1)) + Mesh.V.row(Mesh.F(Tri, 2))) / 3.0;

			FVox& Vox = VMap[PackCellKey(Vc(Tri, 0), Vc(Tri, 1), Vc(Tri, 2))];
			Vox.Tris.push_back(Tri);
			Vox.Area += AreaTri;
			Vox.WeightedCentroid += AreaTri * Centroid;
			Vox.WeightedSd += AreaTri * Sd(Tri);

			AreaSum += AreaTri;
			WeightedSdSum += AreaTri * Sd(Tri);
		}

		// Area-weighted mean SD
		const double Thr = ThrMult * (WeightedSdSum / std::max(AreaSum, 1e-30));

		// Parallel voxel arrays
		std::vector<Vec2> VoxCentre;
		std::vector<double> VoxSd;
		std::vector<const std::vector<int>*> VTris;

		for (const auto& [CellKey, Vox] : VMap)
		{
			VoxCentre.push_back(Vox.WeightedCentroid / Vox.Area);
			VoxSd.push_back(Vox.WeightedSd / Vox.Area);
			VTris.push_back(&Vox.Tris);
		}

		const int NumVox = static_cast<int>(VoxCentre.size());
		std::vector<int> Bad;

		for (int i = 0; i < NumVox; ++i)
		{
			if (VoxSd[i] > Thr)
			{
				Bad.push_back(i);
			}
		}

		std::sort(Bad.begin(), Bad.end(), [&](int A, int B)
		{
			return VoxSd[A] > VoxSd[B];
		});

		// UV diagonal (fallback spacing)
		double MnX =  1e300;
		double MnY =  1e300;
		double MxX = -1e300;
		double MxY = -1e300;

		for (int Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
		{
			double X = Mesh.V(Vert, 0);
			double Y = Mesh.V(Vert, 1);

			MnX = std::min(MnX, X);
			MxX = std::max(MxX, X);
			MnY = std::min(MnY, Y);
			MxY = std::max(MxY, Y);
		}

		const double UvDiag = std::hypot(MxX - MnX, MxY - MnY);

		// Median nearest-neighbor spacing among bad voxels
		double MedNN;
		if (static_cast<int>(Bad.size()) >= 2)
		{
			std::vector<double> NearestDist;
			for (int i = 0; i < static_cast<int>(Bad.size()); ++i)
			{
				double Best = 1e300;
				for (int j = 0; j < static_cast<int>(Bad.size()); ++j)
				{
					if (i != j)
					{
						Best = std::min(Best, (VoxCentre[Bad[i]] - VoxCentre[Bad[j]]).norm());
					}
				}

				NearestDist.push_back(Best);
			}

			std::sort(NearestDist.begin(), NearestDist.end());
			MedNN = NearestDist[NearestDist.size() / 2];
		}
		else
		{
			MedNN = 0.02 * UvDiag;
		}

		const double Margin = 0.5 * MedNN;
		std::vector<char> Covered(NumVox, 0);
		std::vector<FCoverCluster> Clusters;

		for (int Seed : Bad)
		{
			if (Covered[Seed])
			{
				continue;
			}

			std::vector<int> Members{Seed};
			Covered[Seed] = 1;

			while (true)
			{
				// Nearest uncovered bad voxel to ANY member
				int BestCand = -1;
				double BestDist = 1e300;
				for (int Cand : Bad)
				{
					if (Covered[Cand])
					{
						continue;
					}

					double MinDist = 1e300;
					for (int Member : Members)
					{
						MinDist = std::min(MinDist, (VoxCentre[Cand] - VoxCentre[Member]).norm());
					}

					if (MinDist < BestDist)
					{
						BestDist = MinDist;
						BestCand = Cand;
					}
				}

				// Big gap -> cluster boundary, stop growing
				if (BestCand < 0 || BestDist > GapK * MedNN)
				{
					break;
				}

				Covered[BestCand] = 1;
				Members.push_back(BestCand);
			}

			Vec2 ClusterCentre = Vec2::Zero();
			for (int Member : Members)
			{
				ClusterCentre += VoxCentre[Member];
			}
			ClusterCentre /= static_cast<double>(Members.size());

			double Radius = 0;
			for (int Member : Members)
			{
				Radius = std::max(Radius, (VoxCentre[Member] - ClusterCentre).norm());
			}
			Radius += Margin;

			std::vector<int> Cluster;
			for (int i = 0; i < NumVox; ++i)
			{
				if ((VoxCentre[i] - ClusterCentre).norm() <= Radius)
				{
					for (int Tri : *VTris[i])
					{
						Cluster.push_back(Tri);
					}
				}
			}

			if (!Cluster.empty())
			{
				Clusters.push_back({ std::move(Cluster) });
			}
		}

		return Clusters;
	}

	static std::vector<FCoverVolume> RadialCoverCells(FMesh& Mesh, const VecX& Sd, double GapK, double ThrMult)
	{
		const MatXi& Vc = SampleVc(Mesh);
		std::vector<FCoverVolume> Out;
		std::set<int64> Taken;

		// Reuse cover, but translate to cells
		for (const FCoverCluster& Cluster : RadialCover(Mesh, Sd, GapK, ThrMult))
		{
			std::set<int64> Cells;
			for (int Tri : Cluster.Faces)
			{
				const int64 Key = PackCellKey(Vc(Tri, 0), Vc(Tri, 1), Vc(Tri, 2));
				if (Taken.insert(Key).second)
				{
					Cells.insert(Key);
				}
			}

			if (!Cells.empty())
			{
				Out.push_back({ std::move(Cells) });
			}
		}

		return Out;
	}

	static std::set<int64> LargestCellCC(const std::set<int64>& Cells)
	{
		std::set<int64> Seen;
		std::set<int64> Best;

		for (int64 Seed : Cells)
		{
			if (Seen.count(Seed))
			{
				continue;
			}

			std::set<int64> Comp;
			std::vector<int64> Stack{Seed};
			Seen.insert(Seed);
			Comp.insert(Seed);

			while (!Stack.empty())
			{
				const int64 Key = Stack.back();
				Stack.pop_back();

				int32 i;
				int32 j;
				int32 k;
				UnpackCellKey(Key, i, j, k);

				const int Steps[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
				for (const int(&Step)[3] : Steps)
				{
					const int64 Neighbor = PackCellKey(i + Step[0], j + Step[1], k + Step[2]);
					if (Cells.count(Neighbor) && !Seen.count(Neighbor))
					{
						Seen.insert(Neighbor);
						Comp.insert(Neighbor);
						Stack.push_back(Neighbor);
					}
				}
			}

			if (Comp.size() > Best.size())
			{
				Best = std::move(Comp);
			}
		}

		return Best;
	}
}
