// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Scene.InstanceLODOverrides.StateData holds each primitive's (first state, number of states), then one state word per instance from
// FirstStateWord: the LOD instance culling draws the instance at in the top bits, the rest belongs to the system that selects the LODs.
#define INSTANCE_LOD_OVERRIDE_LOD_SHIFT 28
#define INSTANCE_LOD_OVERRIDE_MAX_LODS (1u << (32 - INSTANCE_LOD_OVERRIDE_LOD_SHIFT))
#define INSTANCE_LOD_OVERRIDE_PAYLOAD_MASK ((1u << INSTANCE_LOD_OVERRIDE_LOD_SHIFT) - 1u)
