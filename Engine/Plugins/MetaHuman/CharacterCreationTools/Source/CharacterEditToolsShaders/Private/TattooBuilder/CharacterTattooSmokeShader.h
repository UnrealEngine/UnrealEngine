// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Math/Color.h"

// RenderCore
#include "RenderGraphFwd.h"

/** Test-only pass of the module's shader smoke test (Tests/CharacterTattooSmokeShaderTests.cpp). */
namespace UE::CharacterEditTools::Shaders
{
	/** Inputs of the tattoo smoke pass. */
	struct FTattooSmokeParameters
	{
		/** Colour written at the left edge of the target. */
		FLinearColor LeftColor = FLinearColor::Black;

		/** Colour written at the right edge of the target. */
		FLinearColor RightColor = FLinearColor::White;
	};

	/**
	 * Adds a compute pass that fills OutputTexture with a horizontal blend from LeftColor to RightColor,
	 * sampled at pixel centres: Color(x) = lerp(LeftColor, RightColor, (x + 0.5) / Width).
	 * Proves the CharacterEditToolsShaders module and its shader path.
	 * OutputTexture must be a 2D texture created with TexCreate_UAV.
	 */
	void AddTattooSmokePass(FRDGBuilder& GraphBuilder, FRDGTextureRef OutputTexture, const FTattooSmokeParameters& InParameters);

	/** True if the smoke shader is compiled and usable on the current RHI. */
	bool IsTattooSmokeShaderAvailable();
}
