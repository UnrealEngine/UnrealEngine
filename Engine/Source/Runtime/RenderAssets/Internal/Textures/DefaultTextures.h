// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/Casts.h"

#define UE_API RENDERASSETS_API

class FConfigFile;
class FString;
class UTexture;

namespace UE::Textures
{

/** Engine textures the renderer samples: lookup tables, noise and fallbacks, each named by an engine ini key. */
enum class EDefaultTexture : uint8
{
	BlueNoiseScalar,
	BlueNoiseVec2,
	DefaultBokeh,
	DefaultBloomKernel,
	DefaultFilmGrain,
	LightMapDensity,
	PreIntegratedSkinBRDF,
	GGXLTCAmp,
	GGXLTCMat,
	SheenLTC,
	GGXReflectionEnergy,
	GGXTransmissionEnergy,
	GGXMaxSpecEnergy,
	SheenEnergy,
	SheenLegacyEnergy,
	DiffuseEnergy,
	Glint,
	Glint2,
	HairDualScattering,
	HairDirectionalAlbedo,
	HairCoverage,
	SimpleVolume,
	SimpleVolumeEnv,
	SMAAArea,
	SMAASearch,
	Num
};

/** The [/Script/Engine.Engine] ini key naming Texture. BlueNoiseScalar has a second key for the mobile shading path. Exported only for the low-level tests. */
UE_API const TCHAR* GetDefaultTextureConfigKey(EDefaultTexture Texture, bool bMobile = false);

/**
 * The object path of Texture from [/Script/Engine.Engine], or empty when there is none. The value is read as a config
 * FSoftObjectPath is, and in the editor the path is registered for the cook. Exported only for the low-level tests.
 */
UE_API FString ResolveDefaultTexturePath(const FConfigFile& EngineConfig, EDefaultTexture Texture, bool bMobile = false);

#if WITH_EDITOR
/** Game thread. Registers every configured default texture path for the cook, including textures this process never loads. */
UE_API void RegisterDefaultTexturePathsForCook();
#endif

/**
 * Game thread. Loads Texture from the path in GEngineIni the first time it is asked for, and keeps it loaded. Returns
 * null when no path is configured or the texture is missing; that answer is kept too, so asking again every frame is cheap.
 */
UE_API UTexture* LoadDefaultTexture(EDefaultTexture Texture);

/** Any thread. Texture once LoadDefaultTexture has loaded it, otherwise null. */
UE_API UTexture* GetDefaultTexture(EDefaultTexture Texture);

template<typename TextureType>
TextureType* GetDefaultTexture(EDefaultTexture Texture)
{
	return Cast<TextureType>(GetDefaultTexture(Texture));
}

/**
 * Drops Texture so it can be collected, for CPU-only textures the renderer has copied to the GPU. It is not loaded again.
 * Called on the render thread, as the renderer's upload is.
 */
UE_API void ReleaseDefaultTexture(EDefaultTexture Texture);

}

#undef UE_API
