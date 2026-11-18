// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	CapsuleShadowRendering.h
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "ScenePrimitiveId.h"
#include "RenderUtils.h"
#include "RenderGraphFwd.h"
#include "SceneExtensions.h"

class AWorldSettings;
class FLightSceneInfo;
class FProjectedShadowInfo;
class FViewInfo;
struct FSceneTextures;
struct FShadowMaskTexture;

extern int32 GCapsuleShadows;
extern int32 GCapsuleDirectShadows;
extern int32 GCapsuleIndirectShadows;

/**
 * Tracks the potential capsule shadow casters registered to the scene.
 */
class FCapsuleShadowSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FCapsuleShadowSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	static bool ShouldCreateExtension(FScene& InScene) { return true; }
	virtual ISceneExtensionUpdater* CreateUpdater() override;
	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;

	/** Game thread. Called at scene creation and when world settings are edited; the render thread sees them after the enqueued update runs. */
	void UpdateSceneSettings(const AWorldSettings& WorldSettings);

	/** Self-shadowing intensity of indirect capsule shadows, in [0, 1]. */
	float GetDynamicIndirectShadowsSelfShadowingIntensity() const { return DynamicIndirectShadowsSelfShadowingIntensity; }

private:
	friend class FCapsuleShadowSceneExtensionUpdater;
	friend class FCapsuleShadowSceneExtensionRenderer;

	/** Potential capsule shadow casters registered to the scene. Only maintained while capsule indirect shadows are enabled. */
	TArray<SceneData::FPrimitiveId> DynamicIndirectCasterPrimitives;
	bool bTrackingCasters = false;

	float DynamicIndirectShadowsSelfShadowingIntensity = 1.0f;
};

/** Renders capsule shadows for the scene renderer it is attached to. */
class FCapsuleShadowSceneExtensionRenderer : public ISceneExtensionRenderer
{
	DECLARE_SCENE_EXTENSION_RENDERER(FCapsuleShadowSceneExtensionRenderer, FCapsuleShadowSceneExtension);

public:
	FCapsuleShadowSceneExtensionRenderer(FSceneRendererBase& InSceneRenderer, FCapsuleShadowSceneExtension& InExtension)
		: ISceneExtensionRenderer(InSceneRenderer), Extension(InExtension) {}

	/** Populates each view's IndirectShadowPrimitives from the scene's registered casters. */
	void CreateIndirectCapsuleShadows();

	/** Renders indirect shadows from capsules modulated onto scene color. */
	void RenderIndirectCapsuleShadows(FRDGBuilder& GraphBuilder, const FSceneTextures& SceneTextures);

	/** Renders capsule shadows for all per-object shadows using it for the given light. */
	bool RenderCapsuleDirectShadows(
		FRDGBuilder& GraphBuilder,
		const FLightSceneInfo& LightSceneInfo,
		FShadowMaskTexture& ScreenShadowMask,
		TArrayView<const FProjectedShadowInfo* const> CapsuleShadows,
		bool bProjectingForForwardShading);

	/** Renders capsule shadows for movable skylights, using the cone of visibility (bent normal) from DFAO. */
	void RenderCapsuleShadowsForMovableSkylight(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		FRDGTextureRef& BentNormalOutput);

private:
	FCapsuleShadowSceneExtension& Extension;
};

inline bool IsCapsuleShadowsEnabled(FStaticShaderPlatform ShaderPlatform)
{
	return GCapsuleShadows && (!IsMobilePlatform(ShaderPlatform) || IsMobileCapsuleShadowsEnabled(ShaderPlatform));
}

inline bool IsCapsuleDirectShadowsEnabled(FStaticShaderPlatform ShaderPlatform)
{
	return GCapsuleDirectShadows && IsCapsuleShadowsEnabled(ShaderPlatform) && (!IsMobilePlatform(ShaderPlatform) || IsMobileCapsuleDirectShadowsEnabled(ShaderPlatform));
}

inline bool SupportsCapsuleIndirectShadows(FStaticShaderPlatform ShaderPlatform)
{
	return GCapsuleIndirectShadows && IsCapsuleShadowsEnabled(ShaderPlatform) && !IsMobilePlatform(ShaderPlatform);
}
