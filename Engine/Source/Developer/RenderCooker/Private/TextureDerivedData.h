// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringFwd.h"
#include "Compression/OodleDataCompression.h"
#include "Templates/Tuple.h"

class FArchive;
class ITargetPlatform;
class ITextureCompressorModule;
class UTexture;
struct FGuid;
struct FImage;
struct FTextureBuildSettings;
struct FTexturePlatformData;
template <typename ResultType> class TFuture;

/** Derived data caching of textures, reached from the engine through ITextureBuildHost. */
namespace UE::TextureDerivedData
{
#if WITH_EDITORONLY_DATA
	FGuid BuildLightingGuidFromHash(UTexture& Texture);
#endif

#if WITH_EDITOR
	void CachePlatformData(UTexture& Texture, bool bAsyncCache, bool bAllowAsyncBuild, bool bAllowAsyncLoading, ITextureCompressorModule* Compressor, bool bForceRebuild);
	void BeginCachePlatformData(UTexture& Texture);
	void BeginCacheForCookedPlatformData(UTexture& Texture, const ITargetPlatform* TargetPlatform);
	/**
	 * Gets the build settings that a cook of the platform caches for the texture, one entry per format, each holding one settings per layer.
	 * OutSettingsFetch is filled only when the function returns true, and is then parallel to OutSettingsFetchOrBuild.
	 */
	bool GetCookedPlatformBuildSettings(
		const UTexture& Texture,
		const ITargetPlatform* TargetPlatform,
		TArray<TArray<FTextureBuildSettings>>& OutSettingsFetch,
		TArray<TArray<FTextureBuildSettings>>& OutSettingsFetchOrBuild,
		TArray<FString>& OutLegacyCacheKeysFetchOrBuild);
	void ClearCachedCookedPlatformData(UTexture& Texture, const ITargetPlatform* TargetPlatform);
	void ClearAllCachedCookedPlatformData(UTexture& Texture);
	bool IsCachedCookedPlatformDataLoaded(UTexture& Texture, const ITargetPlatform* TargetPlatform);
	bool IsAsyncCacheComplete(const UTexture& Texture);
	bool TryCancelCachePlatformData(UTexture& Texture);
	void FinishCachePlatformData(UTexture& Texture);
	void ForceRebuildPlatformData(UTexture& Texture);
	void SerializeCookedPlatformData(UTexture& Texture, FArchive& Ar, bool bSerializeMipData);
	bool DownsizeImageUsingTextureSettings(const UTexture& Texture, const ITargetPlatform* TargetPlatform, FImage& InOutImage, int32 TargetSize, int32 LayerIndex, bool& OutMadeChanges);
	void GetTargetPlatformBuildSettings(const UTexture& Texture, const ITargetPlatform* TargetPlatform, TArray<TArray<FTextureBuildSettings>>& OutSettingPerSupportedFormatPerLayer);

	bool IsAsyncWorkComplete(const FTexturePlatformData& PlatformData);
	void FinishCache(FTexturePlatformData& PlatformData);
	bool TryInlineMipData(FTexturePlatformData& PlatformData, int32 FirstMipToLoad, FStringView DebugContext);
	bool LoadDerivedStreamingMips(FTexturePlatformData& PlatformData, int32 FirstMipToLoad, void** OutMipData, int64* OutMipSize, FStringView DebugContext, int32& NumMipsCached);
	TFuture<TTuple<uint64, uint64>> LaunchEstimateOnDiskSizeTask(FTexturePlatformData& PlatformData, FOodleDataCompression::ECompressor OodleCompressor, FOodleDataCompression::ECompressionLevel OodleCompressionLevel, uint32 CompressionBlockSize, FStringView DebugContext);
#endif
}
