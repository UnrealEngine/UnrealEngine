// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PostProcess/PostProcessVisualizeCSMDepthBuffers.h"

class FMobileSceneTextureUniformParameters;

struct FMobilePostProcessingInputs
{
	TRDGUniformBufferRef<FMobileSceneTextureUniformParameters> SceneTextures = nullptr;
	FRDGTextureRef ViewFamilyTexture = nullptr;
	FRDGTextureRef ViewFamilyDepthTexture = nullptr;
	TArray<FVisualizeCSMDepthBufferTile> CSMDepthBufferTiles;

	void Validate() const
	{
		check(ViewFamilyTexture);
		check(SceneTextures);
	}
};
