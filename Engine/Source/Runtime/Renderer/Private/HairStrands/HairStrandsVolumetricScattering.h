// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	HairStrandsVolumetricScattering.h: Hair volumetric multiple scattering 
	[Hu et al. 2026]: voxel strand direction,
	per-pixel collision sharing and spatial filtering of the in-scattered term.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"
#include "ShaderParameterMacros.h"
#include "HairStrandsDefinitions.h"

class FViewInfo;
struct FHairStrandsVisibilityData;
struct FHairStrandsVoxelResources;

// Return true if the volumetric multiple scattering replaces dual scattering
constexpr bool IsHairStrandsVolumetricMultipleScatteringEnabled() { return HAIR_VOLUMETRIC_SCATTERING; }

// Included into FHairStrandsVoxelCommonParameters; the prefix keeps the VirtualVoxel.MultipleScattering_* names the shaders read
BEGIN_SHADER_PARAMETER_STRUCT(FHairStrandsVolumetricScatteringParameters, )
	SHADER_PARAMETER(uint32, MultipleScattering_OctaveCount)
	SHADER_PARAMETER(float, MultipleScattering_Attenuation)
	SHADER_PARAMETER(float, MultipleScattering_Isotropy)
	SHADER_PARAMETER(float, MultipleScattering_Gain)
END_SHADER_PARAMETER_STRUCT()

/// r.HairStrands.MultipleScattering.* octave parameters
FHairStrandsVolumetricScatteringParameters GetHairStrandsVolumetricScatteringParameters();

FHairStrandsVolumetricScatteringParameters GetDefaultHairStrandsVolumetricScatteringParameters();

/// Mean energy LUT 
FRDGTextureRef GetHairStrandsVolumetricScatteringAlbedoLUT(FRDGBuilder& GraphBuilder, const FViewInfo& View);

/// Per-pixel initial collision sampling texture
FRDGTextureRef GetHairStrandsVolumetricCollisionTexture(FRDGBuilder& GraphBuilder, const FHairStrandsVisibilityData* VisibilityData);

/// UAV storing in-scattered radiance
FRDGTextureUAVRef GetHairStrandsVolumetricScatteringUAV(FRDGBuilder& GraphBuilder, const FViewInfo& View);

/// Number of sky directions the shared collision is connected to (0 = all)
uint32 GetHairStrandsVolumetricScatteringSkySampleCount();

/// Transient accumulator of the strand direction per voxel during voxel rasterization
FRDGBufferRef AllocateHairStrandsVoxelDirectionAccumulationBuffer(FRDGBuilder& GraphBuilder, const FHairStrandsVoxelResources& VoxelResources);

/// Normalizes the accumulated directions into the voxel attribute texture
void AddHairStrandsVoxelResolveDirectionPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FHairStrandsVoxelResources& VoxelResources, FRDGBufferRef DirectionAccumulationBuffer);

/// Samples one volumetric collision per hair pixel and allocates the cleared in-scattered radiance layer
void AddHairStrandsVolumetricCollisionPass(FRDGBuilder& GraphBuilder, FViewInfo& View);

/// Spatially filters the in-scattered radiance layer before composition
void RenderHairStrandsVolumetricScatteringFilter(FRDGBuilder& GraphBuilder, TArray<FViewInfo>& Views);
