// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StochasticLighting/StochasticLighting.h"
#include "LumenDefinitions.h"
#include "CoreMinimal.h"
#include "RendererInterface.h"
#include "RenderGraphResources.h"

class FScene;
class FPrimitiveSceneProxy;

struct FFrontLayerTranslucencyData
{
	bool IsValid() const { return SceneDepth != nullptr; }
	FRDGTextureRef SceneDepth = nullptr;
	FRDGTextureRef GBufferA = nullptr;
	FRDGTextureRef GBufferB = nullptr;
	FRDGTextureRef GBufferC = nullptr;

	StochasticLighting::FFrameTemporaries StochasticLighting;
};

BEGIN_SHADER_PARAMETER_STRUCT(FFrontLayerTranslucencyGBufferParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FrontLayerTranslucencyGBufferA)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FrontLayerTranslucencyGBufferB)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FrontLayerTranslucencyGBufferC)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FrontLayerTranslucencySceneDepth)
END_SHADER_PARAMETER_STRUCT()

FFrontLayerTranslucencyGBufferParameters GetFrontLayerTranslucencyGBufferParameters(const FFrontLayerTranslucencyData& FrontLayerTranslucencyData);

class FFrontLayerTranslucency
{
public:
	FRDGTextureRef Reflection = nullptr;
	FRDGTextureRef DirectLighting = nullptr;
	FRDGTextureRef GBufferA = nullptr;
	FRDGTextureRef GBufferB = nullptr;
	FRDGTextureRef GBufferC = nullptr;
	FRDGTextureRef SceneDepth = nullptr;
	bool bReflectionEnabled = false;
	bool bDirectLightingEnabled = false;
	bool bSpecularOnly = false;
	float RelativeDepthThreshold = 0.0f;
	float SpecularScale = 0.0f;
	float Contrast = 0.0f;
};

// Used by Translucency Base Pass
BEGIN_SHADER_PARAMETER_STRUCT(FFrontLayerTranslucencyParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, Reflection)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, DirectLighting)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, GBufferA)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, GBufferB)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, GBufferC)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneDepth)
	SHADER_PARAMETER(uint32, ReflectionEnabled)
	SHADER_PARAMETER(uint32, DirectLightingEnabled)
	SHADER_PARAMETER(uint32, SpecularOnly)
	SHADER_PARAMETER(float, RelativeDepthThreshold)
	SHADER_PARAMETER(float, SpecularScale)
	SHADER_PARAMETER(float, Contrast)
END_SHADER_PARAMETER_STRUCT()

FFrontLayerTranslucencyParameters GetFrontLayerTranslucencyParameters(
	FRDGBuilder& GraphBuilder,
	const FFrontLayerTranslucency& FrontLayerTranslucency
);

extern bool CanMaterialRenderInFrontLayerTranslucencyGBufferPass(
	const FScene& Scene,
	const FSceneViewFamily& ViewFamily,
	const FPrimitiveSceneProxy& PrimitiveSceneProxy,
	const FMaterial& Material);

bool ShouldRenderFrontLayerTranslucency(const FViewInfo& View);