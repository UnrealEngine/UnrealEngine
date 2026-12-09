// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FUnionFind
	{
		explicit FUnionFind(int32 Count)
			: Parent(Count)
		{
			for (int32 i = 0; i < Count; ++i)
			{
				Parent[i] = i;
			}
		}

		/** Root of the set holding Item, with path halving */
		FORCEINLINE int32 Find(int32 Item)
		{
			while (Parent[Item] != Item)
			{
				Parent[Item] = Parent[Parent[Item]];
				Item = Parent[Item];
			}

			return Item;
		}

		/** Hang A's root under B's root; false when they already share one */
		FORCEINLINE bool Union(int32 A, int32 B)
		{
			const int32 RootA = Find(A);
			const int32 RootB = Find(B);
			if (RootA == RootB)
			{
				return false;
			}

			Parent[RootA] = RootB;

			return true;
		}

		/** Parent per item, a root points at itself */
		std::vector<int32> Parent;
	};
}
