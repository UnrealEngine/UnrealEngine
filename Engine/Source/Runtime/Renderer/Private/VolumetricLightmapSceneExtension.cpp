// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VolumetricLightmapSceneExtension.h"

#include "RenderingThread.h"
#include "Rendering/StaticLightingSystemInterface.h"
#include "RHIStaticStates.h"
#include "ScenePrivate.h"
#include "TextureFallbacks.h"

IMPLEMENT_SCENE_EXTENSION(FVolumetricLightmapSceneExtension);

static void GetDefaultVolumetricLightmapSceneParameters(FVolumetricLightmapSceneParameters& OutParameters, FRDGBuilder& GraphBuilder)
{
	OutParameters = FVolumetricLightmapSceneExtension::GetSceneParameters(nullptr);
}

IMPLEMENT_SCENE_UB_STRUCT(FVolumetricLightmapSceneParameters, VolumetricLightmap, GetDefaultVolumetricLightmapSceneParameters);

ISceneExtensionRenderer* FVolumetricLightmapSceneExtension::CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags)
{
	return new FRenderer(InSceneRenderer);
}

FVolumetricLightmapSceneParameters FVolumetricLightmapSceneExtension::GetSceneParameters(const FScene* InScene)
{
	FVolumetricLightmapSceneParameters Parameters;

	FRHISamplerState* BilinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Parameters.BrickAmbientVectorSampler = BilinearClampSampler;
	Parameters.TextureSampler0 = BilinearClampSampler;
	Parameters.TextureSampler1 = BilinearClampSampler;
	Parameters.TextureSampler2 = BilinearClampSampler;
	Parameters.TextureSampler3 = BilinearClampSampler;
	Parameters.TextureSampler4 = BilinearClampSampler;
	Parameters.TextureSampler5 = BilinearClampSampler;
	Parameters.SkyBentNormalTextureSampler = BilinearClampSampler;
	Parameters.DirectionalLightShadowingTextureSampler = BilinearClampSampler;

	const FVolumetricLightmapSceneExtension* Extension = InScene ? &InScene->GetExtension<FVolumetricLightmapSceneExtension>() : nullptr;
	if (!Extension || !Extension->HasData())
	{
		FRHITexture* BlackVolume = OrBlack3DIfNull(nullptr);

		Parameters.IndirectionTexture = OrBlack3DUintIfNull(nullptr);
		Parameters.BrickAmbientVector = BlackVolume;
		Parameters.BrickSHCoefficients0 = BlackVolume;
		Parameters.BrickSHCoefficients1 = BlackVolume;
		Parameters.BrickSHCoefficients2 = BlackVolume;
		Parameters.BrickSHCoefficients3 = BlackVolume;
		Parameters.BrickSHCoefficients4 = BlackVolume;
		Parameters.BrickSHCoefficients5 = BlackVolume;
		Parameters.SkyBentNormalBrickTexture = BlackVolume;
		Parameters.DirectionalLightShadowingBrickTexture = BlackVolume;

		Parameters.WorldToUVScale = FVector3f::ZeroVector;
		Parameters.WorldToUVAdd = FVector3f::ZeroVector;
		Parameters.IndirectionTextureSize = FVector3f::ZeroVector;
		Parameters.BrickSize = 0;
		Parameters.BrickTexelSize = FVector3f::ZeroVector;
		return Parameters;
	}

	const FPrecomputedVolumetricLightmap* LevelVolumetricLightmap = Extension->GetLevelVolumetricLightmap();
	const FPrecomputedVolumetricLightmapData* VolumetricLightmapData = LevelVolumetricLightmap->Data;

	// The editor's lighting preview lightmap has its own bricks; the level lightmaps share the brick atlas.
	const bool bHasOwnBricks = LevelVolumetricLightmap != &Extension->GlobalVolumetricLightmap;
	const FVolumetricLightmapBasicBrickDataLayers& OwnBrickData = VolumetricLightmapData->BrickData;
	const FVolumetricLightmapBasicBrickDataLayers& AtlasBrickData = GVolumetricLightmapBrickAtlas.TextureSet;
	const FVolumetricLightmapBasicBrickDataLayers& BrickData = bHasOwnBricks ? OwnBrickData : AtlasBrickData;
	const FVector BrickDimensions = bHasOwnBricks ? FVector(VolumetricLightmapData->BrickDataDimensions) : FVector(GVolumetricLightmapBrickAtlas.TextureSet.BrickDataDimensions);

	Parameters.IndirectionTexture = OrBlack3DUintIfNull(VolumetricLightmapData->IndirectionTexture.Texture);
	Parameters.BrickAmbientVector = OrBlack3DIfNull(BrickData.AmbientVector.Texture);
	Parameters.BrickSHCoefficients0 = OrBlack3DIfNull(BrickData.SHCoefficients[0].Texture);
	Parameters.BrickSHCoefficients1 = OrBlack3DIfNull(BrickData.SHCoefficients[1].Texture);
	Parameters.BrickSHCoefficients2 = OrBlack3DIfNull(BrickData.SHCoefficients[2].Texture);
	Parameters.BrickSHCoefficients3 = OrBlack3DIfNull(BrickData.SHCoefficients[3].Texture);
	Parameters.BrickSHCoefficients4 = OrBlack3DIfNull(BrickData.SHCoefficients[4].Texture);
	Parameters.BrickSHCoefficients5 = OrBlack3DIfNull(BrickData.SHCoefficients[5].Texture);
	Parameters.SkyBentNormalBrickTexture = OrBlack3DIfNull(BrickData.SkyBentNormal.Texture);
	Parameters.DirectionalLightShadowingBrickTexture = OrBlack3DIfNull(BrickData.DirectionalLightShadowing.Texture);

	const FBox VolumeBounds = VolumetricLightmapData->GetBounds();
	const FVector InvVolumeSize = VolumeBounds.GetSize().Reciprocal();

	Parameters.WorldToUVScale = (FVector3f)InvVolumeSize;
	Parameters.WorldToUVAdd = FVector3f(-VolumeBounds.Min * InvVolumeSize);
	Parameters.IndirectionTextureSize = FVector3f(VolumetricLightmapData->IndirectionTextureDimensions);
	Parameters.BrickSize = VolumetricLightmapData->BrickSize;
	Parameters.BrickTexelSize = (FVector3f)BrickDimensions.Reciprocal();
	return Parameters;
}

