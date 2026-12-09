// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Lattice/LeafGraph.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldLattice.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <set>

static uint64 NodeCellKey(int32 Depth, int32 X, int32 Y, int32 Z)
{
	return JOULE::FFieldLattice::CellKey(Depth, X, Y, Z);
}

int32 JOULE::FLeafGraph::LeafAtCell(int32 X, int32 Y, int32 Z) const
{
	const int32 CellsPerAxis = 1 << LatticeDepth;

	if (X < 0 || Y < 0 || Z < 0 || X >= CellsPerAxis || Y >= CellsPerAxis || Z >= CellsPerAxis)
	{
		return -1;
	}

	// Uniform graph?
	if (!UniformKeys.empty())
	{
		const uint64 Key = FineCellKey(X, Y, Z);
		const auto Found = std::lower_bound(UniformKeys.begin(), UniformKeys.end(), Key);

		return (Found != UniformKeys.end() && *Found == Key) ? static_cast<int32>(Found - UniformKeys.begin()) : -1;
	}

	for (int32 WalkDepth = LatticeDepth; WalkDepth >= 0; --WalkDepth)
	{
		const int32 Shift = LatticeDepth - WalkDepth;
		const auto Found = CellLeaf.find(NodeCellKey(WalkDepth, X >> Shift, Y >> Shift, Z >> Shift));
		if (Found != CellLeaf.end())
		{
			return Found->second;
		}
	}

	return -1;
}

JOULE::FLeafGraph JOULE::BuildLeafGraph(const MatXi& LeafI, const VecXi& LeafDepth, int32 LatticeDepth)
{
	FLeafGraph Graph;
	Graph.NumLeaves = static_cast<int32>(LeafI.rows());
	Graph.LatticeDepth = LatticeDepth;
	Graph.Coord = LeafI;
	Graph.Depth = LeafDepth;
	Graph.Incident.resize(Graph.NumLeaves);
	Graph.CellLeaf.reserve(Graph.NumLeaves * 2);

	for (int32 Leaf = 0; Leaf < Graph.NumLeaves; ++Leaf)
	{
		Graph.CellLeaf[NodeCellKey(LeafDepth(Leaf), LeafI(Leaf, 0), LeafI(Leaf, 1), LeafI(Leaf, 2))] = Leaf;
	}

	for (int32 Leaf = 0; Leaf < Graph.NumLeaves; ++Leaf)
	{
		int32 Lo[3];
		int32 Hi[3];
		Graph.LeafRange(Leaf, Lo, Hi);

		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const int32 PlaneCell = Hi[Axis];
			if (PlaneCell >= (1 << LatticeDepth))
			{
				continue;
			}

			const int32 TransverseU = (Axis + 1) % 3;
			const int32 TransverseV = (Axis + 2) % 3;

			// Sorted, so the contact order is deterministic.
			std::set<int32> Neighbors;

			for (int32 U = Lo[TransverseU]; U < Hi[TransverseU]; ++U)
			{
				for (int32 V = Lo[TransverseV]; V < Hi[TransverseV]; )
				{
					int32 Cell[3] = {};
					Cell[Axis] = PlaneCell;
					Cell[TransverseU] = U;
					Cell[TransverseV] = V;

					const int32 Neighbor = Graph.LeafAtCell(Cell[0], Cell[1], Cell[2]);
					if (Neighbor < 0)
					{
						++V;
						continue;
					}

					Neighbors.insert(Neighbor);

					int32 NeighborLo[3];
					int32 NeighborHi[3];
					Graph.LeafRange(Neighbor, NeighborLo, NeighborHi);
					V = std::max(V + 1, NeighborHi[TransverseV]);
				}
			}

			for (int32 Neighbor : Neighbors)
			{
				FLeafContact Contact;
				Contact.A = Leaf;
				Contact.B = Neighbor;

				const int32 DepthA = LeafDepth(Leaf);
				const int32 DepthB = LeafDepth(Neighbor);
				if (DepthB >= DepthA)
				{
					Contact.Face.Depth = DepthB;
					for (int32 k = 0; k < 3; ++k)
					{
						Contact.Face.I[k] = LeafI(Neighbor, k);
					}
				}
				else
				{
					Contact.Face.Depth = DepthA;
					for (int32 k = 0; k < 3; ++k)
					{
						Contact.Face.I[k] = LeafI(Leaf, k);
					}

					// FCutFace is the LO-side face of cell I.
					Contact.Face.I[Axis] += 1;
				}

				Contact.Face.Axis = Axis;

				Graph.Incident[Leaf].Contacts.push_back(static_cast<int32>(Graph.Contacts.size()));
				Graph.Incident[Neighbor].Contacts.push_back(static_cast<int32>(Graph.Contacts.size()));
				Graph.Contacts.push_back(Contact);
			}
		}
	}

	return Graph;
}
