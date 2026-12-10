// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringFwd.h"
#include "CoreTypes.h"
#include "Templates/FunctionFwd.h"
#include "Templates/PimplPtr.h"

#if WITH_EDITOR

class ITargetPlatform;
class UTexture;
namespace UE::DerivedData { struct FCacheKey; }

/**
 * Tools for converting texture caching from the legacy texture cache, which stores a serialized FTexturePlatformData
 * and one value per streaming mip, to texture build functions, whose output is stored as a cache record.
 */
namespace UE::TextureDerivedData
{

struct FLegacyCacheCopyState;

/** What became of one texture format when its legacy cache data was copied to its build cache record. */
enum class ETextureCacheCopyResult : uint8
{
	/** The build cache record was missing and now holds the legacy data. */
	Copied,
	/** The build cache record was already there and holds the same data as the legacy cache. */
	AlreadyPresent,
	/** The build cache record was already there and holds different data than the legacy cache. */
	PresentButDifferent,
	/** The legacy cache key was not one that the caller asked for. */
	NotRequested,
	/** The legacy cache has no data for the key, or is missing some of its mips. */
	LegacyDataMissing,
	/** Texture build functions do not handle the texture: virtual textures, layered textures, formats without a build function. */
	Unsupported,
	/** The copy was attempted and did not produce a build cache record that matches the legacy data. */
	Failed,

	Count,
};

/** What a from-scratch build of one texture format by the legacy build and by its build function showed. */
enum class ETextureBuildCompareResult : uint8
{
	/** Both built the same texture, byte for byte. */
	Identical,
	/** The two built different textures, and the build function built the same texture twice. */
	Different,
	/** The build function built different textures from the same input, so the two cannot be compared. */
	Nondeterministic,
	/** The legacy cache key was not one that the caller asked for. */
	NotRequested,
	/** Texture build functions do not handle the texture. */
	Unsupported,
	/** One of the builds failed. */
	Failed,

	Count,
};

/**
 * Splits the name of a legacy texture cache get request into the path of its texture and what the request is for.
 *
 * @return Whether the request is for the serialized platform data of the texture rather than for one of its mips.
 */
RENDERCOOKER_API bool IsLegacyCachePlatformDataRequest(FStringView RequestName, FStringView& OutTexturePath);

RENDERCOOKER_API const TCHAR* LexToString(ETextureCacheCopyResult Result);
RENDERCOOKER_API const TCHAR* LexToString(ETextureBuildCompareResult Result);

enum class ETextureCacheCopyOverwrite : uint8
{
	/** Leave a build cache record that differs from the legacy data as it is, and report it. */
	No,
	/** Replace a build cache record that differs from the legacy data. */
	Yes,
};

/**
 * Copies legacy texture cache data to the build cache records that a cook using texture build functions will ask for.
 *
 * Only one can exist at a time, and it must be created and used on the game thread. While it exists, texture builds
 * that it was not asked to copy run as usual.
 */
class FTextureLegacyCacheCopier
{
public:
	RENDERCOOKER_API FTextureLegacyCacheCopier();
	RENDERCOOKER_API ~FTextureLegacyCacheCopier();

	FTextureLegacyCacheCopier(const FTextureLegacyCacheCopier&) = delete;
	FTextureLegacyCacheCopier& operator=(const FTextureLegacyCacheCopier&) = delete;

	/** False when the build system routes builds elsewhere, in which case a copy would compress the texture instead. */
	RENDERCOOKER_API bool CanCopy() const;

	/**
	 * Reads the legacy cache data of every format that a cook of the platforms caches for the texture, and keeps the
	 * texture for CopyAddedTextures to copy.
	 *
	 * Copying a texture changes its legacy cache keys, and those of the textures that share a composite texture with
	 * it, until they are reloaded. Add every texture of a batch before copying the batch, and unload the textures of
	 * the batch before adding more.
	 *
	 * @param WasLegacyKeyRequested   Returns whether a legacy cache key should be copied. Called once for each format of each platform,
	 *                                with the key of its serialized platform data, before anything else is decided about the format.
	 */
	RENDERCOOKER_API void AddTexture(
		UTexture& Texture,
		TConstArrayView<const ITargetPlatform*> TargetPlatforms,
		TFunctionRef<bool (const UE::DerivedData::FCacheKey& LegacyKey)> WasLegacyKeyRequested);

	/**
	 * Copies the added textures and releases them.
	 *
	 * @param OnTextureCopied   Called for each added texture with the legacy cache key and the result of each format of each platform.
	 */
	RENDERCOOKER_API void CopyAddedTextures(
		ETextureCacheCopyOverwrite Overwrite,
		TFunctionRef<void (const UTexture& Texture, TConstArrayView<UE::DerivedData::FCacheKey> LegacyKeyPerFormat, TConstArrayView<ETextureCacheCopyResult> ResultPerFormat)> OnTextureCopied);

private:
	TPimplPtr<FLegacyCacheCopyState> State;
};

/**
 * Builds every format that a cook of the platforms caches for the textures with the legacy build and with its build
 * function, without reading the cache, and compares the results. Both builds store their output in the cache. Must be called on the game thread.
 *
 * Comparing a texture changes its legacy cache keys, and those of the textures that share a composite texture with
 * it, until they are reloaded. Pass every texture of a batch in one call, and unload them before comparing more.
 *
 * @param WasLegacyKeyRequested   Returns whether a legacy cache key should be compared. Called once for each format of each platform,
 *                                with the key of its serialized platform data, before anything else is decided about the format.
 * @param OnTextureCompared       Called for each texture and each platform that it builds for, with the legacy cache key and the result of each format.
 */
RENDERCOOKER_API void CompareTextureBuildConversion(
	TConstArrayView<UTexture*> Textures,
	TConstArrayView<const ITargetPlatform*> TargetPlatforms,
	TFunctionRef<bool (const UE::DerivedData::FCacheKey& LegacyKey)> WasLegacyKeyRequested,
	TFunctionRef<void (const UTexture& Texture, const ITargetPlatform& TargetPlatform, TConstArrayView<UE::DerivedData::FCacheKey> LegacyKeyPerFormat, TConstArrayView<ETextureBuildCompareResult> ResultPerFormat)> OnTextureCompared);

} // UE::TextureDerivedData

#endif // WITH_EDITOR
