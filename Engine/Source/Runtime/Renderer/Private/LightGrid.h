// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SceneExtensions.h"
#include "PrimitiveSceneProxy.h"
#include "ScenePrivateBase.h"

class FSceneRenderer;
class FVisibleLightInfo;
struct FComputeLightGridOutput;
struct FSortedLightSetSceneInfo;
class FForwardLightUniformParameters;
class FForwardDirectionalLightShadowMapParameters;

namespace WorldLightGrid
{
	bool ShouldCompileShaders(EShaderPlatform ShaderPlatform);
}

namespace LightCulling
{
	float GetMinSampleWeight();
	float GetMinSampleWeightIrradiance();
	float GetMinSampleWeightEstimate(float PreExposure);
}

class FLightGridSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FLightGridSceneExtension);

	friend class FLightGridSceneExtensionUpdater;

public:
	using ISceneExtension::ISceneExtension;

	//~ Begin ISceneExtension Interface.
	virtual ISceneExtensionUpdater* CreateUpdater() override;
	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;
	//~ End ISceneExtension Interface.

	struct FViewData
	{
		// Map from Light ID in GPU Scene to index in the View's ForwardLightData array
		// This is cached between frames so we can access previous frame mapping
		TArray<int32> LightSceneIdToForwardLightIndex;

		// Similar to LightSceneIdToForwardLightIndex but for simple lights
		TMap<FSimpleLightId, int32> SimpleLightIdToForwardLightIndex;
	};

	FViewData* GetViewData(const FViewInfo& View);

private:

	// Indexed by persistent view ID
	TSparseArray<FViewData> ViewDatas;
};

/** Builds the forward light data and light grid of the scene renderer it is attached to. */
class FLightGridSceneRenderer final : public ISceneExtensionRenderer
{
	DECLARE_SCENE_EXTENSION_RENDERER(FLightGridSceneRenderer, FLightGridSceneExtension);

public:
	explicit FLightGridSceneRenderer(FSceneRendererBase& InSceneRenderer);

	/**
	 * Prepare ForwardLightingResources for the Views (including building light grids).
	 * BuildWorldLightGridViews is indexed like Views: views whose grid also takes offscreen lights for ray tracing. Empty means none.
	 */
	FComputeLightGridOutput PrepareForwardLightData(FRDGBuilder& GraphBuilder, bool bCullLightsToGrid, const FSortedLightSetSceneInfo& SortedLightSet, const FVisibleLightInfoArray& VisibleLightInfos, const TBitArray<SceneRenderingBitArrayAllocator>& BuildWorldLightGridViews);

	/** Have the lights been injected into the light grid? */
	bool AreLightsInLightGrid() const { return bAreLightsInLightGrid; }

	/** Called by the deferred renderer once the lights are injected into the light grid (this is controlled by somewhat complex logic, the flag is used to cross-check). */
	void SetLightsInLightGrid() { bAreLightsInLightGrid = true; }

private:
	/** 
	 * Culls local lights and reflection probes to a grid in frustum space, builds one light list and grid per view in the current Views.  
	 * Needed for forward shading or translucency using the Surface lighting mode, and clustered deferred shading. 
	 */
	template <typename T>
	using FComputeLightGridArray = TArray<T, TInlineAllocator<2, SceneRenderingAllocator>>;
	FComputeLightGridOutput ComputeLightGrid(FRDGBuilder& GraphBuilder, bool bCullLightsToGrid, const FSortedLightSetSceneInfo& SortedLightSet, const FVisibleLightInfoArray& VisibleLightInfos, const TBitArray<SceneRenderingBitArrayAllocator>& BuildWorldLightGridViews, FComputeLightGridArray<FForwardLightUniformParameters*>& PerViewForwardLightUniformParameters, FComputeLightGridArray<FForwardDirectionalLightShadowMapParameters*>& PerViewForwardDirLightShadowParameters);

	bool bAreLightsInLightGrid = false;
};