void FVolumetricLightmapSceneExtension::FRenderer::UpdateSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniforms)
{
	SceneUniforms.Set(SceneUB::VolumetricLightmap, GetSceneParameters(&Scene));
}

void FVolumetricLightmapSceneExtension::AddLevelVolume(FRHICommandListImmediate& RHICmdList, const FPrecomputedVolumetricLightmap* InVolume, EShadingPath ShadingPath, bool bIsPersistentLevel)
{
	LevelVolumetricLightmaps.Add(InVolume);

	if (bIsPersistentLevel)
	{
		PersistentLevelVolumetricLightmap = InVolume;
	}

	InVolume->Data->AddToSceneData(RHICmdList, &GlobalVolumetricLightmapData);
	
	// Invalidate CPU lightmap lookup cache
	CPUInterpolationCache.Empty();
}

void FVolumetricLightmapSceneExtension::RemoveLevelVolume(FRHICommandListImmediate& RHICmdList, const FPrecomputedVolumetricLightmap* InVolume)
{
	LevelVolumetricLightmaps.Remove(InVolume);

	InVolume->Data->RemoveFromSceneData(RHICmdList, &GlobalVolumetricLightmapData, PersistentLevelVolumetricLightmap ? PersistentLevelVolumetricLightmap->Data->BrickDataBaseOffsetInAtlas : 0);

	if (PersistentLevelVolumetricLightmap == InVolume)
	{
		PersistentLevelVolumetricLightmap = nullptr;
	}

	// Invalidate CPU lightmap lookup cache
	CPUInterpolationCache.Empty();
}

const FPrecomputedVolumetricLightmap* FVolumetricLightmapSceneExtension::GetLevelVolumetricLightmap() const
{
#if WITH_EDITOR
	if (FStaticLightingSystemInterface::GetPrecomputedVolumetricLightmap(Scene.GetWorld()))
	{
		return FStaticLightingSystemInterface::GetPrecomputedVolumetricLightmap(Scene.GetWorld());
	}
#endif
	return &GlobalVolumetricLightmap;
}

bool FVolumetricLightmapSceneExtension::HasData() const
{
#if WITH_EDITOR
	if (FStaticLightingSystemInterface::GetPrecomputedVolumetricLightmap(Scene.GetWorld()))
	{
		return true;
	}
#endif
	if (LevelVolumetricLightmaps.Num() > 0)
	{
		if (Scene.GetFeatureLevel() >= ERHIFeatureLevel::SM5)
		{
			return GlobalVolumetricLightmapData.IndirectionTexture.Texture.IsValid();
		}
		else
		{
			return GlobalVolumetricLightmapData.IndirectionTexture.Data.Num() > 0;
		}
	}

	return false;
}

FVolumetricLightmapSceneExtension::FVolumetricLightmapSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
{
	GlobalVolumetricLightmap.Data = &GlobalVolumetricLightmapData;
}

void FVolumetricLightmapSceneExtension::AddPrecomputedVolumetricLightmap(const FPrecomputedVolumetricLightmap* Volume, bool bIsPersistentLevel)
{
	ENQUEUE_RENDER_COMMAND(AddVolumeCommand)
		([this, Volume, bIsPersistentLevel] (FRHICommandListImmediate& RHICmdList)
	{
		AddLevelVolume(RHICmdList, Volume, Scene.GetShadingPath(), bIsPersistentLevel);
	});
}

void FVolumetricLightmapSceneExtension::RemovePrecomputedVolumetricLightmap(const FPrecomputedVolumetricLightmap* Volume)
{
	ENQUEUE_RENDER_COMMAND(RemoveVolumeCommand)
		([this, Volume] (FRHICommandListImmediate& RHICmdList)
	{
		RemoveLevelVolume(RHICmdList, Volume);
	});
}

bool FVolumetricLightmapSceneExtension::HasVolumetricLightmap(const FScene* InScene)
{
	return InScene && InScene->GetExtension<FVolumetricLightmapSceneExtension>().HasData();
}

void FVolumetricLightmapSceneExtension::TrimCPUInterpolationCache()
{
	const uint32 CurrentSceneFrameNumber = Scene.GetFrameNumber();

	// Trim old CPUInterpolationCache entries occasionally
	if (CurrentSceneFrameNumber % 10 == 0)
	{
		for (TMap<FVector, FVolumetricLightmapInterpolation>::TIterator It(CPUInterpolationCache); It; ++It)
		{
			FVolumetricLightmapInterpolation& Interpolation = It.Value();

			if (Interpolation.LastUsedSceneFrameNumber < CurrentSceneFrameNumber - 100)
			{
				It.RemoveCurrent();
			}
		}
	}
}