// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RayTracingGeometryTable.h"

#if RHI_RAYTRACING

uint32 FRayTracingGeometryTable::Acquire(FRHIRayTracingGeometry* Geometry)
{
	if (Geometry == nullptr)
	{
		return InvalidSlot;
	}

	uint32& Slot = GeometryToSlot.FindOrAdd(Geometry, InvalidSlot);

	if (Slot == InvalidSlot)
	{
		if (FreeSlots.IsEmpty())
		{
			Slot = SlotGeometries.Add(Geometry);
			SlotRefCounts.Add(0);
		}
		else
		{
			Slot = FreeSlots.Pop(EAllowShrinking::No);
			SlotGeometries[Slot] = Geometry;
		}
	}

	++SlotRefCounts[Slot];

	return Slot;
}

void FRayTracingGeometryTable::Release(uint32 Slot)
{
	if (Slot == InvalidSlot)
	{
		return;
	}

	check(SlotRefCounts[Slot] > 0);

	if (--SlotRefCounts[Slot] == 0)
	{
		GeometryToSlot.Remove(SlotGeometries[Slot]);
		SlotGeometries[Slot] = nullptr;
		FreeSlots.Push(Slot);
	}
}

uint32 FRayTracingGeometryTable::FindSlot(const FRHIRayTracingGeometry* Geometry) const
{
	const uint32* Slot = GeometryToSlot.Find(Geometry);
	return Slot != nullptr ? *Slot : InvalidSlot;
}

#endif // RHI_RAYTRACING
