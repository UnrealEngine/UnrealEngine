// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Scene.InstanceLODOverrides.InstanceStates holds two words per GPU scene instance. The state word: the LOD instance culling draws the
// instance at in the top bits, the rest belongs to the system that selects the LODs. Then the state index, valid when overridden.
#define INSTANCE_LOD_OVERRIDE_LOD_SHIFT 28
#define INSTANCE_LOD_OVERRIDE_MAX_LODS ((1u << (32 - INSTANCE_LOD_OVERRIDE_LOD_SHIFT)) - 1u)
#define INSTANCE_LOD_OVERRIDE_PAYLOAD_MASK ((1u << INSTANCE_LOD_OVERRIDE_LOD_SHIFT) - 1u)
#define INSTANCE_LOD_OVERRIDE_NOT_OVERRIDDEN 0xFFFFFFFFu
#define INSTANCE_LOD_OVERRIDE_NUM_INSTANCE_BYTES 8u

#ifndef __cplusplus
uint GetInstanceLODOverrideLOD(uint State)
{
	return State >> INSTANCE_LOD_OVERRIDE_LOD_SHIFT;
}
#endif
