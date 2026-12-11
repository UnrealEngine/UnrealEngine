// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/Texture.h"

class FAssetRegistryTagsContext;
class FFeedbackContext;
class FObjectPreSaveContext;
class FStripDataFlags;
class FTextureMipDataProvider;
class FTextureResource;
class FVirtualTexture2DResource;
class ITargetPlatformControls;
class ITextureCompressorModule;
class UTexture2D;
class UTextureLODSettings;
class UVolumeTexture;
struct FTextureFormatSettings;

/** What UTexture needs from the layers above RenderAssets. Registered with UTexture::SetHost. */
class ITextureHost
{
public:
	virtual const UTextureLODSettings* GetActiveLODSettings() = 0;
	virtual bool IsStreamingEnabled() = 0;
	virtual void ForceUpdateStreaming() = 0;
	virtual void OnLoaded(UTexture& Texture) = 0;
	virtual void OnDestroyed(UTexture& Texture) = 0;

	// The virtual texture resource still lives above RenderAssets.
	virtual FTextureResource* CreateVirtualTexture2DResource(const UTexture2D& Texture) = 0;
	virtual void GetVirtualTextureInfo(const FVirtualTexture2DResource& Resource, uint32& OutTileSize, uint32& OutNumMips) = 0;
	virtual void LockVirtualTextureTiles(FVirtualTexture2DResource& Resource, int32 NumMips) = 0;

#if WITH_EDITORONLY_DATA
	virtual void GetAssetRegistryTags(const UTexture& Texture, FAssetRegistryTagsContext Context) = 0;
#endif

#if WITH_EDITOR
	virtual bool IsAsyncCompilationAllowed(UTexture& Texture) = 0;
	virtual void AddToCompilation(UTexture& Texture) = 0;
	virtual void FinishCompilation(UTexture& Texture) = 0;
	virtual void ForceDeferredRebuildAnyThread(const TWeakObjectPtr<UTexture>& Texture) = 0;
	virtual void SaveStallStack(uint64 Cycles) = 0;
	/** The placeholder shown while Texture compiles. */
	virtual UTexture2D* GetDefaultTexture2D(const UTexture2D& Texture) = 0;
	virtual UVolumeTexture* GetDefaultVolumeTexture(const UVolumeTexture& Texture) = 0;
	virtual void MarkCompilationAsCanceled(UTexture& Texture) = 0;
	virtual TArray<UTexture*> GetTexturesAffectedByTexture(UTexture& Texture) = 0;
	virtual void NotifyCompositeTextureChanged(UTexture& Texture) = 0;
	virtual void UpdateDependentMaterials(UTexture& Texture) = 0;
	virtual void NotifyMaterials(UTexture& Texture, bool bInvalidatesShaders) = 0;
	virtual FVector2D GetWhiteChromaticityCoordinate() = 0;
	virtual bool IsAutosaving() = 0;
#endif

protected:
	~ITextureHost() = default;
};

#if WITH_EDITORONLY_DATA

