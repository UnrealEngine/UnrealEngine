// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"

#include "HAL/Platform.h"

#include <unordered_map>
#include <vector>

namespace JOULE
{
	inline constexpr int32 GFineCellKeyBits = 20;
	inline constexpr uint64 GFineCellKeyMask = (1ULL << GFineCellKeyBits) - 1;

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

		/** The shared face, recorded at the FINER of the two leaves' depths. */
		FCutFace Face;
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
		void LeafRange(int32 Leaf, int32 OutLo[3], int32 OutHi[3]) const
		{
			// Uniform graph? Leaf is its fine cell
			if (!UniformKeys.empty())
			{
				const uint64 Key = UniformKeys[Leaf];
				const int32 Cell[3] = {
					static_cast<int32>(Key >> (2 * GFineCellKeyBits)),
					static_cast<int32>((Key >> GFineCellKeyBits) & GFineCellKeyMask),
					static_cast<int32>(Key & GFineCellKeyMask)
				};
				for (int32 k = 0; k < 3; ++k)
				{
					OutLo[k] = Cell[k];
					OutHi[k] = Cell[k] + 1;
				}

				return;
			}

			const int32 Shift = LatticeDepth - Depth(Leaf);

			for (int32 k = 0; k < 3; ++k)
			{
				OutLo[k] = Coord(Leaf, k) << Shift;
				OutHi[k] = (Coord(Leaf, k) + 1) << Shift;
			}
		}

		/** (depth, cell) -> leaf. */
		std::unordered_map<uint64, int32> CellLeaf;

		/** NumLeaves x 3, at Depth. */
		MatXi Coord;

		/** NumLeaves. */
		VecXi Depth;

		/** Sorted fine-cell keys of a uniform graph */
		std::vector<uint64> UniformKeys;
	};

	FLeafGraph BuildLeafGraph(const MatXi& LeafI, const VecXi& LeafDepth, int32 LatticeDepth);
}
