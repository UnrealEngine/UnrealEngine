// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "SceneExtensions.h"

namespace EMegaLightsShadowMethod
{
	enum Type : int;
}

class FVirtualShadowMapArray;
class FRHIRayTracingShader;
struct FFrontLayerTranslucencyData;
struct FSceneTextures;
class FScene;
class FSceneViewFamily;
class FSceneViewState;
class FViewInfo;
struct FGlobalShaderPermutationParameters;
struct FLumenSceneFrameTemporaries;
struct FMegaLightsFrameTemporaries;
enum EShaderPlatform : uint16;
class FRDGTexture;
using FRDGTextureRef = FRDGTexture*;

struct FScreenMessageWriter;

namespace ECastRayTracedShadow
{
	enum Type : int;
};

namespace StochasticLighting
{
	enum class EMaterialSource;
}

class FMegaLightsVolume
{
public:
	FRDGTextureRef Texture = nullptr;
	FRDGTextureRef TranslucencyAmbient[TVC_MAX] = {};
	FRDGTextureRef TranslucencyDirectional[TVC_MAX] = {};
};

enum class EStochasticLightingMode
{
	Disabled,
	EnabledRT,
	EnabledVSM
};

// Public MegaLights interface
namespace MegaLights
{
	bool IsEnabled(const FSceneViewFamily& ViewFamily);
	bool IsEnabledInProject(EShaderPlatform ShaderPlatform);

	bool IsUsingClosestHZB(const FSceneViewFamily& ViewFamily);
	bool IsUsingLightFunctions(const FSceneViewFamily& ViewFamily);
	bool IsUsingLightingChannels();

	bool IsHardwareRayTracingSupported(const FSceneViewFamily& ViewFamily);

	EStochasticLightingMode GetStochasticLightingMode(const FSceneViewFamily& ViewFamily, uint8 LightType, bool bLightAllowsMegaLights, TEnumAsByte<EMegaLightsShadowMethod::Type> ShadowMethod);
	bool UseHardwareRayTracing(const FSceneViewFamily& ViewFamily);
	bool ShouldCompileShaders(EShaderPlatform ShaderPlatform);
	bool ShouldCompileShadersForReferenceMode(EShaderPlatform ShaderPlatform, bool HasEditorOnlyData);

	bool UseHairVoxelTraces(const FViewInfo& View);
	bool UseFarField(const FSceneViewFamily& ViewFamily);

	bool UseVolume();

	bool UseTranslucencyVolume();
	bool UseTranslucencyVolumeMarkTexture(const TSharedPtr<FMegaLightsFrameTemporaries>& MegaLightsFrameTemporaries);
	bool IsTranslucencyVolumeSpatialFilterEnabled();
	bool IsTranslucencyVolumeTemporalFilterEnabled();

	bool UseFrontLayerTranslucencyDirectLighting(const FViewInfo& View);

	bool UseLightPowerDelta(const FViewInfo& View);
	EPixelFormat GetLightPowerDataFormat();

	bool IsHairStrandsEnabled(const FViewInfo& View);

	bool IsMarkingVSMPages();

	bool VolumeUseAsyncCompute(const TSharedPtr<FMegaLightsFrameTemporaries>& MegaLightsFrameTemporaries);
	bool GenerateSamplesUseAsyncCompute(const TSharedPtr<FMegaLightsFrameTemporaries>& MegaLightsFrameTemporaries);

	/** Whether front layer translucency can run on async compute. */
	bool ShouldFrontLayerTranslucencyUseAsyncCompute(const FSceneViewFamily& ViewFamily);

