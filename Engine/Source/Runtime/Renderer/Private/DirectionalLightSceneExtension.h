// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SceneExtensions.h"
#include "Engine/EngineTypes.h"

class FLightSceneInfo;
class FViewInfo;

/** The directional lights a scene uses for simple dynamic lighting and, on mobile, for each lighting channel. */
class FDirectionalLightSceneExtension final : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FDirectionalLightSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	static bool ShouldCreateExtension(FScene& InScene) { return true; }

	/**
	 * Render thread. Registers a directional light that can be used for simple dynamic lighting.
	 * Returns whether the cached mesh draw commands of every primitive need an update.
	 */
	bool AddLight(FLightSceneInfo* LightSceneInfo);

	/**
	 * Render thread. Unregisters a light being removed from the scene.
	 * Returns whether the cached mesh draw commands of every primitive need an update.
	 */
	bool RemoveLight(FLightSceneInfo* LightSceneInfo);

	/** Render thread. The directional light to use for simple dynamic lighting, if any. */
	FLightSceneInfo* GetSimpleDirectionalLight() const { return SimpleDirectionalLight; }

	/** Render thread. For the mobile renderer, the first directional light in each lighting channel. */
	TConstArrayView<FLightSceneInfo*> GetMobileDirectionalLights() const { return MobileDirectionalLights; }

	/** Render thread. The mobile directional light of the lighting channel if the view renders it, else null. */
	FLightSceneInfo* GetMobileDirectionalLightForView(int32 ChannelIdx, const FViewInfo& View) const;

	/** Render thread. Number of mobile directional lights that use CSM for dynamic objects, for disabled shader permutation warnings. */
	int32 GetNumMobileStaticAndCSMLights() const { return NumMobileStaticAndCSMLights_RenderThread; }

private:
	FLightSceneInfo* SimpleDirectionalLight = nullptr;
	FLightSceneInfo* MobileDirectionalLights[NUM_LIGHTING_CHANNELS] = {};

	/** Tracked on mobile to show warnings for disabled shader permutations. */
	int32 NumMobileStaticAndCSMLights_RenderThread = 0;
};
