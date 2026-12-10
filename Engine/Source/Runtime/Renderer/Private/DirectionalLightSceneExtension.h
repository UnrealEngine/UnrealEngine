// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SceneExtensions.h"
#include "SceneUniformBuffer.h"
#include "ShaderParameterMacros.h"
#include "Engine/EngineTypes.h"

class FLightSceneInfo;
class FViewInfo;

/** Scene UB block of the simple directional light (Scene.DirectionalLight.*). */
BEGIN_SHADER_PARAMETER_STRUCT(FDirectionalLightSceneParameters, RENDERER_API)
	SHADER_PARAMETER_EX(FLinearColor, Color, EShaderPrecisionModifier::Half)
	SHADER_PARAMETER_EX(FVector3f, Direction, EShaderPrecisionModifier::Half)
END_SHADER_PARAMETER_STRUCT()

DECLARE_SCENE_UB_STRUCT(FDirectionalLightSceneParameters, DirectionalLight, RENDERER_API)

/** The directional lights a scene uses for simple dynamic lighting and, on mobile, for each lighting channel. */
class FDirectionalLightSceneExtension final : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FDirectionalLightSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	static bool ShouldCreateExtension(FScene& InScene) { return true; }

	//~ Begin ISceneExtension Interface.
	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;
	//~ End ISceneExtension Interface.

	/**
	 * Render thread. Color (times the atmosphere transmittance toward the sun, divided by PI) and direction toward the light
	 * of the scene's simple directional light. Zero when there is none or the scene is null.
	 */
	static FDirectionalLightSceneParameters GetSceneParameters(const FScene* InScene);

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
	class FRenderer final : public ISceneExtensionRenderer
	{
		DECLARE_SCENE_EXTENSION_RENDERER(FRenderer, FDirectionalLightSceneExtension);

	public:
		FRenderer(FSceneRendererBase& InSceneRenderer)
			: ISceneExtensionRenderer(InSceneRenderer)
		{
		}

		//~ Begin ISceneExtensionRenderer Interface.
		virtual void UpdateSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniforms) override;
		//~ End ISceneExtensionRenderer Interface.
	};

	FLightSceneInfo* SimpleDirectionalLight = nullptr;
	FLightSceneInfo* MobileDirectionalLights[NUM_LIGHTING_CHANNELS] = {};

	/** Tracked on mobile to show warnings for disabled shader permutations. */
	int32 NumMobileStaticAndCSMLights_RenderThread = 0;
};
