// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <vector>

namespace JOULE
{
	inline constexpr int32 GTriDofs = 6;
	inline constexpr int32 GTriSlots = 36;
	inline constexpr int32 GTriUpperRefs = 21;

	struct FUpperCsr
	{
		/** Entry offset where each row starts (length N+1) */
		std::vector<int32> RowPtr;

		/** Column of each entry, ascending within a row */
		std::vector<int32> Col;

		/** Value of each entry */
		std::vector<double> Val;
	};

	struct FPatternRef
	{
		bool operator<(const FPatternRef& Rhs) const
		{
			return Key < Rhs.Key || (Key == Rhs.Key && Slot < Rhs.Slot);
		}

		/** Packed (row, col) of the upper entry */
		uint64 Key = 0;

		/** Slot in the per-triangle 6x6 buffers, -1 for a diagonal seed */
		int32 Slot = -1;
	};

	inline uint64 PackUpperEntry(int32 Row, int32 Col)
	{
		return (static_cast<uint64>(Row) << 32) | static_cast<uint32>(Col);
	}

	inline int32 UpperEntryRow(uint64 Key)
	{
		return static_cast<int32>(Key >> 32);
	}

	inline int32 UpperEntryCol(uint64 Key)
	{
		return static_cast<int32>(Key & 0xffffffffu);
	}

	inline void MeshTriDofs(const FMesh& Mesh, int32 Tri, int32 Dof[6])
	{
		const int32 i = Mesh.F(Tri, 0);
		const int32 j = Mesh.F(Tri, 1);
		const int32 k = Mesh.F(Tri, 2);
		Dof[0] = 2 * i;
		Dof[1] = 2 * i + 1;
		Dof[2] = 2 * j;
		Dof[3] = 2 * j + 1;
		Dof[4] = 2 * k;
		Dof[5] = 2 * k + 1;
	}

	inline void AirTriDofs(const FMesh& Air, const VecXi& L2G, int32 Tri, int32 Dof[6])
	{
		const int32 gi = L2G(Air.F(Tri, 0));
		const int32 gj = L2G(Air.F(Tri, 1));
		const int32 gk = L2G(Air.F(Tri, 2));
		Dof[0] = 2 * gi;
		Dof[1] = 2 * gi + 1;
		Dof[2] = 2 * gj;
		Dof[3] = 2 * gj + 1;
		Dof[4] = 2 * gk;
		Dof[5] = 2 * gk + 1;
	}

	inline void AddUpperTriRefs(const int32 Dof[GTriDofs], const std::vector<char>& IsFixed, int32 BaseSlot, int32 Tri, std::vector<FPatternRef>& Contributions)
	{
		for (int32 p = 0; p < GTriDofs; ++p)
		{
			for (int32 q = 0; q < GTriDofs; ++q)
			{
				if (Dof[p] <= Dof[q] && !IsFixed[Dof[p]] && !IsFixed[Dof[q]])
				{
					Contributions.push_back({PackUpperEntry(Dof[p], Dof[q]), BaseSlot + Tri * GTriSlots + p * GTriDofs + q});
				}
			}
		}
	}

	struct FSortedPatternRefs
	{
		/** The contributions in row order */
		std::vector<FPatternRef> Refs;

		/** Ref offset where each row starts (length N+1) */
		std::vector<int32> RowStart;
	};

	struct FMeshPatternCache
	{
		/** Vertex count the cached runs were built for */
		int32 NumVerts = -1;

		/** Triangle count the cached runs were built for */
		int32 NumTris = -1;

		/** Fixed flags of the mesh dofs the cached runs were built for */
		std::vector<char> IsFixed;

		/** The row-sorted mesh contributions */
		FSortedPatternRefs Sorted;
	};

	inline void SortPatternRefsByRow(const std::vector<FPatternRef>& Contributions, int32 N, FSortedPatternRefs& Out)
	{
		std::vector<int32>& RowStart = Out.RowStart;
		RowStart.assign(N + 1, 0);
		for (const FPatternRef& Ref : Contributions)
		{
			++RowStart[UpperEntryRow(Ref.Key) + 1];
		}

		for (int32 r = 0; r < N; ++r)
		{
			RowStart[r + 1] += RowStart[r];
		}

		std::vector<FPatternRef>& Sorted = Out.Refs;
		Sorted.resize(Contributions.size());
		std::vector<int32> Cursor(RowStart.begin(), RowStart.end() - 1);
		for (const FPatternRef& Ref : Contributions)
		{
			Sorted[Cursor[UpperEntryRow(Ref.Key)]++] = Ref;
		}

		for (int32 r = 0; r < N; ++r)
		{
			std::sort(Sorted.begin() + RowStart[r], Sorted.begin() + RowStart[r + 1]);
		}
	}

	inline void MergePatternRefs(const FSortedPatternRefs& Base, const FSortedPatternRefs& Extra, std::vector<FPatternRef>& Out)
	{
		const int32 BaseRows = static_cast<int32>(Base.RowStart.size()) - 1;
		const int32 Rows = static_cast<int32>(Extra.RowStart.size()) - 1;
		Out.clear();
		Out.reserve(Base.Refs.size() + Extra.Refs.size());

		for (int32 r = 0; r < Rows; ++r)
		{
			const auto ExtraBegin = Extra.Refs.begin() + Extra.RowStart[r];
			const auto ExtraEnd = Extra.Refs.begin() + Extra.RowStart[r + 1];
			if (r < BaseRows)
			{
				std::merge(Base.Refs.begin() + Base.RowStart[r], Base.Refs.begin() + Base.RowStart[r + 1], ExtraBegin, ExtraEnd, std::back_inserter(Out));
			}
			else
			{
				Out.insert(Out.end(), ExtraBegin, ExtraEnd);
			}
		}
	}

	inline FUpperCsr ReadUpperPattern(const std::vector<FPatternRef>& Contributions, int32 N, std::vector<int32>& OutGroupPtr, std::vector<int32>& OutRefs)
	{
		FUpperCsr C;
		C.RowPtr.assign(N + 1, 0);
		C.Col.reserve(Contributions.size());
		C.Val.reserve(Contributions.size());
		OutGroupPtr.assign(1, 0);
		OutRefs.clear();
		OutRefs.reserve(Contributions.size());

		size_t i = 0;
		while (i < Contributions.size())
		{
			const uint64 Key = Contributions[i].Key;
			size_t j = i;
			while (j < Contributions.size() && Contributions[j].Key == Key)
			{
				if (Contributions[j].Slot >= 0)
				{
					OutRefs.push_back(Contributions[j].Slot);
				}

				++j;
			}

			++C.RowPtr[UpperEntryRow(Key) + 1];
			C.Col.push_back(UpperEntryCol(Key));
			C.Val.push_back(static_cast<double>(j - i));
			OutGroupPtr.push_back(static_cast<int32>(OutRefs.size()));
			i = j;
		}

		for (int32 r = 0; r < N; ++r)
		{
			C.RowPtr[r + 1] += C.RowPtr[r];
		}

		return C;
	}
}
