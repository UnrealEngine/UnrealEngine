// Copyright Epic Games, Inc. All Rights Reserved.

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

	struct FUniformFace
	{
		/** Flat Res^3 voxel id of the LO-side cell */
		int64 Cell = 0;

		/** 0/1/2 */
		int32 Axis = 0;

		friend bool operator<(const FUniformFace& A, const FUniformFace& B)
		{
			return A.Cell != B.Cell ? A.Cell < B.Cell : A.Axis < B.Axis;
		}

		friend bool operator==(const FUniformFace& A, const FUniformFace& B)
		{
			return A.Cell == B.Cell && A.Axis == B.Axis;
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

		void Clear()
		{
			Keys.clear();
			Faces.clear();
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

		std::set<FUniformFace> ToUniformSet(int32 Res) const
		{
			const int32 UniformDepth = DepthOfRes(Res);
			std::set<FUniformFace> Out;

			for (const FCutFace& Face : Faces)
			{
				const int32 Axis = Face.Axis;

				// The face plane, in depth-UniformDepth units
				int32 Plane;

				// Uniform cells the face covers (half-open)
				int32 Lo[3];
				int32 Hi[3];

				if (Face.Depth <= UniformDepth)
				{
					const int32 Shift = UniformDepth - Face.Depth;
					Plane = Face.I[Axis] << Shift;

					for (int32 k = 0; k < 3; ++k)
					{
						Lo[k] = Face.I[k] << Shift;
						Hi[k] = (Face.I[k] + 1) << Shift;
					}
				}
				else
				{
					const int32 Shift = Face.Depth - UniformDepth;
					if ((Face.I[Axis] & ((1 << Shift) - 1)) != 0)
					{
						// The plane falls strictly inside a uniform cell: not representable
						continue;
					}

					Plane = Face.I[Axis] >> Shift;

					for (int32 k = 0; k < 3; ++k)
					{
						Lo[k] = Face.I[k] >> Shift;
						Hi[k] = Lo[k] + 1;
					}
				}

				if (Plane <= 0 || Plane > Res)
				{
					// Outer grid plane: no internal face
					continue;
				}

				Lo[Axis] = Plane - 1;
				Hi[Axis] = Plane;

				for (int32 i = std::max(0, Lo[0]); i < std::min(Res, Hi[0]); ++i)
				{
					for (int32 j = std::max(0, Lo[1]); j < std::min(Res, Hi[1]); ++j)
					{
						for (int32 k = std::max(0, Lo[2]); k < std::min(Res, Hi[2]); ++k)
						{
							Out.insert({(static_cast<int64>(i) * Res + j) * Res + k, Axis});
						}
					}
				}
			}

			return Out;
		}

	private:
		/** Dedup + deterministic order + equality */
		std::set<uint64> Keys;

		/** Insertion order, for enumeration */
		std::vector<FCutFace> Faces;
	};

	/** The uniform voxel face (flat cell id Vf at resolution Res, +Axis side) as an FCutFace */
	inline FCutFace MakeUniformCutFace(int64 Vf, int32 Axis, int32 Res)
	{
		FCutFace Face;
		Face.Depth = DepthOfRes(Res);
		Face.Axis = Axis;

		const int64 CellZ = Vf % Res;
		const int64 CellY = (Vf / Res) % Res;
		const int64 CellX = Vf / (static_cast<int64>(Res) * Res);
		Face.I[0] = static_cast<int32>(CellX);
		Face.I[1] = static_cast<int32>(CellY);
		Face.I[2] = static_cast<int32>(CellZ);

		// SlotDofs' (Vf, Axis) names the face BETWEEN cell Vf and its +Axis neighbour, i.e. the
		// neighbour's LO face; shift so the octree convention (lo-side face of cell I) agrees.
		Face.I[Axis] += 1;

		return Face;
	}
}
