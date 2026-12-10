// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A player-inventory simulation used to benchmark closed-mode native code called from Verse.
//
// This exercises the engine containers that gameplay code leans on: TMap lookups and removals,
// TArray growth, scans and sorts, and short FString event-log entries. All state is owned by the
// native module and persists across calls.

#include "Algo/Sort.h"
#include "BenchmarkCommon.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "VerseBenchmarkNative.gen.h"

namespace verse
{
namespace InventoryBench
{
using BenchmarkCommon::FChecksum;
using BenchmarkCommon::FRandom;

constexpr int32 SlotCapacity = 48;
constexpr int32 ItemKinds = 64;
constexpr int32 EventLogLength = 16;

struct FItemStack
{
	int32 ItemId = 0; // 0 means the slot is empty.
	int32 Count = 0;
	int32 Durability = 0;
};

struct FPlayerInventory
{
	TArray<FItemStack> Slots;
	TMap<int32, int32> ItemToSlot;
	TArray<FString> EventLog;
	int64 Gold = 0;
	int32 CraftCount = 0;
	int32 SortCount = 0;
	FRandom Random;
};

TArray<FPlayerInventory> GPlayers;

int32 MaxStack(int32 ItemId)
{
	return (ItemId % 4 + 1) * 16;
}

int32 ItemValue(int32 ItemId)
{
	return 5 + (ItemId * 37) % 95;
}

void LogEvent(FPlayerInventory& Player, const TCHAR* Action, int32 ItemId, int32 Count)
{
	FString Entry(Action);
	Entry += TEXT(' ');
	Entry.AppendInt(ItemId);
	Entry += TEXT('x');
	Entry.AppendInt(Count);
	if (Player.EventLog.Num() >= EventLogLength)
	{
		Player.EventLog.RemoveAt(0, EAllowShrinking::No);
	}
	Player.EventLog.Add(MoveTemp(Entry));
}

void ClearSlot(FPlayerInventory& Player, int32 SlotIndex)
{
	FItemStack& Slot = Player.Slots[SlotIndex];
	if (const int32* Mapped = Player.ItemToSlot.Find(Slot.ItemId); Mapped && *Mapped == SlotIndex)
	{
		Player.ItemToSlot.Remove(Slot.ItemId);
	}
	Slot = FItemStack();
}

// Returns the number of items that did not fit.
FORCENOINLINE int32 Pickup(FPlayerInventory& Player, int32 ItemId, int32 Count)
{
	if (const int32* Mapped = Player.ItemToSlot.Find(ItemId))
	{
		FItemStack& Slot = Player.Slots[*Mapped];
		const int32 Added = FMath::Min(Count, MaxStack(ItemId) - Slot.Count);
		Slot.Count += Added;
		Count -= Added;
	}
	while (Count > 0)
	{
		int32 Free = Player.Slots.IndexOfByPredicate([](const FItemStack& Slot) { return Slot.ItemId == 0; });
		if (Free == INDEX_NONE)
		{
			if (Player.Slots.Num() >= SlotCapacity)
			{
				break;
			}
			Free = Player.Slots.AddDefaulted();
		}
		FItemStack& Slot = Player.Slots[Free];
		Slot.ItemId = ItemId;
		Slot.Count = FMath::Min(Count, MaxStack(ItemId));
		Slot.Durability = 50 + ItemId;
		Count -= Slot.Count;
		Player.ItemToSlot.Add(ItemId, Free);
	}
	LogEvent(Player, TEXT("pickup"), ItemId, Count);
	return Count;
}

int32 RandomOccupiedSlot(FPlayerInventory& Player)
{
	if (Player.Slots.Num() == 0)
	{
		return INDEX_NONE;
	}
	const int32 Start = Player.Random.Range(Player.Slots.Num());
	for (int32 Offset = 0; Offset < Player.Slots.Num(); ++Offset)
	{
		const int32 Index = (Start + Offset) % Player.Slots.Num();
		if (Player.Slots[Index].ItemId != 0)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

FORCENOINLINE void Consume(FPlayerInventory& Player)
{
	const int32 SlotIndex = RandomOccupiedSlot(Player);
	if (SlotIndex == INDEX_NONE)
	{
		return;
	}
	FItemStack& Slot = Player.Slots[SlotIndex];
	const int32 ItemId = Slot.ItemId;
	const int32 Used = FMath::Min(Slot.Count, Player.Random.Between(1, 4));
	Slot.Count -= Used;
	if (Slot.Count == 0)
	{
		ClearSlot(Player, SlotIndex);
	}
	LogEvent(Player, TEXT("use"), ItemId, Used);
}

FORCENOINLINE void Craft(FPlayerInventory& Player)
{
	const int32 A = RandomOccupiedSlot(Player);
	const int32 B = RandomOccupiedSlot(Player);
	if (A == INDEX_NONE || B == INDEX_NONE || A == B || Player.Slots[A].Count < 2 || Player.Slots[B].Count < 2)
	{
		return;
	}
	const int32 Output = (Player.Slots[A].ItemId * 3 + Player.Slots[B].ItemId) % ItemKinds + 1;
	for (int32 Input : {A, B})
	{
		Player.Slots[Input].Count -= 2;
		if (Player.Slots[Input].Count == 0)
		{
			ClearSlot(Player, Input);
		}
	}
	++Player.CraftCount;
	Pickup(Player, Output, 1);
}

FORCENOINLINE void Sell(FPlayerInventory& Player)
{
	const int32 SlotIndex = RandomOccupiedSlot(Player);
	if (SlotIndex == INDEX_NONE)
	{
		return;
	}
	const FItemStack Slot = Player.Slots[SlotIndex];
	Player.Gold += static_cast<int64>(Slot.Count) * ItemValue(Slot.ItemId);
	ClearSlot(Player, SlotIndex);
	LogEvent(Player, TEXT("sell"), Slot.ItemId, Slot.Count);
}

FORCENOINLINE void WearEquipment(FPlayerInventory& Player)
{
	for (int32 Index = 0; Index < Player.Slots.Num(); ++Index)
	{
		FItemStack& Slot = Player.Slots[Index];
		if (Slot.ItemId != 0 && --Slot.Durability <= 0)
		{
			LogEvent(Player, TEXT("broke"), Slot.ItemId, Slot.Count);
			ClearSlot(Player, Index);
		}
	}
}

FORCENOINLINE void SortInventory(FPlayerInventory& Player)
{
	Algo::Sort(Player.Slots, [](const FItemStack& L, const FItemStack& R) {
		if ((L.ItemId == 0) != (R.ItemId == 0))
		{
			return R.ItemId == 0;
		}
		if (L.ItemId != R.ItemId)
		{
			return L.ItemId < R.ItemId;
		}
		return L.Count > R.Count;
	});
	while (Player.Slots.Num() > 0 && Player.Slots.Last().ItemId == 0)
	{
		Player.Slots.Pop(EAllowShrinking::No);
	}
	Player.ItemToSlot.Reset();
	for (int32 Index = 0; Index < Player.Slots.Num(); ++Index)
	{
		Player.ItemToSlot.FindOrAdd(Player.Slots[Index].ItemId, Index);
	}
	++Player.SortCount;
}
} // namespace InventoryBench

using namespace InventoryBench;

void Benchmarks::BenchInventoryReset(int64 Seed, int64 PlayerCount)
{
	const int32 Count = static_cast<int32>(FMath::Clamp<int64>(PlayerCount, 1, 1 << 16));
	GPlayers.Reset();
	GPlayers.SetNum(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		GPlayers[Index].Random.Seed(Seed * 1000003 + Index);
	}
}

void Benchmarks::BenchInventoryTurn(int64 PlayerIndex, int64 OpCount)
{
	if (!GPlayers.IsValidIndex(static_cast<int32>(PlayerIndex)))
	{
		return;
	}
	FPlayerInventory& Player = GPlayers[static_cast<int32>(PlayerIndex)];
	for (int64 Op = 0; Op < OpCount; ++Op)
	{
		const int32 Roll = Player.Random.Range(100);
		if (Roll < 45)
		{
			const int32 Count = Player.Random.Between(1, 8);
			const int32 ItemId = Player.Random.Between(1, ItemKinds);
			Pickup(Player, ItemId, Count);
		}
		else if (Roll < 65)
		{
			Consume(Player);
		}
		else if (Roll < 80)
		{
			Craft(Player);
		}
		else if (Roll < 92)
		{
			Sell(Player);
		}
		else if (Roll < 98)
		{
			WearEquipment(Player);
		}
		else
		{
			SortInventory(Player);
		}
	}
}

int64 Benchmarks::BenchInventoryChecksum()
{
	FChecksum Checksum;
	for (const FPlayerInventory& Player : GPlayers)
	{
		Checksum.Add(Player.Gold);
		Checksum.Add(Player.CraftCount);
		Checksum.Add(Player.SortCount);
		Checksum.Add(Player.Slots.Num());
		for (const FItemStack& Slot : Player.Slots)
		{
			Checksum.Add(Slot.ItemId);
			Checksum.Add(Slot.Count);
			Checksum.Add(Slot.Durability);
		}
		Checksum.Add(Player.ItemToSlot.Num());
		for (const FString& Entry : Player.EventLog)
		{
			for (TCHAR Char : Entry)
			{
				Checksum.Add(Char);
			}
		}
	}
	return Checksum.Get();
}
} // namespace verse
