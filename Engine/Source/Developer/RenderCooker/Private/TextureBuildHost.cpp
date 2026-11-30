// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/TextureHost.h"

#if WITH_EDITORONLY_DATA

#include "Engine/Texture.h"
#include "RenderCooker/TextureBuildData.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/ObjectSaveContext.h"

#if WITH_EDITOR
#include "Engine/TexturePlatformData.h"
#include "RenderCooker/TextureBuildTask.h"
#include "RenderCooker/TextureEncodingSettings.h"
#include "TextureDerivedDataBuildUtils.h"
#endif

static struct FTextureBuildHost final : ITextureBuildHost
{
	FTextureBuildHost()
	{
		UTexture::SetBuildHost(this);
	}

	virtual void NotifyIfCompositeTextureChanged(UTexture& Texture) override
	{
		Texture.GetPartial<FTextureBuildData>().NotifyIfCompositeTextureChanged();
	}

	virtual void Serialize(UTexture& Texture, FArchive& Ar, const FStripDataFlags& StripFlags) override
	{
		Texture.SerializeBuildDataImpl(Ar, StripFlags);
	}

	virtual void GetAssetRegistryTags(const UTexture& Texture, FAssetRegistryTagsContext Context) override
	{
		Texture.GetAssetRegistryTagsImpl(Context);
	}

	virtual bool IsPossibleToStream(const UTexture& Texture) override
	{
		return Texture.IsPossibleToStreamImpl();
	}

	virtual bool UsesLegacyGamma(const UTexture& Texture) override
	{
		return Texture.GetPartial<FTextureBuildData>().bUseLegacyGamma;
	}

	virtual TextureMipGenSettings GetMipGenSettings(const UTexture& Texture) override
	{
		return Texture.GetPartial<FTextureBuildData>().MipGenSettings;
	}

	virtual bool UsesNewMipFilter(const UTexture& Texture) override
	{
		return Texture.GetPartial<FTextureBuildData>().bUseNewMipFilter;
	}

#if WITH_EDITOR
	virtual void CachePlatformData(UTexture& Texture, bool bAsyncCache, bool bAllowAsyncBuild, bool bAllowAsyncLoading, ITextureCompressorModule* Compressor, bool bForceRebuild) override
	{
		Texture.CachePlatformDataImpl(bAsyncCache, bAllowAsyncBuild, bAllowAsyncLoading, Compressor, bForceRebuild);
	}

	virtual void BeginCachePlatformData(UTexture& Texture) override
	{
		Texture.BeginCachePlatformDataImpl();
	}

	virtual void BeginCacheForCookedPlatformData(UTexture& Texture, const ITargetPlatform* TargetPlatform) override
	{
		Texture.BeginCacheForCookedPlatformDataImpl(TargetPlatform);
	}

	virtual void ClearCachedCookedPlatformData(UTexture& Texture, const ITargetPlatform* TargetPlatform) override
	{
		Texture.ClearCachedCookedPlatformDataImpl(TargetPlatform);
	}

	virtual void ClearAllCachedCookedPlatformData(UTexture& Texture) override
	{
		Texture.ClearAllCachedCookedPlatformDataImpl();
	}

	virtual bool IsCachedCookedPlatformDataLoaded(UTexture& Texture, const ITargetPlatform* TargetPlatform) override
	{
		return Texture.IsCachedCookedPlatformDataLoadedImpl(TargetPlatform);
	}

	virtual bool IsAsyncCacheComplete(const UTexture& Texture) override
	{
		return Texture.IsAsyncCacheCompleteImpl();
	}

	virtual bool TryCancelCachePlatformData(UTexture& Texture) override
	{
		return Texture.TryCancelCachePlatformDataImpl();
	}

	virtual void FinishCachePlatformData(UTexture& Texture) override
	{
		Texture.FinishCachePlatformDataImpl();
	}

	virtual void ForceRebuildPlatformData(UTexture& Texture) override
	{
		Texture.ForceRebuildPlatformDataImpl();
	}

	virtual void SetDidSerializeStreamingMips(UTexture& Texture, const FString& PlatformName) override
	{
		// FindChecked: BeginCacheForCookedPlatformData added the entry
		Texture.GetPartial<FTextureBuildData>().DidSerializeStreamingMipsForPlatform.FindChecked(PlatformName) = true;
	}

	virtual void SerializeCookedPlatformData(UTexture& Texture, FArchive& Ar, bool bSerializeMipData) override
	{
		Texture.SerializeCookedPlatformDataImpl(Ar, bSerializeMipData);
	}