	bool ShouldAddVisualizePostProcessingPass(const FViewInfo& View);
	bool ShouldAddVisualizePostProcessingPass(const FViewInfo& View, int32 ViewIndex, const TSharedPtr<FMegaLightsFrameTemporaries>& MegaLightsFrameTemporaries, bool bOverview);
	bool IsUsingLightNames(const FViewInfo& View);
	bool IsVisualizeLightComplexityFrozen();
	bool ShouldAddVisualizeLightComplexityPostProcessingPass(const FViewInfo& View, int32 ViewIndex, const TSharedPtr<FMegaLightsFrameTemporaries>& MegaLightsFrameTemporaries);
	FScreenPassTexture AddVisualizeLightComplexityPostProcessingPass(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		int32 ViewIndex,
		const TSharedPtr<FMegaLightsFrameTemporaries>& MegaLightsFrameTemporaries,
		FScreenPassTexture InputSceneColor,
		FScreenPassRenderTarget OverrideOutput);
	bool IsVisualizeRaysEnabled();

	uint32 GetSampleMargin();
	uint32 GetStateFrameIndex(FSceneViewState* ViewState, EShaderPlatform InPlatform, int32 ReferenceShadingPassCountOverride);

	bool WriteWarnings(const FViewInfo& View, FScreenMessageWriter* Writer);

	BEGIN_SHADER_PARAMETER_STRUCT(FTileClassifyParameters, )
		SHADER_PARAMETER(float, MegaLightsHistoryDistanceThreshold)
		SHADER_PARAMETER(uint32, EnableTexturedRectLights)
	END_SHADER_PARAMETER_STRUCT()

	void SetupTileClassifyParameters(const FViewInfo& View, MegaLights::FTileClassifyParameters& OutParameters);

	FIntPoint GetDownsampleFactorXY(StochasticLighting::EMaterialSource MaterialSource, EShaderPlatform ShaderPlatform, const FSceneViewFamily& ViewFamily);

	void ComputeLightPowerDelta(FRDGBuilder& GraphBuilder, TArrayView<FViewInfo> Views);

	bool IsFrontLayerTranslucencyEnabled(const FScene* Scene, const FViewInfo& View);

#if RHI_RAYTRACING
	void PrepareHardwareRayTracing(const FViewInfo& View, const FScene& Scene, TArray<FRHIRayTracingShader*>& OutRayGenShaders);
	void PrepareHardwareRayTracingVisualize(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);
#endif
};

class FMegaLightsSceneExtension final : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FMegaLightsSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;
};

class FMegaLightsSceneRenderer final : public ISceneExtensionRenderer
{
	DECLARE_SCENE_EXTENSION_RENDERER(FMegaLightsSceneRenderer, FMegaLightsSceneExtension);

public:
	explicit FMegaLightsSceneRenderer(FSceneRendererBase& InSceneRenderer);

	TSharedPtr<FMegaLightsFrameTemporaries> CreateMegaLightsFrameTemporaries(FRDGBuilder& GraphBuilder, const FSceneTextures& SceneTextures);

	void DispatchAsyncMegaLightsVolumePasses(
		FRDGBuilder& GraphBuilder,
		const TSharedPtr<FMegaLightsFrameTemporaries>& MegaLightsFrameTemporaries);

	void GenerateMegaLightsSamples(
		FRDGBuilder& GraphBuilder,
		const TSharedPtr<FMegaLightsFrameTemporaries>& MegaLightsFrameTemporaries,
		FLumenSceneFrameTemporaries& FrameTemporaries,
		FRDGTextureRef LightingChannelsTexture,
		const FVirtualShadowMapArray& VirtualShadowMapArray,
		ERDGPassFlags ComputePassFlags);

	void RenderMegaLights(
		FRDGBuilder& GraphBuilder,
		const TSharedPtr<FMegaLightsFrameTemporaries>& MegaLightsFrameTemporaries,
		const FSceneTextures& SceneTextures,
		FRDGTextureRef LightingChannelsTexture,
		const FVirtualShadowMapArray& VirtualShadowMapArray);

	void RenderMegaLightsFrontLayerTranslucency(
		FRDGBuilder& GraphBuilder,
		TSharedPtr<FMegaLightsFrameTemporaries> FrameTemporaries,
		FLumenSceneFrameTemporaries& LumenFrameTemporaries,
		const FFrontLayerTranslucencyData& FrontLayerTranslucencyData,
		const FVirtualShadowMapArray& VirtualShadowMapArray,
		ERDGPassFlags ComputePassFlags);
};