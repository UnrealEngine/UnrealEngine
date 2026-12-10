// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"

namespace UE::TextureSynthesis
{
/** The value of r.TextureSynthesis.CookShaders for Platform: from the target platform's config in a cook, the running value otherwise. */
bool ShouldCookTextureSynthesisShaders(EShaderPlatform Platform);

/**
 * Whether a global shader map of Platform with Flags holds the TS shaders. They need SM5 compute. Editor shader maps
 * always hold them. Cooked shader maps hold them only for the desktop platforms, the only ones the modules build for,
 * and only when bCookShaders is set, so that a cook run from an editor that merely loads the plugin does not add them
 * to another project's game.
 */
inline bool ShouldCompileTextureSynthesisShader(EShaderPlatform Platform, EShaderPermutationFlags Flags, bool bCookShaders)
{
	if (!IsFeatureLevelSupported(Platform, ERHIFeatureLevel::SM5))
	{
		return false;
	}
	return EnumHasAllFlags(Flags, EShaderPermutationFlags::HasEditorOnlyData) || (bCookShaders && IsPCPlatform(Platform));
}

inline bool ShouldCompileTextureSynthesisShader(const FGlobalShaderPermutationParameters& Parameters)
{
	return ShouldCompileTextureSynthesisShader(Parameters.Platform, Parameters.Flags, ShouldCookTextureSynthesisShaders(Parameters.Platform));
}
}