/** The texture build. RenderCooker implements it and registers it with UTexture::SetBuildHost. */
class ITextureBuildHost
{
public:
	virtual void NotifyIfCompositeTextureChanged(UTexture& Texture) = 0;
	virtual void Serialize(UTexture& Texture, FArchive& Ar, const FStripDataFlags& StripFlags) = 0;
	virtual void GetAssetRegistryTags(const UTexture& Texture, FAssetRegistryTagsContext Context) = 0;
	virtual bool IsPossibleToStream(const UTexture& Texture) = 0;
	virtual bool UsesLegacyGamma(const UTexture& Texture) = 0;
	virtual TextureMipGenSettings GetMipGenSettings(const UTexture& Texture) = 0;
	virtual bool UsesNewMipFilter(const UTexture& Texture) = 0;
	virtual FIntPoint GetSourceSize(const UTexture& Texture) = 0;
	virtual FIntPoint GetSourceLogicalSize(const UTexture& Texture) = 0;

#if WITH_EDITOR
	virtual void CachePlatformData(UTexture& Texture, bool bAsyncCache, bool bAllowAsyncBuild, bool bAllowAsyncLoading, ITextureCompressorModule* Compressor, bool bForceRebuild) = 0;
	virtual void BeginCachePlatformData(UTexture& Texture) = 0;
	virtual void BeginCacheForCookedPlatformData(UTexture& Texture, const ITargetPlatform* TargetPlatform) = 0;
	virtual void ClearCachedCookedPlatformData(UTexture& Texture, const ITargetPlatform* TargetPlatform) = 0;
	virtual void ClearAllCachedCookedPlatformData(UTexture& Texture) = 0;
	virtual bool IsCachedCookedPlatformDataLoaded(UTexture& Texture, const ITargetPlatform* TargetPlatform) = 0;
	virtual bool IsAsyncCacheComplete(const UTexture& Texture) = 0;
	virtual bool TryCancelCachePlatformData(UTexture& Texture) = 0;
	virtual void FinishCachePlatformData(UTexture& Texture) = 0;
	virtual void ForceRebuildPlatformData(UTexture& Texture) = 0;
	virtual void SetDidSerializeStreamingMips(UTexture& Texture, const FString& PlatformName) = 0;
	virtual void SerializeCookedPlatformData(UTexture& Texture, FArchive& Ar, bool bSerializeMipData) = 0;
	virtual bool DownsizeImageUsingTextureSettings(const UTexture& Texture, const ITargetPlatform* TargetPlatform, FImage& InOutImage, int32 TargetSize, int32 LayerIndex, bool& OutMadeChanges) = 0;
	virtual void GetTargetPlatformBuildSettings(const UTexture& Texture, const ITargetPlatform* TargetPlatform, TArray<TArray<FTextureBuildSettings>>& OutSettingsPerFormatPerLayer) = 0;
	virtual FGuid BuildLightingGuidFromHash(UTexture& Texture) = 0;

	virtual bool IsAsyncWorkComplete(const FTexturePlatformData& PlatformData) = 0;
	virtual void FinishCache(FTexturePlatformData& PlatformData) = 0;
	virtual void DestroyAsyncTask(FTexturePlatformData& PlatformData) = 0;
	virtual bool TryInlineMipData(FTexturePlatformData& PlatformData, int32 FirstMipToLoad, FStringView DebugContext) = 0;
	virtual bool LoadDerivedStreamingMips(FTexturePlatformData& PlatformData, int32 FirstMipToLoad, void** OutMipData, int64* OutMipSize, FStringView DebugContext, int32& NumMipsCached) = 0;
	virtual TFuture<TTuple<uint64, uint64>> LaunchEstimateOnDiskSizeTask(FTexturePlatformData& PlatformData, FOodleDataCompression::ECompressor OodleCompressor, FOodleDataCompression::ECompressionLevel OodleCompressionLevel, uint32 CompressionBlockSize, FStringView DebugContext) = 0;

