// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	FogSeparateComposition.h: code related to rendering of fog in separate textures.
	The composition can happen at full or half resolution.
	It also contains code for FSSS (Fog Screen Space Scattering) which is a technique 
	used to blur the fog in screen space to approximate multiple scattering.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"


struct FFogSSSBlurMipChainParameters
{
	FRDGTextureRef TextureWithMipChain = nullptr;		// Textures to compute the mip chain for.

	float BlurMaxExposedLuminance = 63000.0f;
	float UpsampleBlurFactor = 0.8f;
};

void GenerateFSSSBlurMipChain(FRDGBuilder& GraphBuilder, FFogSSSBlurMipChainParameters& Parameters);


class FFogSeparateCompositionViewResources
{
public:

	int32 ResolutionDivider = 1;

	FIntRect ViewRect;

	// Texture for all volumetric effect composited together with mip chain
	FRDGTextureRef FogSeparateCompositionTexture0 = nullptr;

	// Texture for side data used for FSSS (Fog Screen Space Scattering) when enabled
	FRDGTextureRef FogSeparateCompositionTexture1 = nullptr;
};

bool ShouldRenderFogUsingSeparateComposition(
	const class FScene* Scene);

// Maybe scene requests FSSS (Fog Screen Space Scattering) to be enabled, but that will only happen when ShouldRenderFogUsingSeparateComposition is true, as FSSS is only achievable when rendering fog in separate textures.
bool SceneRequestsFSSS(const FScene* Scene);

void FogSeparateCompositionAllocateResources(
	FRDGBuilder& GraphBuilder,
	FFogSeparateCompositionViewResources& FogSeparateCompositionViewResources,
	const class FViewInfo& View,
	const class FScene* Scene);

void UpsampleFogSeparateCompositionTextureForView(
	FRDGBuilder& GraphBuilder,
	struct FSceneTextures& SceneTextures,
	FFogSeparateCompositionViewResources& FogSeparateCompositionViewResources,
	class FViewInfo& View,
	const class FScene* Scene);
