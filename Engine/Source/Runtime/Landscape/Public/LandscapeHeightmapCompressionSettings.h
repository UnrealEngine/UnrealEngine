// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace UE::Landscape
{

/**
 * Selects which compressed heightmap mips store their normals, instead of recomputing them from the heights at runtime.
 * Mirrors the landscape.HeightmapCompressionNormalMode console variable. Out-of-range values are treated as default (RecomputeMip0Only).
 */
enum class EHeightmapCompressionNormalMode : int32
{
	// recompute the normals of every compressed mip at runtime (legacy behavior, produces seams at mip >= 1, see UE-375761)
	RecomputeAllMips = 0,

	// store the normals of compressed mips >= 1, recompute mip 0 (default)
	RecomputeMip0Only = 1,

	// store the normals of every compressed mip (largest, recomputes nothing)
	StoreAllMips = 2,
};

/** Converts a raw landscape.HeightmapCompressionNormalMode value, falling back to the default mode for unrecognized values. */
inline EHeightmapCompressionNormalMode ToHeightmapCompressionNormalMode(int32 InValue)
{
	switch (InValue)
	{
	case 0:
		return EHeightmapCompressionNormalMode::RecomputeAllMips;
	case 2:
		return EHeightmapCompressionNormalMode::StoreAllMips;
	case 1:
	default:
		return EHeightmapCompressionNormalMode::RecomputeMip0Only;
	}
}

/**
 * Settings controlling how a landscape heightmap is compressed.  (Compression is only ever applied in editor builds)
 * When bUseCompression is false the other members are ignored, and heightmap compression is left entirely alone :
 * nothing is installed, and the data of an already compressed heightmap is neither refreshed nor removed.
 */
struct FHeightmapCompressionSettings
{
	/** Whether heightmaps should be compressed to a ULandscapeTextureStorageProviderFactory at all. */
	bool bUseCompression = false;

	/** Mips smaller than this in either dimension are stored uncompressed. */
	int32 MipThreshold = 32;

	/** Which compressed mips store their normals, rather than recomputing them at runtime. */
	EHeightmapCompressionNormalMode NormalMode = EHeightmapCompressionNormalMode::RecomputeMip0Only;

	/** Settings that leave heightmap compression completely alone.  Use for any code path that isn't cooking. */
	static inline constexpr FHeightmapCompressionSettings NoHeightmapCompression()
	{
		return {
			/*bUseCompression = */false,
			/*MipThreshold = */0,
			/*NormalMode = */EHeightmapCompressionNormalMode::RecomputeAllMips
		};
	}
};

}