	virtual void SetModernSettingsForNewOrChangedTexture(UTexture& Texture) = 0;
	virtual void ExportCustomProperties(UTexture& Texture, FOutputDevice& Out, uint32 Indent) = 0;
	virtual void ImportCustomProperties(UTexture& Texture, const TCHAR* SourceText, FFeedbackContext* Warn) = 0;
	virtual void PostEditImport(UTexture& Texture) = 0;
	virtual bool CanEditChange(const UTexture& Texture, const FProperty* InProperty) = 0;
	virtual void UpdateOodleTextureSdkVersionToLatest(UTexture& Texture, bool bDoPrePostEditChangeIfChanging) = 0;
	virtual void ValidateSettingsAfterImportOrEdit(UTexture& Texture, bool* pRequiresNotifyMaterials) = 0;
	virtual void PostEditChangeProperty(UTexture& Texture, FPropertyChangedEvent& PropertyChangedEvent) = 0;
	virtual void PostInitProperties(UTexture& Texture) = 0;
	/** Called first in a 2D texture's PostLoad, before it reads its source and caches its platform data, so editor data that generates the source can bring it up to date. */
	virtual void PreparePostLoad(UTexture2D& Texture) = 0;
	virtual void PreSave(UTexture& Texture, FObjectPreSaveContext ObjectSaveContext) = 0;
	virtual bool IsPossibleToStreamWhileSaving(const UTexture& Texture, const UPackage* SavingPackage) = 0;
	virtual void GetDefaultFormatSettings(const UTexture& Texture, FTextureFormatSettings& OutSettings) = 0;
	virtual void GetLayerFormatSettings(const UTexture& Texture, int32 LayerIndex, FTextureFormatSettings& OutSettings) = 0;
	virtual void SetLayerFormatSettings(UTexture& Texture, int32 LayerIndex, const FTextureFormatSettings& InSettings) = 0;
	virtual void GetBuiltTextureSize(const UTexture& Texture, const ITargetPlatformSettings* TargetPlatformSettings, int32& SizeX, int32& SizeY, int32& SizeZ) = 0;
	virtual FName GetDefaultTextureFormatName(const UTexture& Texture, const ITargetPlatformSettings* TargetPlatformSettings, const ITargetPlatformControls* TargetPlatformControls, int32 LayerIndex, bool bSupportCompressedVolumeTexture, bool bSupportFilteredFloat32Textures) = 0;
	virtual void GetPlatformTextureFormatNamesWithPrefix(const UTexture& Texture, const ITargetPlatform* TargetPlatform, TArray<TArray<FName>>& OutFormats) = 0;
	virtual void GetDefaultTextureFormatNamePerLayer(const UTexture& Texture, TArray<FName>& OutFormatNames, const ITargetPlatformSettings* TargetPlatformSettings, const ITargetPlatformControls* TargetPlatformControls, bool bSupportCompressedVolumeTexture, bool bSupportFilteredFloat32Textures) = 0;
	virtual void GetSourceDiskAndMemorySize(const UTexture& Texture, int64& OutDiskSize, int64& OutMemorySize) = 0;
	virtual FString GetSourceIdString(const UTexture& Texture) = 0;
	virtual bool ComputeTextureSourceChannelMinMax(const UTexture& Texture, FLinearColor& OutColorMin, FLinearColor& OutColorMax) = 0;
	virtual bool RequiresVirtualTexturing(const UTexture& Texture) = 0;
	virtual ETextureEncodeSpeed GetDesiredEncodeSpeed(const UTexture& Texture) = 0;
	virtual bool IsSourceValid(const UTexture& Texture) = 0;
	virtual int32 GetMaxTextureSize(const UTexture& Texture) = 0;
	virtual bool HasHDRSource(const UTexture& Texture, int32 LayerIndex) = 0;
	virtual bool IsUDIM(const UTexture& Texture) = 0;
	virtual float GetAverageBrightness(UTexture2D& Texture, bool bIgnoreTrueBlack, bool bUseGrayscale) = 0;
	virtual bool GetSourceArtCRC(UTexture2D& Texture, uint32& OutSourceCRC) = 0;
	virtual bool HasSameSourceArt(UTexture2D& A, UTexture2D& B) = 0;
	virtual int32 GetSourceNumSlices(const UTexture& Texture) = 0;
	virtual void InitSource(UTexture& Texture, int32 SizeX, int32 SizeY, int32 NumSlices, int32 NumMips, ETextureSourceFormat Format, const uint8* Data) = 0;
	virtual void ResetSource(UTexture& Texture) = 0;
	/** Fills the source of Texture with the TileSizeX x TileSizeY tiles of TiledTexture's source, one tile per slice. Returns false if there is nothing to fill it with. */
	virtual bool InitVolumeSourceFromTiles(UTexture& Texture, UTexture& TiledTexture, int32 TileSizeX, int32 TileSizeY, int32 MaxNumSlices) = 0;
	/** A mip data provider that streams the mips of Texture from the derived data cache, or null if there is none. */
	virtual FTextureMipDataProvider* CreateDerivedDataCacheMipDataProvider(UTexture& Texture) = 0;
#endif

protected:
	~ITextureBuildHost() = default;
};

#endif
