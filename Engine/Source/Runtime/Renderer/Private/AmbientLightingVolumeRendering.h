// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EngineDefines.h"
#include "RenderGraph.h"
#include "RenderResource.h"
#include "RenderGraphResources.h"
#include "SceneView.h"
#include "Containers/Array.h"
#include "Components/AmbientLightingVolumeComponent.h"
#include "AmbientLightingVolumeDefinitions.h"

class FScene;
class FViewInfo;
struct FMinimalSceneTextures;



/*=============================================================================
	Ambient lighting volume rendering GPU data
=============================================================================*/

// Per view ambient lighting volume data, bound to shaders as the "ALV" uniform buffer.
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FAmbientLightingVolumeUniformParameters, )
	// Screen tile culling list, first slice is the per tile instance count and later slices are instance indices.
	// Only culled against the 4 side planes and the near plane, so a tile's list is valid at any depth along that tile's frustum.
	SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2DArray<uint>, AmbientLightingVolumeTileCullingDataTexture)
	SHADER_PARAMETER(uint32, AmbientLightingVolumeInstanceCount)
	SHADER_PARAMETER(FUintVector2, AmbientLightingVolumeTileCullingDataTextureResolution)
	SHADER_PARAMETER(uint32, AmbientLightingVolumeTilePixelSize)
	SHADER_PARAMETER(FUintVector3, AmbientLightingVolumeWorldCullingDataTextureResolution)
	SHADER_PARAMETER(FVector3f,    AmbientLightingVolumeWorldCullingDataTextureResolutionInv)
	SHADER_PARAMETER(FVector3f, AmbientLightingVolumeTranslatedWorldCullingAABBMin)
	SHADER_PARAMETER(uint32, AmbientLightingVolumeWorldCullingMaxVoxelInstanceCount)
	SHADER_PARAMETER(FVector3f, AmbientLightingVolumeTranslatedWorldCullingAABBMax)

	// World voxel culling list stored in a 3D texture. See GetALVWorldCullingDataTexel for the layout details.
	SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture3D<uint>, AmbientLightingVolumeWorldCullingDataTexture)

	// Instances stored directly in the shared constant buffer, see FAmbientLightingVolumeGPUInstanceData for the layout.
	SHADER_PARAMETER_ARRAY(FUintVector4, AmbientLightingVolumeInstances, [ALV_INSTANCE_DATA_UINT4_COUNT])
END_GLOBAL_SHADER_PARAMETER_STRUCT()

/*=============================================================================
	Ambient lighting volume rendering common data
=============================================================================*/

// Per-instance GPU data uploaded for each ambient lighting volume, read by GetAmbientLightingVolumeGPUInstanceData() in AmbientLightingVolumeCommon.ush.
// Stored as FP32 with everything that does not depend on the sample position precomputed, since shaders evaluate many instances per pixel.
class FAmbientLightingVolumeGPUInstanceData
{
public:
	// Rows of the translated world to unit volume transform: the volume surface sits at 1 along each local axis.
	FVector4f	TranslatedWorldToUnitVolume[3];

	// Box: half extent / SoftTransitionDistance per axis. Sphere: SoftTransitionDistance / half extent per axis.
	FVector3f	FalloffScale;
	uint32		Flags;			// Bit 0: volume shape (0 box, 1 sphere). Bit 1: tint uses alpha blend mode.

	FVector3f	DiffuseTint;
	float		DistanceFade;	// Per view distance based coverage fade out.

	FVector3f	SpecularTint;
	uint32		Padding1;

	float GetMaximumScale() const;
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
		return PackedData < B.PackedData;
	}
};

struct FAmbientLightingVolumeViewData
{
	uint32 GPUInstanceCount = 0;
	FBox3d TranslatedWorldAABB = FBox3d();

	FRDGBufferRef GPUInstanceCullingDataBuffer = nullptr;
	FRDGBufferSRVRef GPUInstanceCullingDataBufferSRV = nullptr;

	// Uniform buffer bound by every pass sampling the volumes.
	FAmbientLightingVolumeUniformParameters* UniformParameters = nullptr;
	TRDGUniformBufferRef<FAmbientLightingVolumeUniformParameters> UniformBuffer = nullptr;

	// Same content as UniformBuffer above but referencing dummy culling data textures, for the culling passes writing those textures. Null when there is no instance.
	TRDGUniformBufferRef<FAmbientLightingVolumeUniformParameters> CullingUniformBuffer = nullptr;

	FRDGTextureRef		TileCullingDataTextureArray = nullptr;		// First slice is the instance count, later slices are instance indices.
	FRDGTextureSRVRef	TileCullingDataTextureArraySRV = nullptr;
	FRDGTextureUAVRef	TileCullingDataTextureArrayUAV = nullptr;

