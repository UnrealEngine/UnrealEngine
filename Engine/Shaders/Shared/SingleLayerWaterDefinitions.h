// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*================================================================================================
	SingleLayerWaterDefinitions.h: 
	Used in shaders and C++ code to define common constants
	!!! Changing this file requires recompilation of the engine !!!
=================================================================================================*/
#pragma once

#define SLW_TILE_SIZE_XY (8U)

// The water tile mask has 1 bit per tile and each uint holds a block of 8x4 tiles, so any aligned 2x2 group of tiles is in one word.
#define SLW_TILE_MASK_BLOCK_SIZE_X (8U)
#define SLW_TILE_MASK_BLOCK_SIZE_Y (4U)
