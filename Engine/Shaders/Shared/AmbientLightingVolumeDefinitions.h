// Copyright Epic Games, Inc. All Rights Reserved.

/*================================================================================================
	AmbientLightingVolumeDefinitions.h: Used in shaders and C++ code to define common constants
	!!! Changing this file requires recompilation of the engine !!!
=================================================================================================*/
#pragma once

// Maximum number of ambient lighting volume instances submitted to the GPU per view.
// Instances are stored in a constant buffer array within the per view "ALV" uniform buffer (see FAmbientLightingVolumeUniformParameters).
#define ALV_MAX_INSTANCE_COUNT			64

// Number of uint4 used to pack a single instance (see FAmbientLightingVolumeGPUInstanceData).
#define ALV_UINT4_PER_INSTANCE			3

// Total uint4 count of the per view instance constant buffer array (192 uint4 = 3072 bytes).
#define ALV_INSTANCE_DATA_UINT4_COUNT	(ALV_MAX_INSTANCE_COUNT * ALV_UINT4_PER_INSTANCE)

// ALVs diffuse capture is stored from the 8x8x6 cubebmap bottom mips in the ReflectionCubemap array.
// This matches GDiffuseIrradianceResultMips.
#define AMBIENTLIGHTINGVOLUME_DIFFUSE_MIP_COUNT	4
