// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "ScreenPass.h"
#include "OverridePassSequence.h"
#include "PostProcess/LensDistortion.h"

class FSceneUniformBuffer;
struct FAuthoringOverlay;
namespace Nanite
{
	struct FRasterResults;
}

struct FSelectionOutlineInputs
{
	// [Required] The scene color the overlay is composited onto.
	FScreenPassTexture SceneColor;

	// [Required] Scene depth the outlines are tested against, temporally upsampled to stabilize edges under TSR jitter if needed. See TemporalUpscaleDepthPass.
	FScreenPassTexture StableSceneDepth;

	// [Required] Used when scene textures are required by the material.
	FSceneTextureShaderParameters SceneTextures;

	// [Optional] Lens distortion applied on the scene color.
	FLensDistortionLUT LensDistortionLUT;
};

// Renders selection outlines (and the editor selection color overlay) into the authoring overlay.
void AddSelectionOutlinePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FSceneUniformBuffer &SceneUniformBuffer,
	const FSelectionOutlineInputs& Inputs,
	const Nanite::FRasterResults* NaniteRasterResults,
	FRDGTextureRef& DepthStencilTexture,
	FAuthoringOverlay& Overlay);

#endif
