// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PostProcess/PostProcessVisualizeCSMDepthBuffers.h"

class FSceneTextureUniformParameters;

struct FMobilePostProcessingInputs
{
	TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures = nullptr;
	FRDGTextureRef ViewFamilyTexture = nullptr;
	FRDGTextureRef ViewFamilyDepthTexture = nullptr;
	TArray<FVisualizeCSMDepthBufferTile> CSMDepthBufferTiles;

	void Validate() const
	{
		check(ViewFamilyTexture);
		check(SceneTextures);
	}
};
