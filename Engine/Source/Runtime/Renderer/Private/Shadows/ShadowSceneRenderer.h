// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Containers/SparseArray.h"
#include "Containers/ArrayView.h"
#include "Containers/Array.h"
#include "Tasks/Task.h"

#include "ShadowScene.h"
#include "VirtualShadowMaps/VirtualShadowMapArray.h"

class FProjectedShadowInfo;
class FDeferredShadingSceneRenderer;
class FWholeSceneProjectedShadowInitializer;
class FRDGBuilder;
class FVirtualShadowMapPerLightCacheEntry;
struct FNaniteVisibilityQuery;
enum class EVirtualShadowMapProjectionInputType;

namespace UE::Renderer::Private
{
	class IShadowInvalidatingInstances;
}

/**
 * Transient scope for per-frame rendering resources for the shadow rendering.
 */
class FShadowSceneRenderer : public ISceneExtensionRenderer
{
public:
	DECLARE_SCENE_EXTENSION_RENDERER(FShadowSceneRenderer, FShadowScene);

	FShadowSceneRenderer(FDeferredShadingSceneRenderer& InDeferredShadingSceneRenderer, FShadowScene& InShadowScene);

	/**
	 * Multiply PackedView.LODScale by return value when rendering Nanite shadows.
	 */
	static float ComputeNaniteShadowsLODScaleFactor();

	/**
	 */
	virtual void PreInitViews(FRDGBuilder& GraphBuilder) override;

	/**
	 * Add a cube/spot light for processing this frame.
	 * TODO: Don't use legacy FProjectedShadowInfo or other params, instead info should flow from persistent setup & update.
	 * TODO: Return reference to FLocalLightShadowFrameSetup ?
	 */
	TSharedPtr<FVirtualShadowMapPerLightCacheEntry> AddLocalLightShadow(const FWholeSceneProjectedShadowInitializer& Initializer, FProjectedShadowInfo* ProjectedShadowInfo, FLightSceneInfo* LightSceneInfo, float MaxScreenRadius);
	/**
	 * Add a directional light for processing this frame.
	 * TODO: Don't use legacy FProjectedShadowInfo or other params, instead info should flow from persistent setup & update.
	 * TODO: Return reference to FLocalLightShadowFrameSetup ?
	 */
	void AddDirectionalLightShadow(FProjectedShadowInfo* ProjectedShadowInfo);

	/**
	 * Call after view-dependent setup has been processed (InitView etc) but before any rendering activity has been kicked off.
	 */
	void PostInitDynamicShadowsSetup();

	/**
	 * Call to kick off culling tasks for VSMs & prepare views for rendering.
	 */
	void DispatchVirtualShadowMapViewAndCullingSetup(FRDGBuilder& GraphBuilder, TConstArrayView<FProjectedShadowInfo*> VirtualShadowMapShadows);

	void PostSetupDebugRender();

	/**
	 */
	void RenderVirtualShadowMaps(FRDGBuilder& GraphBuilder, bool bNaniteEnabled, bool bUpdateNaniteStreaming);

	/* Does any one pass shadow projection and generates screen space shadow mask bits
	 * Call before beginning light loop/shadow projection, but after shadow map rendering
	 */
	void RenderVirtualShadowMapProjectionMaskBits(
		FRDGBuilder& GraphBuilder,
		FMinimalSceneTextures& SceneTextures);

	/**
	 * Renders virtual shadow map projection for a given light into the shadow mask.
	 * If one pass projection is enabled, this may be a simple composite from the shadow mask bits.
	 */
	void ApplyVirtualShadowMapProjectionForLight(
		FRDGBuilder& GraphBuilder,
		const FMinimalSceneTextures& SceneTextures,
		const FLightSceneInfo* LightSceneInfo,
		const EVirtualShadowMapProjectionInputType InputType,
		FRDGTextureRef OutputScreenShadowMaskTexture);

	// One pass projection stuff. Set up in RenderVitualShadowMapProjectionMaskBits
	FRDGTextureRef VirtualShadowMapMaskBits = nullptr;
	FRDGTextureRef VirtualShadowMapMaskBitsHairStrands = nullptr;
	FRDGBufferRef HairTransmittanceMaskBits = nullptr;

	bool UsePackedShadowMaskBits() const
	{
		return VirtualShadowMapMaskBits != nullptr;
	}
	
	UE::Tasks::FTask GetRendererSetupTask() const
	{
		return RendererSetupTask;
	}

