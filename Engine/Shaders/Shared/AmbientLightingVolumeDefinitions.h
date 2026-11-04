// Copyright Epic Games, Inc. All Rights Reserved.

/*================================================================================================
	AmbientLightingVolumeDefinitions.h: Used in shaders and C++ code to define common constants
	!!! Changing this file requires recompilation of the engine !!!
=================================================================================================*/
#pragma once

// Maximum number of ambient lighting volume instances submitted to the GPU per view.
// Instances are stored in a constant buffer array within the per view "ALV" uniform buffer (see FAmbientLightingVolumeUniformParameters).
#define ALV_MAX_INSTANCE_COUNT			64

// Number of uint4 used to store a single instance (see FAmbientLightingVolumeGPUInstanceData).
#define ALV_UINT4_PER_INSTANCE			6

// Total uint4 count of the per view instance constant buffer array (384 uint4 = 6144 bytes).
#define ALV_INSTANCE_DATA_UINT4_COUNT	(ALV_MAX_INSTANCE_COUNT * ALV_UINT4_PER_INSTANCE)

// Number of float4 used to store the culling data of a single instance, holding the min then the max of its translated world space AABB.
#define ALV_CULLING_FLOAT4_PER_INSTANCE	2