	virtual bool DownsizeImageUsingTextureSettings(const UTexture& Texture, const ITargetPlatform* TargetPlatform, FImage& InOutImage, int32 TargetSize, int32 LayerIndex, bool& OutMadeChanges) override
	{
		return Texture.DownsizeImageUsingTextureSettingsImpl(TargetPlatform, InOutImage, TargetSize, LayerIndex, OutMadeChanges);
	}

	virtual void GetTargetPlatformBuildSettings(const UTexture& Texture, const ITargetPlatform* TargetPlatform, TArray<TArray<FTextureBuildSettings>>& OutSettingsPerFormatPerLayer) override
	{
		Texture.GetTargetPlatformBuildSettingsImpl(TargetPlatform, OutSettingsPerFormatPerLayer);
	}

	virtual FGuid BuildLightingGuidFromHash(UTexture& Texture) override
	{
		return Texture.BuildLightingGuidFromHashImpl();
	}

	virtual bool IsAsyncWorkComplete(const FTexturePlatformData& PlatformData) override
	{
		return PlatformData.IsAsyncWorkCompleteImpl();
	}

	virtual void FinishCache(FTexturePlatformData& PlatformData) override
	{
		PlatformData.FinishCacheImpl();
	}

	virtual void DestroyAsyncTask(FTexturePlatformData& PlatformData) override
	{
		if (!PlatformData.AsyncTask->Cancel())
		{
			PlatformData.AsyncTask->Wait();
		}
		delete PlatformData.AsyncTask;
		PlatformData.AsyncTask = nullptr;
	}

	virtual bool TryInlineMipData(FTexturePlatformData& PlatformData, int32 FirstMipToLoad, FStringView DebugContext) override
	{
		return PlatformData.TryInlineMipDataImpl(FirstMipToLoad, DebugContext);
	}

	virtual bool LoadDerivedStreamingMips(FTexturePlatformData& PlatformData, int32 FirstMipToLoad, void** OutMipData, int64* OutMipSize, FStringView DebugContext, int32& NumMipsCached) override
	{
		return PlatformData.LoadDerivedStreamingMipsImpl(FirstMipToLoad, OutMipData, OutMipSize, DebugContext, NumMipsCached);
	}

	virtual TFuture<TTuple<uint64, uint64>> LaunchEstimateOnDiskSizeTask(FTexturePlatformData& PlatformData, FOodleDataCompression::ECompressor OodleCompressor, FOodleDataCompression::ECompressionLevel OodleCompressionLevel, uint32 CompressionBlockSize, FStringView DebugContext) override
	{
		return PlatformData.LaunchEstimateOnDiskSizeTaskImpl(OodleCompressor, OodleCompressionLevel, CompressionBlockSize, DebugContext);
	}

	virtual void SetModernSettingsForNewOrChangedTexture(UTexture& Texture) override
	{
		Texture.SetModernSettingsForNewOrChangedTextureImpl();
	}

	virtual void ExportCustomProperties(UTexture& Texture, FOutputDevice& Out, uint32 Indent) override
	{
		Texture.ExportCustomPropertiesImpl(Out, Indent);
	}

	virtual void ImportCustomProperties(UTexture& Texture, const TCHAR* SourceText, FFeedbackContext* Warn) override
	{
		Texture.ImportCustomPropertiesImpl(SourceText, Warn);
	}

	virtual void PostEditImport(UTexture& Texture) override
	{
		Texture.PostEditImportImpl();
	}

	virtual bool CanEditChange(const UTexture& Texture, const FProperty* InProperty) override
	{
		return Texture.CanEditChangeImpl(InProperty);
	}

	virtual void UpdateOodleTextureSdkVersionToLatest(UTexture& Texture, bool bDoPrePostEditChangeIfChanging) override
	{
		Texture.UpdateOodleTextureSdkVersionToLatestImpl(bDoPrePostEditChangeIfChanging);
	}

	virtual void ValidateSettingsAfterImportOrEdit(UTexture& Texture, bool* pRequiresNotifyMaterials) override
	{
		Texture.ValidateSettingsAfterImportOrEditImpl(pRequiresNotifyMaterials);
	}

	virtual void PostEditChangeProperty(UTexture& Texture, FPropertyChangedEvent& PropertyChangedEvent) override
	{
		Texture.PostEditChangePropertyImpl(PropertyChangedEvent);
	}

	virtual void PostInitProperties(UTexture& Texture) override
	{
		Texture.PostInitPropertiesImpl();
	}

	virtual void PreSave(UTexture& Texture, FObjectPreSaveContext ObjectSaveContext) override
	{
		Texture.PreSaveImpl(ObjectSaveContext);
	}

	virtual bool IsPossibleToStreamWhileSaving(const UTexture& Texture, const UPackage* SavingPackage) override
	{
		return Texture.IsPossibleToStreamWhileSavingImpl(SavingPackage);
	}

