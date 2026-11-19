// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PrecomputedVolumetricLightmap.h"
#include "SceneExtensions.h"

class FRHICommandListImmediate;
class FScene;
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

/** The precomputed volumetric lightmaps of a scene's levels. */
class FVolumetricLightmapSceneExtension final : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FVolumetricLightmapSceneExtension);

public:
	FVolumetricLightmapSceneExtension(FScene& InScene);

	static bool ShouldCreateExtension(FScene& InScene) { return true; }

	/** Game thread: the level volume is added / removed on the render thread. */
	void AddPrecomputedVolumetricLightmap(const FPrecomputedVolumetricLightmap* Volume, bool bIsPersistentLevel);
	void RemovePrecomputedVolumetricLightmap(const FPrecomputedVolumetricLightmap* Volume);

	/** Render thread. */
	bool HasData() const;
	const FPrecomputedVolumetricLightmap* GetLevelVolumetricLightmap() const;

	/** Whether the scene has volumetric lightmap data; tolerates a null scene. */
	static bool HasVolumetricLightmap(const FScene* InScene);

	TMap<FVector, FVolumetricLightmapInterpolation> CPUInterpolationCache;

private:
	void AddLevelVolume   (FRHICommandListImmediate& RHICmdList, const class FPrecomputedVolumetricLightmap* InVolume, EShadingPath ShadingPath, bool bIsPersistentLevel);
	void RemoveLevelVolume(FRHICommandListImmediate& RHICmdList, const class FPrecomputedVolumetricLightmap* InVolume);

	FPrecomputedVolumetricLightmapData GlobalVolumetricLightmapData;
	FPrecomputedVolumetricLightmap GlobalVolumetricLightmap;
	const FPrecomputedVolumetricLightmap* PersistentLevelVolumetricLightmap = nullptr;
	TArray<const FPrecomputedVolumetricLightmap*> LevelVolumetricLightmaps;
};