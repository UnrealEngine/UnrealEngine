// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EngineDefines.h"
#include "RenderGraph.h"
#include "RenderResource.h"
#include "RenderGraphResources.h"
#include "SceneView.h"
#include "Containers/Array.h"
#include "Components/AmbientLightingVolumeComponent.h"

class FScene;
class FViewInfo;
struct FMinimalSceneTextures;



/*=============================================================================
	Ambient lighting volume rendering GPU data
=============================================================================*/

BEGIN_SHADER_PARAMETER_STRUCT(FAmbientLightingVolumeCommonParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, AmbientLightingVolumeInstances)

	// Screen tile culling list, first slice is the per tile instance count and later slices are instance indices.
	// Only culled against the 4 side planes and the near plane, so a tile's list is valid at any depth along that tile's frustum.
	SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2DArray<uint>, AmbientLightingVolumeTileCullingDataTexture)
	SHADER_PARAMETER(uint32, AmbientLightingVolumeInstanceCount)
	SHADER_PARAMETER(FUintVector2, AmbientLightingVolumeTileCullingDataTextureResolution)
	SHADER_PARAMETER(uint32, AmbientLightingVolumeTilePixelSize)
	SHADER_PARAMETER(FVector2f, AmbientLightingVolumeWorldCullingDataTextureResolutionInv)
	SHADER_PARAMETER(FUintVector2, AmbientLightingVolumeWorldCullingDataTextureResolution)
	SHADER_PARAMETER(FVector3f, AmbientLightingVolumeTranslatedWorldCullingAABBMin)
	SHADER_PARAMETER(FVector3f, AmbientLightingVolumeTranslatedWorldCullingAABBMax)
	SHADER_PARAMETER(uint32, AmbientLightingVolumeWorldCullingMaxInstanceCount)

	// World voxel culling list, first slice is the per voxel instance count and later slices are instance indices.
	// NOTE: this could be extended to 3D later.
	SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2DArray<uint>, AmbientLightingVolumeWorldCullingDataTexture)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FAmbientLightingVolumeUniformParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FAmbientLightingVolumeCommonParameters, AmbientLightingVolumeCommon)
END_SHADER_PARAMETER_STRUCT()

/*=============================================================================
	Ambient lighting volume rendering common data
=============================================================================*/

// Per-instance GPU data uploaded for each ambient lighting volume.
// Layout matches the shader-side struct defined in AmbientLightingVolumeCommon.ush.
class FAmbientLightingVolumeGPUInstanceData
{
public:
	uint32 Data0[4]; // XYZ = X axis, W = TranslatedWorldPosition X
	uint32 Data1[4]; // XYZ = Y axis, W = TranslatedWorldPosition Y
	uint32 Data2[4]; // XYZ = Z axis, W = TranslatedWorldPosition Z
	uint32 Data3[4]; // XYZ = Scales, W = SoftTransitionDistance
	uint32 Data4[4]; // XYZ=Tint	, W = bit field for volume shape and blend mode.
	uint32 Data5[4]; // XYZ=SpecularTint, W = unused.

	float GetMaximumScale()
	{
		auto AsFloat = [](uint32 X)
		{
			union { uint32 U; float F; } FU = { X };
			return FU.F;
		};

		if ((Data4[3] & 0x1) == uint32(UAmbientLightingVolumeComponentShape::Sphere))
		{
			// Bounding sphere over the ellipsoid.
			return FMath::Max3(AsFloat(Data3[0]), AsFloat(Data3[1]), AsFloat(Data3[2]));
		}

		// Box as AABB so bounding sphere of radius matching the diagonal.
		float BoxX = AsFloat(Data3[0]);
		float BoxY = AsFloat(Data3[1]);
		float BoxZ = AsFloat(Data3[2]);
		return FMath::Sqrt(BoxX * BoxX + BoxY * BoxY + BoxZ * BoxZ);
		
	}
};

class FAmbientLightingVolumeSortKey
{
public:
	union
	{
		uint64 PackedData;

		struct
		{
			uint64 Index : 16; // Index of the volume
			uint64 Distance : 32; // then by distance
			uint64 Priority : 16; // First order by priority
		} AmbientLightVolume;
	};

