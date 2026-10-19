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

// When set, the screen space tiled culling of instances is disabled: the tiled culling compute pass is not dispatched and dummy tile culling resources are always bound.
// Shaders sample ambient lighting volumes using the world culling data (see SampleAmbientLightingVolumesFromWorld).
#define D_ALV_DISABLE_TILE_CULLING		1
