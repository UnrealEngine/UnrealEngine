// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "RHIDefinitions.h"

#if RHI_RAYTRACING

class FRHIRayTracingGeometry;

// Gives each geometry referenced by a cached ray tracing instance a slot that stays the same while any instance references it.
// Slots are resolved when instances are added, so building an instance stream needs no per-instance hash lookup.
// The table holds no reference on the geometries.
class FRayTracingGeometryTable
{
public:

	static constexpr uint32 InvalidSlot = UINT32_MAX;

	// Adds a reference to the slot of Geometry, allocating one if needed. Returns InvalidSlot for a null geometry.
	uint32 Acquire(FRHIRayTracingGeometry* Geometry);

	// Releases a reference from Acquire(). The slot is freed for reuse when its last reference is released.
	void Release(uint32 Slot);

	// Returns InvalidSlot if no cached instance references Geometry.
	uint32 FindSlot(const FRHIRayTracingGeometry* Geometry) const;

	FRHIRayTracingGeometry* GetGeometry(uint32 Slot) const
	{
		return SlotGeometries[Slot];
	}

	// Size of the slot index range, including free slots.
	uint32 GetNumSlots() const
	{
		return SlotGeometries.Num();
	}

	uint32 GetNumLiveSlots() const
	{
		return GeometryToSlot.Num();
	}

private:

	TArray<FRHIRayTracingGeometry*> SlotGeometries;
	TArray<uint32> SlotRefCounts;
	TArray<uint32> FreeSlots;
	TMap<const FRHIRayTracingGeometry*, uint32> GeometryToSlot;
};

#endif // RHI_RAYTRACING