	virtual void GetDefaultFormatSettings(const UTexture& Texture, FTextureFormatSettings& OutSettings) override
	{
		Texture.GetDefaultFormatSettingsImpl(OutSettings);
	}

	virtual void GetLayerFormatSettings(const UTexture& Texture, int32 LayerIndex, FTextureFormatSettings& OutSettings) override
	{
		Texture.GetLayerFormatSettingsImpl(LayerIndex, OutSettings);
	}

	virtual void SetLayerFormatSettings(UTexture& Texture, int32 LayerIndex, const FTextureFormatSettings& InSettings) override
	{
		Texture.SetLayerFormatSettingsImpl(LayerIndex, InSettings);
	}

	virtual void GetBuiltTextureSize(const UTexture& Texture, const ITargetPlatformSettings* TargetPlatformSettings, int32& SizeX, int32& SizeY, int32& SizeZ) override
	{
		Texture.GetBuiltTextureSizeImpl(TargetPlatformSettings, SizeX, SizeY, SizeZ);
	}

	virtual FName GetDefaultTextureFormatName(const UTexture& Texture, const ITargetPlatformSettings* TargetPlatformSettings, const ITargetPlatformControls* TargetPlatformControls, int32 LayerIndex, bool bSupportCompressedVolumeTexture, bool bSupportFilteredFloat32Textures) override
	{
		return Texture.GetDefaultTextureFormatNameImpl(TargetPlatformSettings, TargetPlatformControls, LayerIndex, bSupportCompressedVolumeTexture, bSupportFilteredFloat32Textures);
	}

	virtual void GetPlatformTextureFormatNamesWithPrefix(const UTexture& Texture, const ITargetPlatform* TargetPlatform, TArray<TArray<FName>>& OutFormats) override
	{
		Texture.GetPlatformTextureFormatNamesWithPrefixImpl(TargetPlatform, OutFormats);
	}

	virtual void GetDefaultTextureFormatNamePerLayer(const UTexture& Texture, TArray<FName>& OutFormatNames, const ITargetPlatformSettings* TargetPlatformSettings, const ITargetPlatformControls* TargetPlatformControls, bool bSupportCompressedVolumeTexture, bool bSupportFilteredFloat32Textures) override
	{
		const int32 NumLayers = Texture.GetPartial<FTextureBuildData>().Source.GetNumLayers();
		OutFormatNames.Reserve(NumLayers);
		for (int32 LayerIndex = 0; LayerIndex < NumLayers; ++LayerIndex)
		{
			OutFormatNames.Add(Texture.GetDefaultTextureFormatNameImpl(TargetPlatformSettings, TargetPlatformControls, LayerIndex, bSupportCompressedVolumeTexture, bSupportFilteredFloat32Textures));
		}
	}

	virtual void GetSourceDiskAndMemorySize(const UTexture& Texture, int64& OutDiskSize, int64& OutMemorySize) override
	{
		const FTextureSource& Source = Texture.GetPartial<FTextureBuildData>().Source;
		OutMemorySize = Source.CalcMipSize(0);
		OutDiskSize = Source.GetSizeOnDisk();
	}

	virtual FString GetSourceIdString(const UTexture& Texture) override
	{
		return Texture.GetPartial<FTextureBuildData>().Source.GetIdString();
	}

	virtual bool ComputeTextureSourceChannelMinMax(const UTexture& Texture, FLinearColor& OutColorMin, FLinearColor& OutColorMax) override
	{
		return Texture.ComputeTextureSourceChannelMinMaxImpl(OutColorMin, OutColorMax);
	}

	virtual bool RequiresVirtualTexturing(const UTexture& Texture) override
	{
		const FTextureSource& Source = Texture.GetPartial<FTextureBuildData>().Source;
		return Source.IsValid() && Source.GetNumLayers() > 1;
	}

	virtual ETextureEncodeSpeed GetDesiredEncodeSpeed(const UTexture& Texture) override
	{
		return Texture.GetPartial<FTextureBuildData>().CompressFinal ? ETextureEncodeSpeed::Final : FResolvedTextureEncodingSettings::Get().EncodeSpeed;
	}

	virtual bool IsSourceValid(const UTexture& Texture) override
	{
		return Texture.GetPartial<FTextureBuildData>().Source.IsValid();
	}

	virtual int32 GetMaxTextureSize(const UTexture& Texture) override
	{
		return Texture.GetPartial<FTextureBuildData>().MaxTextureSize;
	}

	virtual bool HasHDRSource(const UTexture& Texture, int32 LayerIndex) override
	{
		return FTextureSource::IsHDR(Texture.GetPartial<FTextureBuildData>().Source.GetFormat(LayerIndex));
	}
#endif
} GTextureBuildHostInstance;

#endif // WITH_EDITORONLY_DATA
