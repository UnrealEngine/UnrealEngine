// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ScreenPass.h"
#include "OverridePassSequence.h"
#include "SubsurfaceTiles.h"

// Returns whether subsurface scattering is globally enabled.
bool IsSubsurfaceEnabled(const FEngineShowFlags& EngineShowFlags);

// Returns whether subsurface scattering is required for the provided view.
bool IsSubsurfaceRequiredForView(const FViewInfo& View);

// Returns whether checkerboard rendering is enabled for the provided format.
bool IsSubsurfaceCheckerboardFormat(EPixelFormat SceneColorFormat, const FViewInfo& View);

bool UseSeparatedSubsurfaceDiffuse(EShaderPlatform ShaderPlatform);

// Common headers to allow separated separated subsurface diffuse
BEGIN_SHADER_PARAMETER_STRUCT(FSubsurfaceDiffuseWriteParameters, )
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWSeparatedSubsurfaceDiffuseLuminance)
	SHADER_PARAMETER(uint32, bWriteSeparatedSubsurfaceDiffuse)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FSubsurfaceDiffuseReadParameters, )
	SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float>, SeparatedSubsurfaceDiffuseLuminance)
	SHADER_PARAMETER(uint32, bUseSeparatedSubsurfaceDiffuse)
END_SHADER_PARAMETER_STRUCT()

void SetupSubsurfaceDiffuseWriteParameters(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FSubsurfaceDiffuseWriteParameters& OutParameters);

void SetupSubsurfaceDiffuseReadParameters(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FSubsurfaceDiffuseReadParameters& OutParameters);

void RenderSubsurfaceDiffuseInitPass(
	FRDGBuilder& GraphBuilder,
	TArrayView<const FViewInfo> Views,
	const FSceneTextures& SceneTextures,
	TArray<FSubsurfaceTiles>& OutPerViewTiles);

class FSceneTextureParameters;

/**
 * Writes the subsurface profile of each pixel in the view rect of the GBuffer to an R32_UINT texture, packed as Subsurface.Profile describes.
 * bRecombined: whether AddSubsurfacePass recombined the view's scattering, with the scene depth SceneTextures has now.
 */
FRDGTextureRef AddSubsurfaceProfileIDPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, FIntPoint SceneTexturesExtent, bool bRecombined);

/**
 * Draws the profiles of a Subsurface.Profile texture over the whole Output, in sRGB encoded colors labeled with their IDs.
 * ProfileIDUVRect is the part of the profile texture's view rect to draw, in UV of that rect.
 */
void AddVisualizeSubsurfaceProfileIDPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& ProfileID, const FBox2f& ProfileIDUVRect, FRDGTextureRef Output);

void AddSubsurfacePass(
	FRDGBuilder& GraphBuilder,
	FSceneTextures& SceneTextures,
	TArrayView<const FViewInfo> Views,
	const TArray<FSubsurfaceTiles>& PrebuiltTiles);