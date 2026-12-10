// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Parameterization/TriangleEdgeNeighbors.h"

#include "Algo/Sort.h"
#include "Async/ParallelFor.h"
#include "Math/UnrealMathUtility.h"

#include <atomic>

namespace UE::Geometry
{
void FItemsByGroup::Build(TConstArrayView<int32> ItemGroups, int32 NumGroups)
{
	GroupStarts.Init(0, NumGroups + 1);
	for (int32 Group : ItemGroups)
	{
		++GroupStarts[Group + 1];
	}
	for (int32 Group = 0; Group < NumGroups; ++Group)
	{
		GroupStarts[Group + 1] += GroupStarts[Group];
	}
	TArray<int32> Next(GroupStarts.GetData(), NumGroups);
	Items.SetNumUninitialized(ItemGroups.Num());
	for (int32 Item = 0; Item < ItemGroups.Num(); ++Item)
	{
		Items[Next[ItemGroups[Item]]++] = Item;
	}
}

void FItemsByGroup::BuildChunked(TConstArrayView<int32> ItemGroups, int32 NumGroups)
{
	const int32 NumItems = ItemGroups.Num();
	// Keep the table of counts per chunk and group under 16M entries
	const int32 NumChunks = FMath::Clamp(FMath::Min(NumItems / 65536, (1 << 24) / FMath::Max(NumGroups, 1)), 1, 256);
	const int32 ChunkSize = FMath::DivideAndRoundUp(NumItems, NumChunks);
	// Each chunk's count of items in each group, then its first slot in each group
	TArray<int32> ChunkSlots;
	ChunkSlots.SetNumZeroed(NumChunks * NumGroups);
	const int32* GroupData = ItemGroups.GetData();
	ParallelFor(NumChunks, [&ChunkSlots, GroupData, NumItems, ChunkSize, NumGroups](int32 Chunk)
	{
		int32* Counts = ChunkSlots.GetData() + Chunk * NumGroups;
		const int32 End = FMath::Min(NumItems, (Chunk + 1) * ChunkSize);
		for (int32 Item = Chunk * ChunkSize; Item < End; ++Item)
		{
			++Counts[GroupData[Item]];
		}
	});
	GroupStarts.SetNumUninitialized(NumGroups + 1);
	int32 Offset = 0;
	for (int32 Group = 0; Group < NumGroups; ++Group)
	{
		GroupStarts[Group] = Offset;
		for (int32 Chunk = 0; Chunk < NumChunks; ++Chunk)
		{
			int32& Slot = ChunkSlots[Chunk * NumGroups + Group];
			const int32 Count = Slot;
			Slot = Offset;
			Offset += Count;
		}
	}
	GroupStarts[NumGroups] = Offset;
	Items.SetNumUninitialized(NumItems);
	int32* ItemData = Items.GetData();
	ParallelFor(NumChunks, [&ChunkSlots, GroupData, ItemData, NumItems, ChunkSize, NumGroups](int32 Chunk)
	{
		int32* Slots = ChunkSlots.GetData() + Chunk * NumGroups;
		const int32 End = FMath::Min(NumItems, (Chunk + 1) * ChunkSize);
		for (int32 Item = Chunk * ChunkSize; Item < End; ++Item)
		{
			ItemData[Slots[GroupData[Item]]++] = Item;
		}
	});
}

void FItemsByGroup::BuildManySmall(TConstArrayView<int32> ItemGroups, int32 NumGroups)
{
	const int32 NumItems = ItemGroups.Num();
	const int32* GroupData = ItemGroups.GetData();
	// Count of items in group G - 1 at index G, then next free slot of group G at index G
	TArray<std::atomic<int32>> Slots;
	Slots.SetNumZeroed(NumGroups + 1);
	ParallelFor(NumItems, [GroupData, &Slots](int32 Item)
	{
		Slots[GroupData[Item] + 1].fetch_add(1, std::memory_order_relaxed);
	});
	GroupStarts.SetNumUninitialized(NumGroups + 1);
	GroupStarts[0] = 0;
	for (int32 Group = 0; Group < NumGroups; ++Group)
	{
		GroupStarts[Group + 1] = GroupStarts[Group] + Slots[Group + 1].load(std::memory_order_relaxed);
		Slots[Group].store(GroupStarts[Group], std::memory_order_relaxed);
	}
	Items.SetNumUninitialized(NumItems);
	int32* ItemData = Items.GetData();
	ParallelFor(NumItems, [GroupData, ItemData, &Slots](int32 Item)
	{
		ItemData[Slots[GroupData[Item]].fetch_add(1, std::memory_order_relaxed)] = Item;
	});
	const int32* StartData = GroupStarts.GetData();
	ParallelFor(NumGroups, [StartData, ItemData](int32 Group)
	{
		Algo::Sort(MakeArrayView(ItemData + StartData[Group], StartData[Group + 1] - StartData[Group]));
	});
}

TArray<FIndex3i> ComputeTriangleEdgeNeighbors(TConstArrayView<FIndex3i> TriangleCornerIDs, int32 NumIDs, bool bParallel)
{
	const int32 NumTris = TriangleCornerIDs.Num();
	// Corners with each ID, as 3 * triangle + corner
	FItemsByGroup IDCorners;
	{
		static_assert(sizeof(FIndex3i) == 3 * sizeof(int32));
		const TConstArrayView<int32> CornerIDs(reinterpret_cast<const int32*>(TriangleCornerIDs.GetData()), 3 * NumTris);
		if (bParallel)
		{
			IDCorners.BuildManySmall(CornerIDs, NumIDs);
		}
		else
		{
			IDCorners.Build(CornerIDs, NumIDs);
		}
	}
	auto HasRepeatedID = [](const FIndex3i& IDs)
	{
		return IDs.A == IDs.B || IDs.B == IDs.C || IDs.A == IDs.C;
	};

	TArray<FIndex3i> Neighbors;
	Neighbors.SetNumUninitialized(NumTris);
	ParallelFor(NumTris, [&TriangleCornerIDs, &IDCorners, &Neighbors, &HasRepeatedID](int32 TID)
	{
		const FIndex3i& IDs = TriangleCornerIDs[TID];
		if (HasRepeatedID(IDs))
		{
			Neighbors[TID] = FIndex3i::Invalid();
			return;
		}
		for (int32 SubIdx = 0; SubIdx < 3; ++SubIdx)
		{
			const int32 IDA = IDs[SubIdx];
			const int32 IDB = IDs[(SubIdx + 1) % 3];
			// Search the corners of the edge ID with fewer corners
			const TConstArrayView<int32> CornersA = IDCorners.Get(IDA);
			const TConstArrayView<int32> CornersB = IDCorners.Get(IDB);
			const bool bSearchA = CornersA.Num() <= CornersB.Num();
			const int32 OtherID = bSearchA ? IDB : IDA;
			int32 Found = INDEX_NONE;
			int32 NumFound = 0;
			for (int32 Corner : bSearchA ? CornersA : CornersB)
			{
				const int32 OtherTID = Corner / 3;
				const FIndex3i& OtherIDs = TriangleCornerIDs[OtherTID];
				if (OtherTID != TID && OtherIDs.Contains(OtherID) && !HasRepeatedID(OtherIDs))
				{
					Found = OtherTID;
					if (++NumFound > 1)
					{
						break;
					}
				}
			}
			Neighbors[TID][SubIdx] = NumFound == 1 ? Found : INDEX_NONE;
		}
	}, bParallel ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);
	return Neighbors;
}
} // namespace UE::Geometry
