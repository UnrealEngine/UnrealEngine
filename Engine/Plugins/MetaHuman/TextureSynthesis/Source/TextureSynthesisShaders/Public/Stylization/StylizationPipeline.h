// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Stylization/BaseStylizationSettings.h"
#include "Stylization/FNv1Reprojection.h"
#include "Stylization/LipColor.h"
#include "Stylization/LipCoverage.h"
#include "Stylization/StylizationTypes.h"

#define UE_API TEXTURESYNTHESISSHADERS_API

/**
 * The settings of the Stylization App's albedo pipeline after synthesis, in the order of the app's pipeline: base
 * stylization, cubic enlargement to PreparedImageSize x PreparedImageSize, lip color, FNv1 reprojection. The input is a
 * DHI albedo of exactly 512 x 512 byte values. RunTextureRequestGPU (TextureRequest.h) runs the stages.
 */
namespace UE::TextureSynthesis::Stylization
{
struct FStylizationPipelineSettings
{
	FBaseStylizationSettings Base;
	FLipColorSettings Lips;
	/** The app always composes the lips; off skips the stage, for tests of the other stages. */
	bool bApplyLips = true;
	/** The FNv2 release head uses the DHI layout, so a later pipeline can skip the reprojection. */
	bool bReproject = true;
};

/**
 * Validates the settings against the app's ranges and the coverage. With bReproject the map must be complete: a
 * positive size and one source UV and one coverage value per texel.
 */
UE_API bool ValidateStylizationSettings(const FStylizationPipelineSettings& Settings, const FLipCoverage* Coverage, const FFNv1SamplingMap* Map, FString& OutError);

/**
 * Waits for the background tasks of StartDefaultFNv1SamplingMapBuild and StartDefaultLipCoverageLoad that were started.
 * The module TextureSynthesis calls it first at shutdown, before it clears the default config asset that the tasks read
 * through; the module TextureSynthesisShaders calls it again at its shutdown, so that no task runs the module's code
 * after it unloads. Game thread.
 */
UE_API void WaitForDefaultBuilds();
}

#undef UE_API
