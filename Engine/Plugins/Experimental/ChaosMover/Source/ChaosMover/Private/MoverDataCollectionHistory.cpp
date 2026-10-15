// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/MoverDataCollectionHistory.h"

void FMoverDataCollectionHistory::Reset(int32 InCapacity)
{
	Slots.Reset();
	Slots.SetNum(FMath::Max(InCapacity, 1));
}

void FMoverDataCollectionHistory::Record(int32 ServerFrame, const FMoverDataCollection& State)
{
	if (Slots.IsEmpty() || ServerFrame < 0)
	{
		return;
	}
	FSlot& Slot = Slots[ServerFrame % Slots.Num()];
	Slot.ServerFrame = ServerFrame;
	// Assignment: the collection's copy constructor shares struct instances, operator= copies them
	Slot.State = State;
}

bool FMoverDataCollectionHistory::Restore(int32 ServerFrame, FMoverDataCollection& Out) const
{
	if (Slots.IsEmpty() || ServerFrame < 0)
	{
		return false;
	}
	const FSlot& Slot = Slots[ServerFrame % Slots.Num()];
	if (Slot.ServerFrame != ServerFrame)
	{
		return false;
	}
	Out = Slot.State;
	return true;
}