	FORCEINLINE bool operator!=(FAmbientLightingVolumeSortKey B) const
	{
		return PackedData != B.PackedData;
	}

	FORCEINLINE bool operator<(FAmbientLightingVolumeSortKey B) const
	{
		return PackedData > B.PackedData;
	}
};

struct FAmbientLightingVolumeViewData
{
	uint32 GPUInstanceCount = 0;
	FBox3d TranslatedWorldAABB = FBox3d();

	FRDGBufferRef GPUInstanceDataBuffer = nullptr;
	FRDGBufferSRVRef GPUInstanceDataBufferSRV = nullptr;

	FRDGBufferRef GPUInstanceCullingDataBuffer = nullptr;
	FRDGBufferSRVRef GPUInstanceCullingDataBufferSRV = nullptr;

	TRDGUniformBufferRef<FAmbientLightingVolumeUniformParameters> UniformBuffer = nullptr;
	FAmbientLightingVolumeUniformParameters UniformParametersStruct;

	FRDGTextureRef		TileCullingDataTextureArray = nullptr;		// First slice is the instance count, later slices are instance indices.
	FRDGTextureSRVRef	TileCullingDataTextureArraySRV = nullptr;
	FRDGTextureUAVRef	TileCullingDataTextureArrayUAV = nullptr;

	FRDGTextureRef		WorldCullingDataTextureArray = nullptr;		// First slice is the instance count, later slices are instance indices.
	FRDGTextureSRVRef	WorldCullingDataTextureArraySRV = nullptr;
	FRDGTextureUAVRef	WorldCullingDataTextureArrayUAV = nullptr;
};


/*=============================================================================
	Ambient lighting volume rendering functions
=============================================================================*/

bool ProjectSupportsAmbientLightingVolumes(FStaticShaderPlatform Platform);
bool PlatformSupportsAmbientLightingVolumesOnLumen(FStaticShaderPlatform Platform);
bool PlatformSupportsDiffuseFromCapture(FStaticShaderPlatform Platform);
bool AreRuntimeReflectionCapturesAllowed(FStaticShaderPlatform Platform);
bool ShouldRenderAmbientLightingVolume(const FScene* Scene, const FSceneViewFamily& SceneViewFamily);
bool ShouldRenderAmbientLightingVolumeVisualizationPass(const FScene* Scene, const FSceneViewFamily& SceneViewFamily);

void SetDummyAmbientLightingVolumeForView(FRDGBuilder& GraphBuilder, FViewInfo& View);
void SetDummyAmbientLightingVolumeForViews(FRDGBuilder& GraphBuilder, TArray<FViewInfo>& Views);
void SetDummyAmbientLightingVolumeForViews(FRDGBuilder& GraphBuilder, TArray<FViewInfo*>& Views);

void InitAmbientLightingVolumesForViews(
	const FScene* Scene,
	TArray<FViewInfo>& Views,
	const FSceneViewFamily& SceneViewFamily,
	FRDGBuilder& GraphBuilder);

struct FScreenPassTexture;
struct FScreenPassRenderTarget;

/**
 * True when the r.AmbientLightingVolume.DebugWireframe view and its legend are both enabled, the OnScreenDebug show flag
 * permits screen-space debug overlays, and the scene has volumes to describe. Always false in Test and Shipping configs.
 */
bool ShouldRenderAmbientLightingVolumePriorityLegend(const FScene* Scene, const FSceneViewFamily& SceneViewFamily);

/**
 * Draws the on-screen key for the wireframe debug view: a gradient strip labelled with the range of VolumeSortPriority
 * values present in the scene, the submitted-vs-total volume count. Does nothing in Test and Shipping configs.
 */
void AddAmbientLightingVolumePriorityLegendPass(FRDGBuilder& GraphBuilder, const FScene* Scene, const FViewInfo& View, FScreenPassRenderTarget Output);

FScreenPassTexture RenderAmbientLightingVolumeVisualizationPostProcess(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FScreenPassTexture& ScreenPassSceneColor,
	const FScreenPassTexture& SceneDepth,
	const FScreenPassRenderTarget& OverrideOutput);