	FRDGTextureRef		WorldCullingDataTexture = nullptr;
	FRDGTextureSRVRef	WorldCullingDataTextureSRV = nullptr;
	FRDGTextureUAVRef	WorldCullingDataTextureUAV = nullptr;
};


/*=============================================================================
	Ambient lighting volume rendering functions
=============================================================================*/

bool ProjectSupportsAmbientLightingVolumes(FStaticShaderPlatform Platform);
bool PlatformSupportsAmbientLightingVolumesOnLumen(FStaticShaderPlatform Platform);
bool PlatformSupportsDiffuseFromCapture(FStaticShaderPlatform Platform);
bool PlatformUsesAmbientLightingVolumeBilinearUpsample(FStaticShaderPlatform Platform);
bool PlatformUsesAmbientLightingVolumeSingleVolumePerVoxel(FStaticShaderPlatform Platform);
bool ShouldRenderAmbientLightingVolume(const FScene* Scene, const FSceneViewFamily& SceneViewFamily);
bool ShouldRenderAmbientLightingVolumeVisualizationPass(const FScene* Scene, const FSceneViewFamily& SceneViewFamily);

// Fills UniformParameters with no instance and dummy culling resources, for passes embedding the struct in their own uniform buffer when the view has no ambient lighting volume data.
void SetDummyAmbientLightingVolumeUniformParameters(FRDGBuilder& GraphBuilder, FAmbientLightingVolumeUniformParameters& UniformParameters);

void SetDummyAmbientLightingVolumeForView(FRDGBuilder& GraphBuilder, FViewInfo& View);
void SetDummyAmbientLightingVolumeForViews(FRDGBuilder& GraphBuilder, TArray<FViewInfo>& Views);
void SetDummyAmbientLightingVolumeForViews(FRDGBuilder& GraphBuilder, TArray<FViewInfo*>& Views);

void InitAmbientLightingVolumesForViews(
	const FScene* Scene,
	TArray<FViewInfo>& Views,
	const FSceneViewFamily& SceneViewFamily,
	FRDGBuilder& GraphBuilder);

/**
 * Mobile deferred only. Bakes the ambient lighting volume diffuse and specular tints of each view into its own texture,
 * downsampled from the scene textures extent by r.AmbientLightingVolume.MobileBakedTintsDownsample, so the lighting passes
 * only fetch and upsample it instead of evaluating the volumes per pixel. OutBakedTintsTextures is indexed like Views, and left empty when nothing is baked.
 */
void RenderMobileAmbientLightingVolumeBakedTints(
	FRDGBuilder& GraphBuilder,
	TArrayView<FViewInfo> Views,
	FRDGTextureRef SceneDepthTexture,
	FIntPoint Extent,
	bool bIsMobileMultiView,
	TArray<FRDGTextureRef>& OutBakedTintsTextures);

// Mobile deferred only. Baked ambient lighting volume tints per pixel bound to the directional light shader.
BEGIN_SHADER_PARAMETER_STRUCT(FMobileAmbientLightingVolumeBakedTintsParameters, )
	// Baked by RenderMobileAmbientLightingVolumeBakedTints(), see PackALVBakedTintsAndSelectionBits().
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint2>, AmbientLightingVolumeBakedTintsTexture)
	SHADER_PARAMETER(uint32, AmbientLightingVolumeBakedTintsEnabled)
	// Either 1 or 2. Texel N of the baked tints texture holds the full resolution pixel N * DownsampleFactor.
	SHADER_PARAMETER(uint32, AmbientLightingVolumeBakedTintsDownsampleFactor)
END_SHADER_PARAMETER_STRUCT()

// Sets up the parameters from a view's texture baked by RenderMobileAmbientLightingVolumeBakedTints(), binding a dummy texture with Enabled = 0 when not produced.
FMobileAmbientLightingVolumeBakedTintsParameters GetMobileAmbientLightingVolumeBakedTintsParameters(FRDGBuilder& GraphBuilder, FRDGTextureRef BakedTintsTexture);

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

FScreenPassTexture RenderAmbientLightingVolumeTileCullingVisualizationPostProcess(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FScreenPassTexture& ScreenPassSceneColor,
	const FScreenPassTexture& SceneDepth,
	const FScreenPassRenderTarget& OverrideOutput);

FScreenPassTexture RenderAmbientLightingVolumeWorldCullingVisualizationPostProcess(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FScreenPassTexture& ScreenPassSceneColor,
	const FScreenPassTexture& SceneDepth,
	const FScreenPassRenderTarget& OverrideOutput);
