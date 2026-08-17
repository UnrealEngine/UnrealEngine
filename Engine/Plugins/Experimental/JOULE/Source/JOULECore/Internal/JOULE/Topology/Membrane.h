// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Topology/Dijkstra.h"
#include "JOULECore/Internal/JOULE/Topology/PlaneSplit.h"
#include "JOULECore/Internal/JOULE/Topology/Tear.h"
#include "JOULECore/Internal/JOULE/Voxel/LeafGraph.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace JOULE
{
	inline constexpr int64 GOccupiedFaceCost = 1000;
	inline constexpr int32 GFineCellKeyBits = 20;
	
	inline const int32 GLocalCornerOffsets[8][3] = {
		{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0, 1, 1}, {1, 0, 0}, {1, 0, 1}, {1, 1, 0}, {1, 1, 1}
	};

	inline FVoxelGrid GridFrameOf(const FMesh& Mesh)
	{
		const int32 Res = Mesh.Field.Res;
		return Mesh.Field.bGridFrozen ? FVoxelGrid{Mesh.Field.GridPMin, Mesh.Field.GridScale, Res} : FitVoxelGrid(Mesh.VRest, Res);
	}

	inline uint64 PackEdgeKey(int32 A, int32 B)
	{
		return PackUndirectedEdge(A, B);
	}

	inline MatXi SampleVoxels(const FMesh& Mesh, const Vec3& PMin, double Scale, int32 Res)
	{
		MatXi Vc(Mesh.NumFaces(), 3);

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			const Vec3 Centroid = (Mesh.VRest.row(Mesh.F(Tri, 0)) + Mesh.VRest.row(Mesh.F(Tri, 1))
			                       + Mesh.VRest.row(Mesh.F(Tri, 2))).transpose() / 3.0;

			for (int32 k = 0; k < 3; ++k)
			{
				Vc(Tri, k) = ClampCellIndex(static_cast<int32>(std::floor((Centroid(k) - PMin(k)) * Scale)), Res);
			}
		}

		return Vc;
	}

	inline void RecordLipSideMembrane(FMesh& Mesh, const FLeafGraph& LeafG, int32 LatDepth, int32 Res,
	                                  const std::map<int32, int32>& CopyOf, const std::set<FUEdge>& Cut,
	                                  const MatX& Qf)
	{
		const int32 CellsPerAxis = 1 << LatDepth;
		const FVoxelGrid Frame = GridFrameOf(Mesh);

		std::vector<int32> VertTri(Mesh.NumVerts(), -1);

		for (int32 Tri = Mesh.NumFaces() - 1; Tri >= 0; --Tri)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				VertTri[Mesh.F(Tri, Corner)] = Tri;
			}
		}

		auto LipLeaf = [&](int32 Vert) -> int32
		{
			if (Vert < 0 || Vert >= static_cast<int32>(VertTri.size()) || VertTri[Vert] < 0)
			{
				return -1;
			}

			const int32 Tri = VertTri[Vert];
			int32 Cell[3];
			for (int32 k = 0; k < 3; ++k)
			{
				const double C = (Mesh.VRest(Mesh.F(Tri, 0), k) + Mesh.VRest(Mesh.F(Tri, 1), k)
				                  + Mesh.VRest(Mesh.F(Tri, 2), k)) / 3.0;
				Cell[k] = std::max(0, std::min(CellsPerAxis - 1,
				    static_cast<int32>(std::floor((C - Frame.PMin(k)) * Frame.Scale * CellsPerAxis / Res))));
			}

			return LeafG.LeafAtCell(Cell[0], Cell[1], Cell[2]);
		};

		std::map<int32, std::set<int32>> MustDiffer;

		for (const auto& [Orig, Copy] : CopyOf)
		{
			const int32 LeafOrig = LipLeaf(Orig);
			const int32 LeafCopy = LipLeaf(Copy);
			if (LeafOrig >= 0 && LeafCopy >= 0 && LeafOrig != LeafCopy)
			{
				MustDiffer[LeafOrig].insert(LeafCopy);
				MustDiffer[LeafCopy].insert(LeafOrig);
			}
		}

		// 2-color the must-differ graph: one color per lip side
		std::map<int32, int32> Color;

		for (const auto& [Leaf, Neighbors] : MustDiffer)
		{
			if (Color.count(Leaf))
			{
				continue;
			}

			Color[Leaf] = 0;
			std::vector<int32> Stack{Leaf};

			while (!Stack.empty())
			{
				const int32 U = Stack.back();
				Stack.pop_back();

				for (int32 W : MustDiffer[U])
				{
					if (!Color.count(W))
					{
						Color[W] = 1 - Color[U];
						Stack.push_back(W);
					}
				}
			}
		}

		std::set<int32> Source;
		std::set<int32> Sink;

		for (const auto& [Leaf, LeafColor] : Color)
		{
			(LeafColor == 0 ? Source : Sink).insert(Leaf);
		}

		std::vector<FCutFace> NewFaces;
		const int32 MembraneCount = 0;

		for (const FUEdge& Edge : Cut)
		{
			const std::optional<FCutFace> LeafFace = LeafBoundaryFaceOfEdge(Qf, Edge.U, Edge.V, LatDepth, LeafG);
			if (LeafFace)
			{
				NewFaces.push_back(*LeafFace);
			}
		}

		JOULE_LOG(Display, SeamDecouple, "Lip pairs %d -> distinct-leaf %d (src %d/sink %d) -> membrane %d faces%hs -> recorded %d",
		         static_cast<int32>(CopyOf.size()), static_cast<int32>(MustDiffer.size()),
		         static_cast<int32>(Source.size()), static_cast<int32>(Sink.size()), MembraneCount,
		         MembraneCount == 0 ? " (EMPTY -> curve-face fallback)" : "", static_cast<int32>(NewFaces.size()));

		for (const FCutFace& Face : NewFaces)
		{
			Mesh.Field.Cuts.Add(Face);
		}
	}

	inline void ConformToLeaves(FMesh& Mesh, const FLeafGraph& G, int32 LatDepth, const Vec3& PMin,
	                            double Scale, int32 Res, const std::set<int32>& Leaves, double Eps)
	{
		const int32 CellsPerAxis = 1 << LatDepth;
		const double WorldExtent = Res / Scale;

		const double SnapEps = GConformSnapFrac * WorldExtent / CellsPerAxis;

		std::set<std::array<int32, 8>> Done;

		for (int32 Leaf : Leaves)
		{
			int32 Lo[3];
			int32 Hi[3];
			G.LeafRange(Leaf, Lo, Hi);

			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				for (int32 Side = 0; Side < 2; ++Side)
				{
					const int32 Plane = Side ? Hi[Axis] : Lo[Axis];
					if (Plane <= 0 || Plane >= CellsPerAxis)
					{
						continue;
					}

					const std::array<int32, 8> Key{Axis, Plane, Lo[0], Lo[1], Lo[2], Hi[0], Hi[1], Hi[2]};
					if (!Done.insert(Key).second)
					{
						continue;
					}

					// Grow the patch by one leaf width on each transverse axis
					const int32 Other0 = (Axis + 1) % 3;
					const int32 Other1 = (Axis + 2) % 3;
					int32 MarginLo[3] = {Lo[0], Lo[1], Lo[2]};
					int32 MarginHi[3] = {Hi[0], Hi[1], Hi[2]};

					for (int32 Transverse : {Other0, Other1})
					{
						const int32 LeafWidth = Hi[Transverse] - Lo[Transverse];
						MarginLo[Transverse] = std::max(0, Lo[Transverse] - LeafWidth);
						MarginHi[Transverse] = std::min(CellsPerAxis, Hi[Transverse] + LeafWidth);
					}

					Vec3 BoxLo;
					Vec3 BoxHi;

					for (int32 k = 0; k < 3; ++k)
					{
						BoxLo(k) = PMin(k) + MarginLo[k] * WorldExtent / CellsPerAxis;
						BoxHi(k) = PMin(k) + MarginHi[k] * WorldExtent / CellsPerAxis;
					}

					SplitTrianglesAlongPlanePatch(Mesh, Axis, PMin(Axis) + Plane * WorldExtent / CellsPerAxis,
					                              BoxLo, BoxHi, Eps, SnapEps);
				}
			}
		}
	}

	inline void GenusTriFineCells(const FMesh& Mesh, int32 Tri, const Vec3& PMin, double Scale, int32 Res,
	                              int32 CellsPerAxis, std::set<uint64>& Out)
	{
		auto FineCell = [&](const Vec3& P, int32 k) -> int32
		{
			return std::max(0, std::min(CellsPerAxis - 1,
			    static_cast<int32>(std::floor((P(k) - PMin(k)) * Scale * CellsPerAxis / Res))));
		};

		const Vec3 P0 = Mesh.VRest.row(Mesh.F(Tri, 0)).transpose();
		const Vec3 P1 = Mesh.VRest.row(Mesh.F(Tri, 1)).transpose();
		const Vec3 P2 = Mesh.VRest.row(Mesh.F(Tri, 2)).transpose();
		int32 Lo[3];
		int32 Hi[3];

		for (int32 k = 0; k < 3; ++k)
		{
			const int32 A = FineCell(P0, k), B = FineCell(P1, k), C = FineCell(P2, k);
			Lo[k] = std::min({A, B, C});
			Hi[k] = std::max({A, B, C});
		}

		for (int32 x = Lo[0]; x <= Hi[0]; ++x)
		{
			for (int32 y = Lo[1]; y <= Hi[1]; ++y)
			{
				for (int32 z = Lo[2]; z <= Hi[2]; ++z)
				{
					Out.insert(FineCellKey(x, y, z));
				}
			}
		}
	}

	inline FLeafGraph BuildUniformCellGraph(const std::set<uint64>& Cells, int32 LatDepth)
	{
		std::vector<uint64> Keys(Cells.begin(), Cells.end());
		const int32 NumLeaves = static_cast<int32>(Keys.size());

		MatXi LeafI(NumLeaves, 3);
		VecXi LeafDepth(NumLeaves);
		const uint64 Mask = (1ULL << GFineCellKeyBits) - 1;

		for (int32 i = 0; i < NumLeaves; ++i)
		{
			LeafI(i, 0) = static_cast<int32>((Keys[i] >> (2 * GFineCellKeyBits)) & Mask);
			LeafI(i, 1) = static_cast<int32>((Keys[i] >> GFineCellKeyBits) & Mask);
			LeafI(i, 2) = static_cast<int32>(Keys[i] & Mask);
			LeafDepth(i) = LatDepth;
		}

		return BuildLeafGraph(LeafI, LeafDepth, LatDepth);
	}
}
