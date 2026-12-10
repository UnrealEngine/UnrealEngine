// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	// The value of the AWorldSettings constructor, kept by a scene created without a world.
	float DynamicIndirectShadowsSelfShadowingIntensity = 0.8f;
};

/** Renders capsule shadows for the scene renderer it is attached to. */
class FCapsuleShadowSceneExtensionRenderer : public ISceneExtensionRenderer
{
	DECLARE_SCENE_EXTENSION_RENDERER(FCapsuleShadowSceneExtensionRenderer, FCapsuleShadowSceneExtension);

public:
	FCapsuleShadowSceneExtensionRenderer(FSceneRendererBase& InSceneRenderer, FCapsuleShadowSceneExtension& InExtension);

	/** Populates the per-view indirect shadow primitives from the scene's registered casters. */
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
		int32 ViewIndex,
		FRDGTextureRef& BentNormalOutput);

	/** Primitives casting indirect capsule shadows into the view. Empty when CreateIndirectCapsuleShadows did not run (mobile). */
	TConstArrayView<SceneData::FPrimitiveId> GetIndirectShadowPrimitives(int32 ViewIndex) const { return IndirectShadowPrimitives[ViewIndex]; }

private:
	FCapsuleShadowSceneExtension& Extension;

	/** One entry per view of the scene renderer, filled by CreateIndirectCapsuleShadows. */
	TArray<TArray<SceneData::FPrimitiveId, SceneRenderingAllocator>, SceneRenderingAllocator> IndirectShadowPrimitives;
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
