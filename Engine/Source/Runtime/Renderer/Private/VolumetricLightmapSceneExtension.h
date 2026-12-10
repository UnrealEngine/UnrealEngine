// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PrecomputedVolumetricLightmap.h"
#include "SceneExtensions.h"
#include "SceneUniformBuffer.h"
#include "ShaderParameterMacros.h"

class FRDGBuilder;
class FRHICommandListImmediate;
class FScene;
class FSceneViewFamily;
class FViewInfo;
struct FSceneTextures;
enum class EShadingPath;

class FVolumetricLightmapInterpolation
{
public:
	FVector4f IndirectLightingSHCoefficients0[3];
	FVector4f IndirectLightingSHCoefficients1[3];
	FVector4f IndirectLightingSHCoefficients2;
	FVector4f IndirectLightingSHSingleCoefficient;
	FVector4f PointSkyBentNormal;
	float DirectionalLightShadowing;
	uint32 LastUsedSceneFrameNumber;
};

/**
 * Scene UB block of the scene's volumetric lightmap (Scene.VolumetricLightmap.*).
 * Black textures and zero constants when the scene has no lightmap data.
 * The block is the same for every view of the scene, including views that hide the volumetric lightmap.
 */
BEGIN_SHADER_PARAMETER_STRUCT(FVolumetricLightmapSceneParameters, RENDERER_API)
	SHADER_PARAMETER(FVector3f, WorldToUVScale)
	SHADER_PARAMETER(FVector3f, WorldToUVAdd)
	SHADER_PARAMETER(FVector3f, IndirectionTextureSize)
	SHADER_PARAMETER(float, BrickSize)
	SHADER_PARAMETER(FVector3f, BrickTexelSize)
	SHADER_PARAMETER_TEXTURE(Texture3D<uint4>, IndirectionTexture)
	SHADER_PARAMETER_TEXTURE(Texture3D, BrickAmbientVector)
	SHADER_PARAMETER_TEXTURE(Texture3D, BrickSHCoefficients0)
	SHADER_PARAMETER_TEXTURE(Texture3D, BrickSHCoefficients1)
	SHADER_PARAMETER_TEXTURE(Texture3D, BrickSHCoefficients2)
	SHADER_PARAMETER_TEXTURE(Texture3D, BrickSHCoefficients3)
	SHADER_PARAMETER_TEXTURE(Texture3D, BrickSHCoefficients4)
	SHADER_PARAMETER_TEXTURE(Texture3D, BrickSHCoefficients5)
	SHADER_PARAMETER_TEXTURE(Texture3D, SkyBentNormalBrickTexture)
	SHADER_PARAMETER_TEXTURE(Texture3D, DirectionalLightShadowingBrickTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, BrickAmbientVectorSampler)
	SHADER_PARAMETER_SAMPLER(SamplerState, TextureSampler0)
	SHADER_PARAMETER_SAMPLER(SamplerState, TextureSampler1)
	SHADER_PARAMETER_SAMPLER(SamplerState, TextureSampler2)
	SHADER_PARAMETER_SAMPLER(SamplerState, TextureSampler3)
	SHADER_PARAMETER_SAMPLER(SamplerState, TextureSampler4)
	SHADER_PARAMETER_SAMPLER(SamplerState, TextureSampler5)
	SHADER_PARAMETER_SAMPLER(SamplerState, SkyBentNormalTextureSampler)
	SHADER_PARAMETER_SAMPLER(SamplerState, DirectionalLightShadowingTextureSampler)
END_SHADER_PARAMETER_STRUCT()

DECLARE_SCENE_UB_STRUCT(FVolumetricLightmapSceneParameters, VolumetricLightmap, RENDERER_API)

/** The precomputed volumetric lightmaps of a scene's levels. */
class FVolumetricLightmapSceneExtension final : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FVolumetricLightmapSceneExtension);

public:
	FVolumetricLightmapSceneExtension(FScene& InScene);

	static bool ShouldCreateExtension(FScene& InScene) { return true; }

	//~ Begin ISceneExtension Interface.
	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;
	//~ End ISceneExtension Interface.

	/** Game thread: the level volume is added / removed on the render thread. */
	void AddPrecomputedVolumetricLightmap(const FPrecomputedVolumetricLightmap* Volume, bool bIsPersistentLevel);
	void RemovePrecomputedVolumetricLightmap(const FPrecomputedVolumetricLightmap* Volume);

	/** Render thread. */
	bool HasData() const;
	const FPrecomputedVolumetricLightmap* GetLevelVolumetricLightmap() const;

	/** Whether the scene has volumetric lightmap data; tolerates a null scene. */
	static bool HasVolumetricLightmap(const FScene* InScene);

	/** The VolumetricLightmap block values of the scene's lightmap data; black textures and zero constants when the scene is null or has no data. */
	static FVolumetricLightmapSceneParameters GetSceneParameters(const FScene* InScene);

	/** Render thread. Every 10th scene frame, drops the interpolations unused for 100 frames. */
	void TrimCPUInterpolationCache();

	/** Draws the volumetric lightmap samples into scene color and GBufferB of each view (show flag VisualizeVolumetricLightmap). */
	void RenderVisualization(FRDGBuilder& GraphBuilder, TArrayView<const FViewInfo> Views, const FSceneViewFamily& ViewFamily, const FSceneTextures& SceneTextures) const;

	TMap<FVector, FVolumetricLightmapInterpolation> CPUInterpolationCache;

private:
	class FRenderer final : public ISceneExtensionRenderer
	{
		DECLARE_SCENE_EXTENSION_RENDERER(FRenderer, FVolumetricLightmapSceneExtension);

	public:
		FRenderer(FSceneRendererBase& InSceneRenderer)
			: ISceneExtensionRenderer(InSceneRenderer)
		{
		}

		//~ Begin ISceneExtensionRenderer Interface.
		virtual void UpdateSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniforms) override;
		//~ End ISceneExtensionRenderer Interface.
	};

	void AddLevelVolume   (FRHICommandListImmediate& RHICmdList, const class FPrecomputedVolumetricLightmap* InVolume, EShadingPath ShadingPath, bool bIsPersistentLevel);
	void RemoveLevelVolume(FRHICommandListImmediate& RHICmdList, const class FPrecomputedVolumetricLightmap* InVolume);

	FPrecomputedVolumetricLightmapData GlobalVolumetricLightmapData;
	FPrecomputedVolumetricLightmap GlobalVolumetricLightmap;
	const FPrecomputedVolumetricLightmap* PersistentLevelVolumetricLightmap = nullptr;
	TArray<const FPrecomputedVolumetricLightmap*> LevelVolumetricLightmaps;
};