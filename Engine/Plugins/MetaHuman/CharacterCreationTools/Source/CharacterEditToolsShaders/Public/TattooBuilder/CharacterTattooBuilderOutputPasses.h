// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// RenderCore
#include "RenderGraphFwd.h"

#define UE_API CHARACTEREDITTOOLSSHADERS_API

/** Assembly output passes of the tattoo builder (OutputCS.usf): colour dilation under zero coverage and 8-bit encoding. */
namespace UE::CharacterEditTools::Shaders
{
	/**
	 * Colour dilation: InNumRings rings of 3x3 mean fill of rgb into texels with a == 0 (a is unchanged), so mips and bilinear
	 * filtering don't pull black into the edges. InSource: any float-readable colour map (rgb = colour, a = coverage). Returns a
	 * new RGBA16F texture (InSource itself when InNumRings <= 0).
	 */
	UE_API FRDGTextureRef AddTattooDilateColourPasses(FRDGBuilder& GraphBuilder, FRDGTextureRef InSource, int32 InNumRings);

	/**
	 * InSource (linear rgb + a) into InOutput (R8G8B8A8 UNORM UAV, same size): rgb sRGB-encoded, a linear. bInBGRA writes
	 * (b, g, r, a), so InOutput's bytes are a TSF_BGRA8 texture source.
	 */
	UE_API void AddTattooEncodeSRGB8Pass(FRDGBuilder& GraphBuilder, FRDGTextureRef InSource, FRDGTextureRef InOutput, bool bInBGRA);

	/** True if the output shaders are compiled and usable: a real SM5 RHI with typed UAV stores for the output formats. */
	UE_API bool IsTattooOutputShadersAvailable();
}

#undef UE_API
