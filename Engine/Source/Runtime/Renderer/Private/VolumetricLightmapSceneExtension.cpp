// Copyright Epic Games, Inc. All Rights Reserved.

#include "VolumetricLightmapSceneExtension.h"

#include "RenderingThread.h"
#include "Rendering/StaticLightingSystemInterface.h"
#include "ScenePrivate.h"

IMPLEMENT_SCENE_EXTENSION(FVolumetricLightmapSceneExtension);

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