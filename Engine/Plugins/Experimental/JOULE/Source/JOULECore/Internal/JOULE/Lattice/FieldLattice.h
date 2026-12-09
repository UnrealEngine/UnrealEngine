// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <array>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	struct FLatticeKey
	{
		bool operator==(const FLatticeKey& Other) const
		{
			return Res == Other.Res && Tau == Other.Tau && ErrFloor == Other.ErrFloor && NormDeg == Other.NormDeg
				&& Patience == Other.Patience && MaxDepth == Other.MaxDepth && bBalanced == Other.bBalanced
				&& RefineCount == Other.RefineCount;
		}

		bool operator!=(const FLatticeKey& Other) const
		{
			return !(*this == Other);
		}

		/** Root resolution */
		int32 Res = 0;

		/** Adaptive knobs, raw from the settings */
		double Tau = 0.0;
		double ErrFloor = 0.0;
		double NormDeg = 0.0;
		int32 Patience = 0;
		int32 MaxDepth = 0;
		bool bBalanced = false;

		/** Map-residual refine requests baked into the skeleton */
		int32 RefineCount = 0;
	};

	struct FFieldLattice
	{
		static uint64 CellKey(int32 Depth, int32 X, int32 Y, int32 Z)
		{
			return (static_cast<uint64>(Depth) << 60) ^ (static_cast<uint64>(X) << 40)
			     ^ (static_cast<uint64>(Y) << 20) ^ static_cast<uint64>(Z);
		}

		static int32 LeafAtFineCell(const std::unordered_map<uint64, int32>& InCellLeaf, int32 FineDepth, int32 X, int32 Y, int32 Z)
		{
			if (X < 0 || Y < 0 || Z < 0 || X >= (1 << FineDepth) || Y >= (1 << FineDepth) || Z >= (1 << FineDepth))
			{
				return -1;
			}

			for (int32 Depth = FineDepth; Depth >= 0; --Depth)
			{
				const int32 Shift = FineDepth - Depth;
				const auto Found = InCellLeaf.find(CellKey(Depth, X >> Shift, Y >> Shift, Z >> Shift));
				if (Found != InCellLeaf.end())
				{
					return Found->second;
				}
			}

			return -1;
		}

		int32 LeafAtFineCell(int32 FineDepth, int32 X, int32 Y, int32 Z) const
		{
			return LeafAtFineCell(CellLeaf, FineDepth, X, Y, Z);
		}

		/** Grid frame (the padded-bbox fit the uniform grid used; global for the whole solve). */
		Vec3 PMin    = Vec3::Zero();
		double Scale = 0.0;
		int32 Res    = 0;

		/** Root box width = Res / Scale. */
		double RootWidth = 0.0;

		/** Number of leaves in the refined tree. */
		int32 NumLeaves = 0;

		/** Deepest leaf depth. The integer corner lattice may go deeper (cuts; see FineDepth). */
		int32 DeepestLeaf = 0;

		/** One {Depth, Ix, Iy, Iz} per leaf, in build (DFS) order. */
		std::vector<std::array<int32, 4>> Leaves;

		/** (Depth, cell) -> leaf index point location, keyed by CellKey. */
		std::unordered_map<uint64, int32> CellLeaf;

		/** What the tree was refined under; the chart rebuilds when the settings or the refine requests differ */
		FLatticeKey Key;
	};
}
