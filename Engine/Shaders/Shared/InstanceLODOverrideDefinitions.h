// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Scene.InstanceLODOverrides.StateData holds each primitive's (first state, number of states), then one state word per instance from
// FirstStateWord: the LOD instance culling draws the instance at in the top bits, the rest belongs to the system that selects the LODs.
#define INSTANCE_LOD_OVERRIDE_LOD_SHIFT 28
#define INSTANCE_LOD_OVERRIDE_MAX_LODS (1u << (32 - INSTANCE_LOD_OVERRIDE_LOD_SHIFT))
#define INSTANCE_LOD_OVERRIDE_PAYLOAD_MASK ((1u << INSTANCE_LOD_OVERRIDE_LOD_SHIFT) - 1u)
#define INSTANCE_LOD_OVERRIDE_NO_STATE 0u

#ifndef __cplusplus
uint GetInstanceLODOverrideLOD(uint State)
{
	return State >> INSTANCE_LOD_OVERRIDE_LOD_SHIFT;
}

bool TryGetInstanceLODOverrideStateIndexFrom(ByteAddressBuffer StateData, uint NumStateRanges, uint PrimitiveId, uint InstanceIndex, out uint OutStateIndex)
{
	OutStateIndex = INSTANCE_LOD_OVERRIDE_NO_STATE;
	if (PrimitiveId >= NumStateRanges)
	{
		return false;
	}

	const uint2 StateRange = StateData.Load2(PrimitiveId * 8u);
	if (InstanceIndex >= StateRange.y)
	{
		return false;
	}

	OutStateIndex = StateRange.x + InstanceIndex;
	return true;
}

bool TryGetInstanceLODOverrideStateFrom(ByteAddressBuffer StateData, uint NumStateRanges, uint FirstStateWord, uint PrimitiveId, uint InstanceIndex, out uint OutState)
{
	OutState = INSTANCE_LOD_OVERRIDE_NO_STATE;
	uint StateIndex = INSTANCE_LOD_OVERRIDE_NO_STATE;
	if (!TryGetInstanceLODOverrideStateIndexFrom(StateData, NumStateRanges, PrimitiveId, InstanceIndex, StateIndex))
	{
		return false;
	}

	OutState = StateData.Load((FirstStateWord + StateIndex) * 4u);
	return true;
}
#endif
