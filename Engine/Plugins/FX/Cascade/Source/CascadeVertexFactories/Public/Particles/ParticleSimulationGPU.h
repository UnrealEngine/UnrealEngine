// Copyright Epic Games, Inc. All Rights Reserved.

/*==============================================================================
	ParticleSimulationGPU.h: Interface to GPU particle simulation.
==============================================================================*/

#pragma once

#include "CoreMinimal.h"

/*------------------------------------------------------------------------------
	Constants to tune memory and performance for GPU particle simulation.
------------------------------------------------------------------------------*/

/** The texture size allocated for GPU simulation. */
extern CASCADEVERTEXFACTORIES_API int32 GParticleSimulationTextureSizeX;
extern CASCADEVERTEXFACTORIES_API int32 GParticleSimulationTextureSizeY;

/** The tile size. Texture space is allocated in TileSize x TileSize units. */
extern CASCADEVERTEXFACTORIES_API const int32 GParticleSimulationTileSize;
extern CASCADEVERTEXFACTORIES_API const int32 GParticlesPerTile;