	bool AreAnyLightsUsingMegaLightsVSM() const
	{
		return bNeedMegaLightsProjection;
	}

	bool AreAnyLocalLightsPreset() const
	{
		return LocalLights.Num() > 0;
	}

	bool HasNaniteVisibilityQuery() const
	{
		return NaniteVisibilityQuery != nullptr;
	}

	UE::Renderer::Private::IShadowInvalidatingInstances *GetInvalidatingInstancesInterface(const FSceneView *SceneView);

	FVirtualShadowMapArray& GetVirtualShadowMapArray() { return VirtualShadowMapArray; }
	const FVirtualShadowMapArray& GetVirtualShadowMapArray() const { return VirtualShadowMapArray; }

private:
	struct FViewData
	{
		float ClipToViewSizeScale = 0.0f;
		float ClipToViewSizeBias = 0.0f;
	};

	// Generally only one pass, but we collect this to handle exceptional cases
	struct FNaniteRenderPass
	{
		FSceneInstanceCullingQuery *SceneInstanceCullingQuery = nullptr;
		TArray<FProjectedShadowInfo*, SceneRenderingAllocator> Shadows;
		uint32 TotalPrimaryViews = 0;
		uint32 MaxNumMips = 0;
		Nanite::FPackedViewArray* VirtualShadowMapViews = nullptr;
	};

	UE::Tasks::FTask RendererSetupTask;

	FVirtualShadowMapProjectionShaderData GetLocalLightProjectionShaderData(
		float ResolutionLODBiasLocal,
		const FProjectedShadowInfo* ProjectedShadowInfo,
		int32 MapIndex) const;

	 void UpdateLocalLightProjectionShaderDataMatrices(
		const FProjectedShadowInfo* ProjectedShadowInfo,
		int32 MapIndex,
		FVirtualShadowMapProjectionShaderData* OutProjectionShaderData) const;

	void CreateNaniteRenderPasses(
		FRDGBuilder& GraphBuilder,
		TConstArrayView<FViewInfo> Views,
		TConstArrayView<FProjectedShadowInfo*> Shadows);

	static void CreateNaniteViewsForPass(
		FRDGBuilder& GraphBuilder,
		const FVirtualShadowMapArray& VirtualShadowMapArray,
		TConstArrayView<FViewInfo> Views,
		float ShadowsLODScaleFactor,
		FNaniteVirtualShadowMapRenderPass& InOutRenderPass);

	struct FLocalLightShadowFrameSetup
	{
		TSharedPtr<FVirtualShadowMapPerLightCacheEntry> PerLightCacheEntry;
		// link to legacy system stuff, to be removed in due time
		FProjectedShadowInfo* ProjectedShadowInfo = nullptr;
		FLightSceneInfo* LightSceneInfo = nullptr;
	};

	// TODO: maybe we want to keep these in a 1:1 sparse array wrt the light scene infos, for easy crossreference & GPU access (maybe)?
	//       tradeoff is easy to look up (given light ID) but not compact, but OTOH can keep compact lists of indices for various purposes
	TArray<FLocalLightShadowFrameSetup, SceneRenderingAllocator> LocalLights;

	struct FDirectionalLightShadowFrameSetup
	{
		FProjectedShadowInfo* ProjectedShadowInfo = nullptr;
	};
	TArray<FDirectionalLightShadowFrameSetup, SceneRenderingAllocator> DirectionalLights;

	// Links to other systems etc.
	FDeferredShadingSceneRenderer& SceneRenderer;
	FScene& Scene;
	FShadowScene& ShadowScene;
	FVirtualShadowMapArray& VirtualShadowMapArray;

	TArray<FNaniteVirtualShadowMapRenderPass, SceneRenderingAllocator> NaniteRenderPasses;

	FNaniteVisibilityQuery* NaniteVisibilityQuery = nullptr;
	TArray<FViewData, SceneRenderingAllocator> ViewDatas;

	// One pass projection stuff. Set up in RenderVitualShadowMapProjectionMaskBits
	bool bShouldUseVirtualShadowMapOnePassProjection = false;

	// Base the distant light cutoff on the minimum mip level instead of the shadow resolution calculated through the old path.
	bool bUseConservativeDistantLightThreshold = false;
	int32 DistantLightMode = 0;

	// Tracking for a given frame/render of which passes we need - clear in BeginRender
	bool bNeedVSMOnePassProjection = false;
	bool bNeedMegaLightsProjection = false;
};
