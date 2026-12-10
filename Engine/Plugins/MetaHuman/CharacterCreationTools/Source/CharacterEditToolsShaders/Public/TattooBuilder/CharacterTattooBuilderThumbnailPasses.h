// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// RenderCore
#include "RenderGraphFwd.h"

#define UE_API CHARACTEREDITTOOLSSHADERS_API

/** RDG pass helper of the tattoo builder gallery thumbnails (ThumbnailCS.usf). */
namespace UE::CharacterEditTools::Shaders
{
	/** True if the thumbnail shader is compiled and usable (same conditions as IsTattooBuilderShadersAvailable). */
	UE_API bool IsTattooThumbnailShadersAvailable();

	/**
	 * Downsamples InSource (any size, sRGB or linear; single-channel sources are read as grey) into InTarget (square, letterboxed
	 * by aspect) with an area-weighted box filter. InTarget's format must support typed UAV stores (RGBA8/BGRA8, sRGB or linear).
	 */
	UE_API void AddTattooThumbnailDownsamplePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InSource, bool bInSourceSRGB, FRDGTextureRef InTarget);
}

#undef UE_API
