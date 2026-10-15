// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MoverTypes.h"

// Per-frame record of a data collection, indexed by server frame: a ring of Capacity slots, each its own deep copy of
// the collection as it was at the end of that frame. Made for state a rollback must put back to where the resimulated
// frame started (the simulation's local state); any collection kept per frame fits. A frame older than Capacity frames
// is gone. Nothing in it is specific to ChaosMover; it lives here until another Mover backend needs it.
struct FMoverDataCollectionHistory
{
	CHAOSMOVER_API void Reset(int32 InCapacity);

	// Stores State as the collection at the end of ServerFrame.
	CHAOSMOVER_API void Record(int32 ServerFrame, const FMoverDataCollection& State);

	// Copies the collection recorded for ServerFrame into Out and returns true. Returns false and leaves Out untouched
	// when that frame was never recorded or has been overwritten.
	CHAOSMOVER_API bool Restore(int32 ServerFrame, FMoverDataCollection& Out) const;

	int32 Capacity() const { return Slots.Num(); }

private:
	struct FSlot
	{
		int32 ServerFrame = INDEX_NONE;
		FMoverDataCollection State;
	};

	TArray<FSlot> Slots;
};
