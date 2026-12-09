// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#include <algorithm>
#include <set>
#include <vector>

namespace JOULE
{
	struct FCutFace
	{
		/** Octree level the face is recorded at */
		int32 Depth = 0;

		/** 0/1/2 */
		int32 Axis = 0;

		/** Cell coords at Depth; the face plane sits at I[Axis] */
		int32 I[3] = {0, 0, 0};

		bool operator==(const FCutFace& Other) const
		{
			return Depth == Other.Depth && Axis == Other.Axis && I[0] == Other.I[0] && I[1] == Other.I[1] && I[2] == Other.I[2];
		}
	};

	inline int32 DepthOfRes(int32 Res)
	{
		int32 Depth = 0;
		
		while ((1 << Depth) < Res)
		{
			++Depth;
		}

		return Depth;
	}

	class FCutSet
	{
	public:
		static uint64 Key(int32 Depth, int32 Axis, const int32 I[3])
		{
			return (static_cast<uint64>(Depth & 0xF) << 59)
			     ^ (static_cast<uint64>(Axis & 0x3) << 57)
			     ^ (static_cast<uint64>(I[0] & 0x7FFFF) << 38)
			     ^ (static_cast<uint64>(I[1] & 0x7FFFF) << 19)
			     ^  static_cast<uint64>(I[2] & 0x7FFFF);
		}

		void Add(const FCutFace& Face)
		{
			if (Keys.insert(Key(Face.Depth, Face.Axis, Face.I)).second)
			{
				Faces.push_back(Face);
			}
		}

		bool IsEmpty() const
		{
			return Keys.empty();
		}

		int32 Num() const
		{
			return static_cast<int32>(Faces.size());
		}

		const std::vector<FCutFace>& All() const
		{
			return Faces;
		}

		int32 MaxDepth() const
		{
			int32 Deepest = 0;
			
			for (const FCutFace& Face : Faces)
			{
				Deepest = std::max(Deepest, Face.Depth);
			}

			return Deepest;
		}

		bool IsCut(int32 Depth, int32 Axis, const int32 I[3]) const
		{
			int32 WalkDepth = Depth;
			int32 Cell[3] = {I[0], I[1], I[2]};
			
			for (;;)
			{
				if (Keys.count(Key(WalkDepth, Axis, Cell)) > 0)
				{
					return true;
				}

				if (WalkDepth == 0 || (Cell[Axis] & 1))
				{
					return false;
				}

				for (int32 k = 0; k < 3; ++k)
				{
					Cell[k] >>= 1;
				}
				
				--WalkDepth;
			}
		}

		bool IsCut(const FCutFace& Face) const
		{
			return IsCut(Face.Depth, Face.Axis, Face.I);
		}

		bool operator==(const FCutSet& Other) const
		{
			return Keys == Other.Keys;
		}

		bool operator!=(const FCutSet& Other) const
		{
			return Keys != Other.Keys;
		}

	private:
		/** Dedup + deterministic order + equality */
		std::set<uint64> Keys;

		/** Insertion order, for enumeration */
		std::vector<FCutFace> Faces;
	};
}
