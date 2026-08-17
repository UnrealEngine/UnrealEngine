// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"

#include "HAL/Platform.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
	inline uint64 FineCellKey(int32 X, int32 Y, int32 Z)
	{
		return (static_cast<uint64>(X) << 40) ^ (static_cast<uint64>(Y) << 20) ^ static_cast<uint64>(Z);
	}

	struct FLeafContact
	{
		/** Leaf on the LO side along Axis. */
		int32 A = -1;

		/** Leaf on the HI side along Axis. */
		int32 B = -1;

		/** Axis the two leaves are stacked along */
		int32 Axis = 0;

		/** The shared face, recorded at the FINER of the two leaves' depths. */
		FCutFace Face;

		/** Max-flow capacity across this contact (see the header note). */
		int64 Area = 0;
	};

	struct FLeafIncidence
	{
		std::vector<int32> Contacts;
	};

	struct FLeafGraph
	{
		/** Leaves the graph spans */
		int32 NumLeaves = 0;

		/** Depth of the finest lattice the contacts are measured on */
		int32 LatticeDepth = 0;

		/** Every face contact, in the deterministic build order */
		std::vector<FLeafContact> Contacts;

		/** Leaf -> indices into Contacts. */
		std::vector<FLeafIncidence> Incident;

		/** Leaf covering finest-lattice cell (X,Y,Z), or -1 outside the tree. O(LatticeDepth). */
		int32 LeafAtCell(int32 X, int32 Y, int32 Z) const;

		/** Half-open finest-lattice cell range of a leaf. */
		void LeafRange(int32 Leaf, int32 OutLo[3], int32 OutHi[3]) const;

		/** (depth, cell) -> leaf. */
		std::unordered_map<uint64, int32> CellLeaf;

		/** NumLeaves x 3, at Depth. */
		MatXi Coord;

		/** NumLeaves. */
		VecXi Depth;
	};

	FLeafGraph BuildLeafGraph(const MatXi& LeafI, const VecXi& LeafDepth, int32 LatticeDepth,
	                          const std::unordered_set<uint64>* OccupiedFine = nullptr,
	                          int64 OccCost = 1);
}
