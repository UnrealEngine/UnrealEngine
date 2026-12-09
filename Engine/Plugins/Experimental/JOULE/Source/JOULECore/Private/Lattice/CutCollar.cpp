// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Lattice/CutCollar.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeCore.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeFrame.h"
#include "JOULECore/Internal/JOULE/Mesh/FieldTopology.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	void GrowCutCollar(const FMesh& Mesh, const Vec3& PMin, double RootWidth, FCutSet& InOutCuts, std::vector<std::array<int32, 4>>* OutTurnCells)
	{
		const std::vector<FCutFace> Record = InOutCuts.All();
		if (Record.empty())
		{
			return;
		}

		const MatX& VRest     = Mesh.VRest;
		const MatXi& F        = Mesh.F;
		const int32 FaceCount = Mesh.NumFaces();

		std::vector<Vec3> TriNormalAbs(FaceCount);
		for (int32 Tri = 0; Tri < FaceCount; ++Tri)
		{
			const Vec3 Edge0 = (VRest.row(F(Tri, 1)) - VRest.row(F(Tri, 0))).transpose();
			const Vec3 Edge1 = (VRest.row(F(Tri, 2)) - VRest.row(F(Tri, 0))).transpose();
			const Vec3 Normal = Edge0.cross(Edge1);
			const double NormalLen = Normal.norm();
			TriNormalAbs[Tri] = NormalLen > 1e-30 ? Vec3(Normal.cwiseAbs() / NormalLen) : Vec3(0, 0, 1);
		}

		std::map<int32, std::unordered_map<uint64, std::vector<int32>>> OccupancyAtDepth;
		
		const auto OccupancyAt = [&](int32 Depth) -> const std::unordered_map<uint64, std::vector<int32>>&
		{
			const auto Found = OccupancyAtDepth.find(Depth);
			if (Found != OccupancyAtDepth.end())
			{
				return Found->second;
			}

			std::unordered_map<uint64, std::vector<int32>>& Cells = OccupancyAtDepth[Depth];
			const double Width = RootWidth / static_cast<double>(1 << Depth);
			const int32 Lim = 1 << Depth;

			for (int32 Tri = 0; Tri < FaceCount; ++Tri)
			{
				int32 CellLo[3];
				int32 CellHi[3];
				for (int32 k = 0; k < 3; ++k)
				{
					const double Lo = std::min({VRest(F(Tri, 0), k), VRest(F(Tri, 1), k), VRest(F(Tri, 2), k)});
					const double Hi = std::max({VRest(F(Tri, 0), k), VRest(F(Tri, 1), k), VRest(F(Tri, 2), k)});
					CellLo[k] = std::min(Lim - 1, std::max(0, static_cast<int32>(std::floor((Lo - PMin(k)) / Width))));
					CellHi[k] = std::min(Lim - 1, std::max(0, static_cast<int32>(std::floor((Hi - PMin(k)) / Width))));
				}

				for (int32 X = CellLo[0]; X <= CellHi[0]; ++X)
				{
					for (int32 Y = CellLo[1]; Y <= CellHi[1]; ++Y)
					{
						for (int32 Z = CellLo[2]; Z <= CellHi[2]; ++Z)
						{
							Cells[CellKey(Depth, X, Y, Z)].push_back(Tri);
						}
					}
				}
			}

			return Cells;
		};

		int32 ForeignStopCount = 0;
		for (const FCutFace& Cut : Record)
		{
			const int32 Lim = 1 << Cut.Depth;
			const std::unordered_map<uint64, std::vector<int32>>& Cells = OccupancyAt(Cut.Depth);
			const auto CellTris = [&](const int32 Cell[3]) -> const std::vector<int32>*
			{
				if (Cell[0] < 0 || Cell[1] < 0 || Cell[2] < 0 || Cell[0] >= Lim || Cell[1] >= Lim || Cell[2] >= Lim)
				{
					return nullptr;
				}

				const auto Found = Cells.find(CellKey(Cut.Depth, Cell[0], Cell[1], Cell[2]));
				return Found != Cells.end() ? &Found->second : nullptr;
			};

			Vec3 NormalAcc = Vec3::Zero();
			std::set<int32> SheetVerts;
			int32 Flanks[2][3] = {{Cut.I[0], Cut.I[1], Cut.I[2]}, {Cut.I[0], Cut.I[1], Cut.I[2]}};
			Flanks[1][Cut.Axis] -= 1;

			for (int32 Side = 0; Side < 2; ++Side)
			{
				if (const std::vector<int32>* Tris = CellTris(Flanks[Side]))
				{
					for (int32 Tri : *Tris)
					{
						NormalAcc += TriNormalAbs[Tri];
						for (int32 k = 0; k < 3; ++k)
						{
							SheetVerts.insert(F(Tri, k));
						}
					}
				}
			}

			const int32 OtherA = (Cut.Axis + 1) % 3;
			const int32 OtherB = (Cut.Axis + 2) % 3;
			const int32 TransverseAxis = NormalAcc(OtherA) >= NormalAcc(OtherB) ? OtherA : OtherB;

			for (int32 Sign = 1; Sign >= -1; Sign -= 2)
			{
				std::set<int32> Vouched = SheetVerts;
				for (int32 Step = 1; Step <= GCollarMaxSteps; ++Step)
				{
					FCutFace Grown = Cut;
					Grown.I[TransverseAxis] += Sign * Step;
					if (Grown.I[TransverseAxis] < 0 || Grown.I[TransverseAxis] >= Lim)
					{
						break;
					}

					int32 GrownFlanks[2][3] = {{Grown.I[0], Grown.I[1], Grown.I[2]}, {Grown.I[0], Grown.I[1], Grown.I[2]}};
					GrownFlanks[1][Grown.Axis] -= 1;

					bool bEmpty = true;
					bool bForeign = false;
					std::set<int32> StepVerts;

					for (int32 Side = 0; Side < 2; ++Side)
					{
						const std::vector<int32>* Tris = CellTris(GrownFlanks[Side]);
						if (!Tris || Tris->empty())
						{
							continue;
						}

						bEmpty = false;

						bool bVouched = false;
						for (int32 Tri : *Tris)
						{
							for (int32 k = 0; k < 3 && !bVouched; ++k)
							{
								bVouched = Vouched.count(F(Tri, k)) > 0;
							}
						}

						if (!bVouched)
						{
							bForeign = true;
							break;
						}

						for (int32 Tri : *Tris)
						{
							for (int32 k = 0; k < 3; ++k)
							{
								StepVerts.insert(F(Tri, k));
							}
						}
					}

					if (bForeign)
					{
						++ForeignStopCount;
						break;
					}

					InOutCuts.Add(Grown);

					if (bEmpty)
					{
						// Cleared: the collar rim lands in air.
						break;
					}

					for (int32 Vert : StepVerts)
					{
						Vouched.insert(Vert);
						for (int32 Neighbor : Mesh.VNeighbor[Vert])
						{
							Vouched.insert(Neighbor);
						}
					}
				}
			}
		}

		if (OutTurnCells)
		{
			std::set<std::array<int32, 4>> TurnCells;
			const std::vector<FCutFace>& AllFaces = InOutCuts.All();

			for (size_t IndexA = 0; IndexA < AllFaces.size(); ++IndexA)
			{
				const FCutFace& FaceA = AllFaces[IndexA];

				for (size_t IndexB = IndexA + 1; IndexB < AllFaces.size(); ++IndexB)
				{
					const FCutFace& FaceB = AllFaces[IndexB];
					if (FaceA.Depth != FaceB.Depth || FaceA.Axis == FaceB.Axis)
					{
						continue;
					}

					const int32 AxisA = FaceA.Axis;
					const int32 AxisB = FaceB.Axis;
					const int32 AxisC = 3 - AxisA - AxisB;

					const bool bShareEdge = FaceA.I[AxisC] == FaceB.I[AxisC]
						&& (FaceB.I[AxisB] == FaceA.I[AxisB] || FaceB.I[AxisB] == FaceA.I[AxisB] + 1)
						&& (FaceA.I[AxisA] == FaceB.I[AxisA] || FaceA.I[AxisA] == FaceB.I[AxisA] + 1);

					if (!bShareEdge)
					{
						continue;
					}

					const int32 Lim = 1 << FaceA.Depth;

					for (int32 QuadA = FaceA.I[AxisA] - 1; QuadA <= FaceA.I[AxisA]; ++QuadA)
					{
						for (int32 QuadB = FaceB.I[AxisB] - 1; QuadB <= FaceB.I[AxisB]; ++QuadB)
						{
							int32 Cell[3] = {};
							Cell[AxisA] = QuadA;
							Cell[AxisB] = QuadB;
							Cell[AxisC] = FaceA.I[AxisC];

							if (Cell[0] >= 0 && Cell[1] >= 0 && Cell[2] >= 0
							    && Cell[0] < Lim && Cell[1] < Lim && Cell[2] < Lim)
							{
								TurnCells.insert({FaceA.Depth, Cell[0], Cell[1], Cell[2]});
							}
						}
					}
				}
			}

			OutTurnCells->assign(TurnCells.begin(), TurnCells.end());
		}

		JOULE_LOG(Display, Collar, "Cuts %d -> %d with collar (%d foreign stops, %d turn cells)",
		          static_cast<int32>(Record.size()), InOutCuts.Num(), ForeignStopCount,
		          OutTurnCells ? static_cast<int32>(OutTurnCells->size()) : 0);
	}

	std::vector<FCutFace> GrownCollarFaces(const FMesh& Mesh, const FFieldTopology& Topology, const FLatticeFrame& Frame)
	{
		std::vector<FCutFace> Grown;
		if (Topology.Cuts().IsEmpty() || Mesh.NumFaces() == 0 || Frame.Res <= 0)
		{
			return Grown;
		}

		FCutSet CollarCuts = Topology.Cuts();
		GrowCutCollar(Mesh, Frame.PMin, Frame.RootWidth(), CollarCuts, nullptr);

		std::set<uint64> Recorded;
		for (const FCutFace& Face : Topology.Cuts().All())
		{
			Recorded.insert(FCutSet::Key(Face.Depth, Face.Axis, Face.I));
		}

		for (const FCutFace& Face : CollarCuts.All())
		{
			if (Recorded.find(FCutSet::Key(Face.Depth, Face.Axis, Face.I)) == Recorded.end())
			{
				Grown.push_back(Face);
			}
		}

		return Grown;
	}
}
