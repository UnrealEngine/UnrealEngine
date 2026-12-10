// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HairStrandsInterface.h"
#include "RenderGraphFwd.h"
#include "SceneExtensions.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"

class FLightSceneInfo;
class FViewInfo;
class FVirtualShadowMapUniformParameters;
struct FHairStrandsTransmittanceMaskData;
struct FMinimalSceneTextures;
struct FSortedLightSetSceneInfo;

/** Scene state used to manage hair strands. */
class FHairStrandsSceneData
{
public:
	// Ref-counted so registered instances outlive their groom components
	// while the render thread still accesses them.
	TArray<TRefCountPtr<FHairStrandsInstance>> RegisteredProxies;
	TUniquePtr<FHairTransientResources> TransientResources;
};

class FHairStrandsSceneExtension final : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FHairStrandsSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;

	void Add(FHairStrandsInstance* Proxy);
	void Remove(FHairStrandsInstance* Proxy);

	bool HasInstances() const
	{
		return HairStrandsSceneData.RegisteredProxies.Num() > 0;
	}

	const TArray<TRefCountPtr<FHairStrandsInstance>>& GetRegisteredProxies() const
	{
		return HairStrandsSceneData.RegisteredProxies;
	}

	/** Null until AllocateTransientResources has run once. */
	FHairTransientResources* GetTransientResources() const
	{
		return HairStrandsSceneData.TransientResources.Get();
	}

	/** Resets the frame's transient resources, allocating them on first use. */
	FHairTransientResources* AllocateTransientResources(FRDGBuilder& GraphBuilder, const FVector& PreViewTranslation);

	FHairStrandsSceneData HairStrandsSceneData;
};

class FHairStrandsSceneRenderer final : public ISceneExtensionRenderer
{
	DECLARE_SCENE_EXTENSION_RENDERER(FHairStrandsSceneRenderer, FHairStrandsSceneExtension);

public:
	explicit FHairStrandsSceneRenderer(FSceneRendererBase& InSceneRenderer);

	//~ Begin ISceneExtensionRenderer Interface.
	virtual void PostRender(FRDGBuilder& GraphBuilder) override;
	//~ End ISceneExtensionRenderer Interface.

	void RenderDeferredReflectionsAndSkyLighting(FRDGBuilder& GraphBuilder);

	void RenderLights(
		FRDGBuilder& GraphBuilder,
		const FMinimalSceneTextures& SceneTextures,
		const FSortedLightSetSceneInfo& SortedLightSet,
		FRDGTextureRef ScreenShadowMaskSubPixelTexture,
		FRDGTextureRef LightingChannelsTexture);

	/** Specialized version of RenderLight for hair (run lighting evaluation on at sub-pixel rate, without depth bound) */
	void RenderLight(
		FRDGBuilder& GraphBuilder,
		FViewInfo& View,
		const FMinimalSceneTextures& SceneTextures,
		const FLightSceneInfo* LightSceneInfo,
		FRDGTextureRef ScreenShadowMaskSubPixelTexture,
		FRDGTextureRef LightingChannelsTexture,
		const FHairStrandsTransmittanceMaskData& InTransmittanceMaskData,
		const bool bForwardRendering,
		const bool bCanLightUsesAtlasForUnbatchedLight,
		TRDGUniformBufferRef<FVirtualShadowMapUniformParameters> VirtualShadowMapUniformBuffer = nullptr,
		FRDGTextureRef ShadowMaskBits = nullptr,
		int32 VirtualShadowMapId = INDEX_NONE);
};
