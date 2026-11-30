// Copyright Epic Games, Inc. All Rights Reserved.

#include "RenderCooker/TextureBuildData.h"

#include "Algo/Unique.h"
#include "Async/ParallelFor.h"
#include "ColorManagement/ColorSpace.h"
#include "Compression/OodleDataCompression.h"
#include "CoreGlobals.h"
#include "Engine/TextureHost.h"
#include "Engine/TextureLODSettings.h"
#include "EngineCoreLogs.h"
#include "ImageCoreUtils.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Interfaces/ITextureFormat.h"
#include "Interfaces/ITextureFormatModule.h"
#include "Math/ColorList.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FeedbackContext.h"
#include "RenderUtils.h"
#include "StripDataFlags.h"
#include "TargetPlatformQueries.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "VirtualTextureEnum.h"
#include "VT/VirtualTextureBuildSettings.h"

#if WITH_EDITOR
#include "Cooker/CookDeterminismHelper.h"
#include "Math/GuardedInt.h"
#include "Serialization/CompactBinaryWriter.h"
#include "TextureDerivedDataBuildUtils.h"
#include "TextureBuildUtilities.h"
#endif

#if WITH_EDITORONLY_DATA

static bool IsEnableLegacyAlphaCoverageThresholdScaling()
{
	static bool bConfigBool = GConfig->GetBoolOrDefault(TEXT("Texture"), TEXT("EnableLegacyAlphaCoverageThresholdScaling"), false, GEditorIni);
	return bConfigBool;
}

FTextureBuildData::FTextureBuildData()
{
	LoadedMainStreamObjectVersion = FUE5MainStreamObjectVersion::LatestVersion;
	SourceColorSettings = FTextureSourceColorSettings();
	AdjustBrightness = 1.0f;
	AdjustBrightnessCurve = 1.0f;
	AdjustVibrance = 0.0f;
	AdjustSaturation = 1.0f;
	AdjustRGBCurve = 1.0f;
	AdjustHue = 0.0f;
	AdjustMinAlpha = 0.0f;
	AdjustMaxAlpha = 1.0f;
	CompressionNoAlpha = 0;
	CompressionForceAlpha = 0;
	CompressionNone = 0;
	CompressFinal = 0;
	DeferCompression = 0;
	CompressionCacheId = FGuid(0, 0, 0, 0);
	LossyCompressionAmount = TLCA_Default;
	MaxTextureSize = 0; // means no limitation
	MipGenSettings = TMGS_FromTextureGroup;
	CompositeTextureMode = CTM_NormalRoughnessToAlpha;
	// this should have defaulted to CTM_Disabled
	//	but it's hard to change now because of UPROPERTY writing deltas to default
	CompositePower = 1.0f;
	bUseLegacyGamma = false;
	bNormalizeNormals = false;
	bIsImporting = false;
	bCustomPropertiesImported = false;
	bDoScaleMipsForAlphaCoverage = false;
	AlphaCoverageThresholds = FVector4(0, 0, 0, 0);
	bUseNewMipFilter = false;
	PaddingColor = FColor::Black;
	bPadWithBorderColor = false;
	ResizeDuringBuildX = 0;
	ResizeDuringBuildY = 0;
	bChromaKeyTexture = false;
	ChromaKeyColor = FColorList::Magenta;
	ChromaKeyThreshold = 1.0f / 255.0f;
#if WITH_EDITOR
	Source.SetOwner(&GetOwner());
#endif
}

void FTextureBuildData::OutdatedKnownCompositeTextureDetected() const
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	ensureMsgf(
		KnownCompositeTexture == CompositeTexture,
		TEXT("CompositeTexture property overwritten for texture %s without a call to NotifyIfCompositeTextureChanged(). KnownCompositeTexture (%p) != CompositeTexture (%p - %s)"),
		*GetOwner().GetFullName(),
		KnownCompositeTexture,
		CompositeTexture.Get(),
		CompositeTexture ? *CompositeTexture->GetFullName() : TEXT("nullptr")
	);

	// This is a last resort, call the notification now
	FTextureBuildData* MutableThis = const_cast<FTextureBuildData*>(this);
	MutableThis->NotifyIfCompositeTextureChanged();
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void FTextureBuildData::NotifyIfCompositeTextureChanged()
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (KnownCompositeTexture != CompositeTexture)
	{
		KnownCompositeTexture = CompositeTexture;
#if WITH_EDITOR
		UTexture::GetHost()->NotifyCompositeTextureChanged(GetOwner());
#endif
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UTexture::SerializeBuildDataImpl(FArchive& Ar, const FStripDataFlags& StripFlags)
{
	FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	if (Ar.IsLoading())
	{
		Build.LoadedMainStreamObjectVersion = Ar.CustomVer(FUE5MainStreamObjectVersion::GUID);
	}

	// When new mip filter is ready to be enabled:
	// * change "bUseNewMipFilter = false;" to true in UTexture constructor above
	// * change "bool bUseNewMipFilter = false;" member to true in "UTexture" class, in "Texture.h" file
	// * change "bool bUseNewMipFilter = false;" member to true in "UTextureFactory" class, in "TextureFactory.h" file
	// * change "bUseNewMipFilter(false) to true in "FTextureBuildSettings" constructor, in "TextureCompressorModule.h" file
	// * change "ExistingbUseNewMipFilter = false" to true in UTextureFactory::FactoryCreateBinary method, in "EditorFactories.cpp" file
	// * add "TextureUseNewMipFilter" value in "FUE5MainStreamObjectVersion" enum, in "UE5MainStreamObjectVersion.h" file
	// * uncomment if statement below

	//if (Ar.IsLoading() && Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::TextureUseNewMipFilter)
	//{
	//	// Old textures should not use new mip filter for maintaining exacty the same output as before (to not increase patch size)
	//	bUseNewMipFilter = false;
	//}

	if (Ar.IsLoading() && Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::TextureDoScaleMipsForAlphaCoverage)
	{
		// bDoScaleMipsForAlphaCoverage was not transmitted in old versions
		//	and AlphaCoverageThresholds was being incorrectly set to (0,0,0,1)
		check( Build.bDoScaleMipsForAlphaCoverage == false );
	
		if ( Build.AlphaCoverageThresholds != FVector4(0,0,0,0) && Build.AlphaCoverageThresholds != FVector4(0,0,0,1) )
		{
			// AlphaCoverageThresholds is a non-default value, assume that means they wanted it on
			Build.bDoScaleMipsForAlphaCoverage = true;
		}
		else if ( Build.AlphaCoverageThresholds == FVector4(0,0,0,1) )
		{
			// if value is (0,0,0,1)
			//	that was previously incorrectly being set by default and enabling alpha coverage processing
			// we don't want that, but to optionally preserve old behavior you can set a config option
			Build.bDoScaleMipsForAlphaCoverage = IsEnableLegacyAlphaCoverageThresholdScaling();
		}
	}

	if (!StripFlags.IsEditorDataStripped())
	{
#if WITH_EDITOR
		FScopeLock BulkDataExclusiveScope(&Build.Source.BulkDataLock.Get());
#endif

		if (Ar.IsLoading() && Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::VirtualizedBulkDataHaveUniqueGuids)
		{
			if (Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::TextureSourceVirtualization)
			{
				FByteBulkData TempBulkData;
				TempBulkData.Serialize(Ar, this);

#if WITH_EDITOR
				FGuid LegacyPersistentId = Build.Source.GetId();
				Build.Source.BulkData.CreateFromBulkData(TempBulkData, LegacyPersistentId, this);
#endif
			}
			else
			{
				Build.Source.BulkData.Serialize(Ar, this, false /* bAllowRegister */);
				Build.Source.BulkData.CreateLegacyUniqueIdentifier(this);
			}

		}
		else
		{
			Build.Source.BulkData.Serialize(Ar, this);
		}
	}

	if (Ar.IsLoading())
	{
		// EnsureBlocksAreSorted here should do nothing, because it only sets them if they were not saved
		//	if they were saved, they are not changed
		// this mainly acts to create a BlockDataOffsets array for legacy non-UDIM textures that had none
#if WITH_EDITOR
		Build.Source.EnsureBlocksAreSorted();
#endif

		if (Ar.UEVer() < VER_UE4_TEXTURE_LEGACY_GAMMA)
		{
			Build.bUseLegacyGamma = true;
		}
	}

	if (Ar.IsLoading())
	{
		// bPNGCompressed is now deprecated and CompressionFormat should be used to detect PNG compression
		// update old assets that did not have CompressionFormat set
		// 
		// - In old versions, CompressionFormat did not exist (so it will load in as None), and bPNGCompressed is used
		//   as the source to set CompressionFormat
		// - In new versions, bPNGCompressed is deprecated, never written (so will load as false), and CompressionFormat
		//   is the authoritative source on whether something is a PNG or not.
		// - In between, for a while after CompressionFormat was introduced, a bug meant that textures that were flagged 
		//   as !bPNGCompressed, had their compression format set to PNG, but did not actually contain compressed data. Fix these up.
		//   this bug only existed up to version TextureSourceVirtualization, but it could be carried forward to later asset versions
		//   until this fixup was added
		//
		// Now, the separate bPNGCompressed is gone (to avoid further desyncs like this) and we make sure
		// that CompressionFormat always matches the contents.	

		if (Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) < FUE5MainStreamObjectVersion::VolumetricCloudReflectionSampleCountDefaultUpdate
			&& !Build.Source.bPNGCompressed_DEPRECATED
			&& Build.Source.CompressionFormat == TSCF_PNG)
		{
			UE_LOGF(LogTexture, Display, "Texture \"%ls\" has CompressionFormat=PNG but not bPNGCompressed, assuming texture is actually uncompressed.", *GetPathName());
			Build.Source.CompressionFormat = TSCF_None;
		}

		if ( Build.Source.bPNGCompressed_DEPRECATED )
		{
			if ( Build.Source.CompressionFormat == TSCF_None )
			{
				// loaded with deprecated "bPNGCompressed" (but not the newer CompressionFormat)
				// change to CompressionFormat PNG
				// this is expected on assets older than the CompressionFormat field
				Build.Source.CompressionFormat = TSCF_PNG;
			}
#if WITH_EDITOR
			else if ( Build.Source.CompressionFormat != TSCF_PNG )
			{
				UE_LOGF(LogTexture, Warning, "Texture \"%ls\" has CompressionFormat=%d=%ls with bPNGCompressed, ignoring bPNGCompressed.", 
					*GetPathName(), (int)Build.Source.CompressionFormat, *Build.Source.GetSourceCompressionAsString() );
			}
#endif
		}
		
		// bPNGCompressed_DEPRECATED is not kept in sync with CompressionFormat any more, do not check it after this point
		Build.Source.bPNGCompressed_DEPRECATED = false;

#if WITH_EDITOR
		if ( Build.Source.GetFormat() == TSF_RGBA8_DEPRECATED
			|| Build.Source.GetFormat() == TSF_RGBE8_DEPRECATED )
		{
			// ensure that later code doesn't ever see the _DEPRECATED formats

			// needs RB swap
			// force BulkData to become resident
			// do the swap on the bits
			// change format to swapped version
			// these formats are incredibly rare and old
			// just warn and change the enum but don't swap the bits
			// will appear RB swapped until reimported
			UE_LOGF(LogTexture, Warning, "TextureSource is a deprecated RB swapped format, needs reimport!: %ls", *GetPathName());
		
			for(int i=0;i<Build.Source.LayerFormat.Num();i++)
			{
				if ( Build.Source.LayerFormat[i] == TSF_RGBA8_DEPRECATED )
				{
					Build.Source.LayerFormat[i] = TSF_BGRA8;
				}
				else if ( Build.Source.LayerFormat[i] == TSF_RGBE8_DEPRECATED )
				{
					Build.Source.LayerFormat[i] = TSF_BGRE8;
				}
			}
		}
#endif

		// CTM_MAX is mis-named, it's actually one higher than the maximum valid value
		if ( (uint32)Build.CompositeTextureMode >= (uint32)CTM_MAX )
		{
			UE_LOGF(LogTexture, Warning, "CompositeTextureMode was invalid in uasset, disabled.  Fix content and re-save : %ls", *GetPathName());
			
			Build.CompositeTextureMode = CTM_Disabled;
		}
	}

#if WITH_EDITOR
	Build.NotifyIfCompositeTextureChanged();
#endif
}

void UTexture::GetAssetRegistryTagsImpl(FAssetRegistryTagsContext Context) const
{
	const FTextureBuildData& Build = GetPartial<FTextureBuildData>();
#if WITH_EDITOR
	Context.AddTag(FAssetRegistryTag("SourceCompression", Build.Source.GetSourceCompressionAsString(), FAssetRegistryTag::TT_Alphabetical));

	Context.AddTag(FAssetRegistryTag("SourceFormat", 
		StaticEnum<ETextureSourceFormat>()->GetDisplayNameTextByValue(Build.Source.GetFormat()).ToString(),
		FAssetRegistryTag::TT_Alphabetical));
	
	Context.AddTag(FAssetRegistryTag("IsSourceValid", Build.Source.IsValid() ? TEXT("True") : TEXT("False"), FAssetRegistryTag::TT_Alphabetical));
#endif

	const FString PowerOfTwoModeStr = StaticEnum<ETexturePowerOfTwoSetting::Type>()->GetNameStringByValue(static_cast<int64>(Build.PowerOfTwoMode));
	Context.AddTag(FAssetRegistryTag("PowerOfTwoMode", *PowerOfTwoModeStr, FAssetRegistryTag::TT_Alphabetical));
	const FString MipGenSettingsStr = StaticEnum<TextureMipGenSettings>()->GetNameStringByValue(static_cast<int64>(Build.MipGenSettings));
	Context.AddTag(FAssetRegistryTag("MipGenSettings", *MipGenSettingsStr, FAssetRegistryTag::TT_Alphabetical));
	Context.AddTag(FAssetRegistryTag("MaxTextureSize", FString::FromInt(Build.MaxTextureSize), FAssetRegistryTag::TT_Numerical));
}

bool UTexture::IsPossibleToStreamImpl() const
{
	const FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	if (!GetOutermost()->HasAnyPackageFlags(PKG_FilterEditorOnly))
	{
		// MipGenSettings is WITH_EDITORONLY_DATA, if we touch it here without checking we always get default values rather than
		// what users specified
		if ( Build.MipGenSettings == TMGS_NoMipmaps ) 
		{
			return false;
		}
	}
#if WITH_EDITOR
	// VirtualTextureStreaming can be true here and we will still stream if VT is disabled
	
	if ( Build.Source.IsValid() )
	{
		// turn off streaming for non-pow2 sources :

		// note: this replicates the legacy logic, but it is not actually correct
		//	for example it does not account for options like ResizeToSpecific
		// more correct would be to use GetBuiltTextureSize here.

		// AreAllBlocksPowerOfTwo only checks XY :
		bool bIsPowerOfTwo = Build.Source.AreAllBlocksPowerOfTwo();
		if ( ! FMath::IsPowerOfTwo(Build.Source.GetVolumeSizeZ()) )
		{
			bIsPowerOfTwo = false;
		}
		if ( Build.PowerOfTwoMode != ETexturePowerOfTwoSetting::None )
		{
			bIsPowerOfTwo = true;
			// @@ not correct for ETexturePowerOfTwoSetting::ResizeToSpecificResolution
		}
		if ( Build.Source.IsLongLatCubemap() )
		{
			// longlat cube always generates pow2 output
			bIsPowerOfTwo = true;
		}
		if ( ! bIsPowerOfTwo )
		{
			return false;
		}
	}
#endif

	return true;
}

#if WITH_EDITOR

static TArray<UTexture*> GetTexturesAffectedByTexture(UTexture& Texture)
{
	return UTexture::GetHost()->GetTexturesAffectedByTexture(Texture);
}

static FName CachedGetLatestOodleSdkVersion()
{
	static struct DoOnceGetLatestSdkVersion
	{
		FName Value;

		DoOnceGetLatestSdkVersion() : Value( GetLatestOodleTextureSdkVersion() )
		{
		}
	} Once;

	return Once.Value;
}

static FName ConditionalGetPrefixedFormat(FName TextureFormatName, const ITargetPlatformSettings* TargetPlatformSettings, bool bOodleTextureSdkVersionIsNone)
{
#if WITH_EDITOR

	// "TextureCompressionFormat" specifies the Oodle Texture plugin to use for textures with OodleTextureSdkVersion == None
	//		versioned textures always use TFO
	//		TextureCompressionFormat can specify a pre-TFO plugin if desired
	// 
	// if you want Oodle Texture encoding,
	// TextureCompressionFormat is required, TextureCompressionFormatWithVersion is optional

	FString TextureCompressionFormat;
	bool bHasFormat = TargetPlatformSettings->GetConfigSystem()->GetString(TEXT("AlternateTextureCompression"), TEXT("TextureCompressionFormat"), TextureCompressionFormat, GEngineIni);
	bHasFormat = bHasFormat && ! TextureCompressionFormat.IsEmpty();
	
	if ( bHasFormat )
	{
		if ( ! bOodleTextureSdkVersionIsNone )
		{
			//	new (optional) pref : TextureCompressionFormatWithVersion
			FString TextureCompressionFormatWithVersion;
			bool bHasFormatWithVersion = TargetPlatformSettings->GetConfigSystem()->GetString(TEXT("AlternateTextureCompression"), TEXT("TextureCompressionFormatWithVersion"), TextureCompressionFormatWithVersion, GEngineIni);
			bHasFormatWithVersion = bHasFormatWithVersion && ! TextureCompressionFormatWithVersion.IsEmpty();
			if ( bHasFormatWithVersion )
			{
				TextureCompressionFormat = TextureCompressionFormatWithVersion;
			}
			else
			{
				// if TextureCompressionFormatWithVersion is not set,
				// TextureCompressionFormatWithVersion is automatically set to "TextureFormatOodle"
				// new textures with version field will use TFO (if "TextureCompressionFormat" field exists)

				TextureCompressionFormat = TEXT("TextureFormatOodle");

				UE_CALL_ONCE( [&](){
					UE_LOGF(LogTexture, Verbose, "AlternateTextureCompression/TextureCompressionFormatWithVersion not specified, using %ls.", *TextureCompressionFormat);
				} );
			}
		}

		ITextureFormatModule * TextureFormatModule = FModuleManager::LoadModulePtr<ITextureFormatModule>(*TextureCompressionFormat);

		if ( TextureFormatModule )
		{
			ITextureFormat* TextureFormat = TextureFormatModule->GetTextureFormat();
					
			if ( TextureFormat )
			{
				FString FormatPrefix = TextureFormat->GetAlternateTextureFormatPrefix();
				check( ! FormatPrefix.IsEmpty() );
			
				FName NewFormatName(FormatPrefix + TextureFormatName.ToString());

				// check that prefixed name is one we support
				// only apply prefix if it is in list
				TArray<FName> SupportedFormats;
				TextureFormat->GetSupportedFormats(SupportedFormats);

				if (SupportedFormats.Contains(NewFormatName))
				{
					return NewFormatName;
				}
			}
			else
			{
				UE_CALL_ONCE( [&](){
						UE_LOGF(LogTexture, Warning, "AlternateTextureCompression specified, Module found, but no TextureFormat : %ls.", *TextureCompressionFormat);
				} );
			}
		}
		else
		{
			UE_CALL_ONCE( [&](){
				UE_LOGF(LogTexture, Warning, "AlternateTextureCompression specified but Module not found: %ls.", *TextureCompressionFormat);
			} );
		}
	}
#endif

	return TextureFormatName;
}
static FName ConditionalGetPrefixedFormat(FName TextureFormatName, const ITargetPlatform* TargetPlatform, bool bOodleTextureSdkVersionIsNone)
{
	return ConditionalGetPrefixedFormat(TextureFormatName, TargetPlatform->GetTargetPlatformSettings(), bOodleTextureSdkVersionIsNone);
}

void UTexture::SetModernSettingsForNewOrChangedTextureImpl()
{
	FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	UpdateOodleTextureSdkVersionToLatest();

	// here we can change values that must have different defaults for backwards compatibility
	// we set them to the new desired value here, the Texture constructor sets the legacy value
	
	if ( Build.GetCompositeTexture() == nullptr )
	{
		Build.CompositeTextureMode = CTM_Disabled;
	}

	// set AlphaCoverageThresholds to a better default than zero :
	if ( Build.bDoScaleMipsForAlphaCoverage == false && Build.AlphaCoverageThresholds == FVector4(0,0,0,0) )
	{
		Build.AlphaCoverageThresholds = FVector4(0, 0, 0, 0.75f);
	}

	// bNormalizeNormals is ignored if we're not a normal map
	Build.bNormalizeNormals = true;
	
	Build.bUseNewMipFilter = true;
}

void UTexture::ExportCustomPropertiesImpl(FOutputDevice& Out, uint32 Indent)
{
	FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	// Texture source data export : first, make sure it is ready for export :
	FinishCachePlatformData();

	Build.Source.ExportCustomProperties(Out, Indent);

	Out.Logf(TEXT("\r\n"));
}

void UTexture::ImportCustomPropertiesImpl(const TCHAR* SourceText, FFeedbackContext* Warn)
{
	FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	Build.Source.ImportCustomProperties(SourceText, Warn);

	BeginCachePlatformData();

	Build.bCustomPropertiesImported = true;
}

void UTexture::PostEditImportImpl()
{
	FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	Build.bIsImporting = true;

	if (Build.bCustomPropertiesImported)
	{
		FinishCachePlatformData();
	}
}

bool UTexture::CanEditChangeImpl(const FProperty* InProperty) const
{
	const FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	const FName PropertyName = InProperty->GetFName();

	// Only enable chromatic adapation method when the white points differ.
	if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(FTextureSourceColorSettings, ChromaticAdaptationMethod))
	{
		if (Build.SourceColorSettings.ColorSpace == ETextureColorSpace::TCS_None)
		{
			return false;
		}

		return !GetHost()->GetWhiteChromaticityCoordinate().Equals(Build.SourceColorSettings.WhiteChromaticityCoordinate);
	}
	return true;
}

void UTexture::UpdateOodleTextureSdkVersionToLatestImpl(bool bDoPrePostEditChangeIfChanging)
{
	FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	FName LatestVersion = CachedGetLatestOodleSdkVersion();
	if ( Build.OodleTextureSdkVersion == LatestVersion )
	{
		return;
	}

	if ( bDoPrePostEditChangeIfChanging )
	{
		PreEditChange(nullptr);
	}

	// OodleTextureSdkVersion = get latest sdk version
	//	this needs to get the actual version number so it will be IO'd frozen (not just "latest")
	Build.OodleTextureSdkVersion = LatestVersion;
	
	if ( bDoPrePostEditChangeIfChanging )
	{
		PostEditChange();
	}
}

void UTexture::ValidateSettingsAfterImportOrEditImpl(bool* pRequiresNotifyMaterials)
{
	FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	bool bRequiresNotifyMaterialsDummy = false;
	bool & bRequiresNotifyMaterials = pRequiresNotifyMaterials ? *pRequiresNotifyMaterials : bRequiresNotifyMaterialsDummy;

	// calling ValidateSettingsAfterImportOrEdit if all settings are already valid should be a nop
	// if you call ValidateSettingsAfterImportOrEdit twice, the second should do nothing

	// this will be called by PostEditChange() with no arg
		
#if WITH_EDITORONLY_DATA

	// GetMaximumDimension is virtual, for the current texture type, on the current (host) RHI
	//	not really right to ever be using it, queries should be about the target platform
	// GetMaximumDimensionOfNonVT is just a constant 16384
	// beware GetMaximumDimension() can be over 16384 but we don't support that; it should always be clamepd
	const int32 RHIMaximumDimension = FMath::Min<int32>(GetMaximumDimension(),GetMaximumDimensionOfNonVT());
	check( RHIMaximumDimension > 0 );

	if (Build.Source.IsValid()) // we can have an empty source if the last source in a texture2d array is removed via the editor.
	{
		if ( Build.MipGenSettings == TMGS_LeaveExistingMips && Build.PowerOfTwoMode != ETexturePowerOfTwoSetting::None )
		{
			// power of 2 padding or stretching is not allowed with LeaveExistingMips
			UE_LOGF(LogTexture, Display, "Texture padding or resizing cannot be used with LeaveExistingMips, disabled. (%ls)", *GetName());

			Build.PowerOfTwoMode = ETexturePowerOfTwoSetting::None;
		}

		// PadToPow2 for CubeMaps will almost never do something useful, but go ahead and allow it
		// PowerOfTwo actions on LongLat CubeMaps act on the source *before* converting to a cube
		//	 which is pretty pointless (output cube will always be pow2 anyway)
		//	 but again, allow it if it's requested
		
		if ( Build.PowerOfTwoMode == ETexturePowerOfTwoSetting::ResizeToSpecificResolution && GetTextureClass() != ETextureClass::TwoD )
		{
			// currently resizing is only supported for 2D textures, but can be implemented for other types of textures in the future
			UE_LOGF(LogTexture, Display, "Currently resizing is only supported for Texture2D, forcing PowerOfTwoMode to None. (%ls)", *GetName());

			Build.PowerOfTwoMode = ETexturePowerOfTwoSetting::None;
		}

		Build.ResizeDuringBuildX = FMath::Max(0, FMath::Min(RHIMaximumDimension, Build.ResizeDuringBuildX));
		Build.ResizeDuringBuildY = FMath::Max(0, FMath::Min(RHIMaximumDimension, Build.ResizeDuringBuildY));

		// IsPowerOfTwo only checks XY
		bool bIsPowerOfTwo = Build.Source.AreAllBlocksPowerOfTwo();
		if ( ! FMath::IsPowerOfTwo(Build.Source.GetVolumeSizeZ()) )
		{
			bIsPowerOfTwo = false;
		}
		if ( Build.PowerOfTwoMode != ETexturePowerOfTwoSetting::None )
		{
			bIsPowerOfTwo = true;
		}
		if ( Build.Source.IsLongLatCubemap() )
		{
			// longlat cube always generates pow2 output
			bIsPowerOfTwo = true;
		}
		// ?? bug ?? bIsPowerOfTwo does not consider ResizeDuringBuildX

		// note: NeverStream used to be turned on here if !bIsPowerOfTwo
		//	now we leave it off to reflect artist intent, and rely on it being set at runtime by IsPossibleToStream
		
		const int32 LargerSourceDimension = FMath::Max( Build.Source.GetSizeX() , Build.Source.GetSizeY() );
		bool bLargeTextureMustBeVT = LargerSourceDimension > GetMaximumDimensionOfNonVT();

		// note : checking the VirtualTextureStreaming without checking the TargetPlatform is potentially buggy
		//	if the VT-enabled-ness of the platforms is not all the same as the Editor host platform

		if ( VirtualTextureStreaming && ! IsVirtualTexturingEnabled() )
		{
			// VT was turned on for this texture, but off for the project
			//	fix it now, turn off on the texture:
			UE_LOGF(LogTexture, Display, "Texture %ls was VT, but VT is off on the project, turning off on texture.", *GetName());
			VirtualTextureStreaming = false;
			bRequiresNotifyMaterials = true;
		}

		if ( bLargeTextureMustBeVT && ! VirtualTextureStreaming && ( Build.MaxTextureSize == 0 || Build.MaxTextureSize > RHIMaximumDimension ) )
		{
			if ( IsVirtualTexturingEnabled() )
			{
				if ( GetTextureClass() == ETextureClass::TwoD )
				{
					UE_LOGF(LogTexture, Display, "Large Texture %ls Dimension=%d changed to VT; to disable VT set MaxTextureSize first", *GetName(), LargerSourceDimension);
					VirtualTextureStreaming = true;
					bRequiresNotifyMaterials = true;
				}
				else
				{
					UE_LOGF(LogTexture, Warning, "Large Texture %ls Dimension=%d needs to be VT but is not 2d, changing MaxTextureSize", *GetName(), LargerSourceDimension);
				
					Build.MaxTextureSize = RHIMaximumDimension;
				}
			}
			else
			{
				UE_LOGF(LogTexture, Warning, "Large Texture %ls Dimension=%d must be VT but VirtualTextures are disabled, changing MaxTextureSize", *GetName(), LargerSourceDimension);

				Build.MaxTextureSize = RHIMaximumDimension;
			}
		}
	
		if (VirtualTextureStreaming)
		{
			// note: does not check CVAR VT enabled! may not actually be VT

			if (!bIsPowerOfTwo)
			{
				if ( bLargeTextureMustBeVT || Build.Source.GetNumBlocks() > 1 )
				{
					UE_LOGF(LogTexture, Warning, "Large VT \"%ls\", must be padded to power-of-2 for VT support (%" INT64_FMT "x%" INT64_FMT ")", *GetName(), Build.Source.GetSizeX(),Build.Source.GetSizeY());
					// VT nonpow2 will fail to build
					// force it into a state that will succeed? or just let it fail?
					// you can either pad to pow2 or set MaxTextureSize and turn off VT
					Build.PowerOfTwoMode = ETexturePowerOfTwoSetting::PadToPowerOfTwo;
				}
				else
				{
					UE_LOGF(LogTexture, Warning, "VirtualTextureStreaming not supported for \"%ls\", texture size is not a power-of-2", *GetName());
					VirtualTextureStreaming = false;
					bRequiresNotifyMaterials = true;
				}
			}

			if (LODGroup == TEXTUREGROUP_ColorLookupTable)
			{
				UE_LOGF(LogTexture, Warning, "VirtualTextureStreaming is not compatible with ColorLookupTable LODGroup as virtual textures require mips (%ls)", *GetName());
				VirtualTextureStreaming = false;
				bRequiresNotifyMaterials = true;
			}

			// VTs require mips as VT memory management assumes 1:1 texel/pixel mapping, which requires mips to enforce.
			if (Build.MipGenSettings == TMGS_NoMipmaps)
			{
				UE_LOGF(LogTexture, Display, "Virtual textures require mips and MipGenSettings is NoMipmaps: Forcing to SimpleAverage (%ls)", *GetName());
				Build.MipGenSettings = TMGS_SimpleAverage;
			}
		}

		// Make sure settings are correct for LUT textures.
		if (LODGroup == TEXTUREGROUP_ColorLookupTable)
		{
			if ( Build.MipGenSettings != TMGS_NoMipmaps || SRGB != false )
			{
				Build.MipGenSettings = TMGS_NoMipmaps;
				SRGB = false;
				bRequiresNotifyMaterials = true;
			}
		}
	} // end if valid source
#endif // #if WITH_EDITORONLY_DATA

	// check TC_ CompressionSettings that should have SRGB off
	const bool bPreventSRGB = CompressionSettings == TC_Alpha || CompressionSettings == TC_Normalmap || CompressionSettings == TC_Masks || 
		UE::TextureDefines::IsHDR(CompressionSettings);
	if (bPreventSRGB && SRGB == true)
	{
		SRGB = false;
		bRequiresNotifyMaterials = true;
	}

#if WITH_EDITORONLY_DATA
	if ( ! SRGB )
	{
		// bUseLegacyGamma will be ignored if SRGB is off
		// go ahead and switch it off
		Build.bUseLegacyGamma = false;
	}

	if (Build.MaxTextureSize <= 0)
	{
		Build.MaxTextureSize = 0;
	}
	else
	{
		Build.MaxTextureSize = FMath::Min<int32>(FMath::RoundUpToPowerOfTwo(Build.MaxTextureSize), RHIMaximumDimension);
	}
#endif
	
	NumCinematicMipLevels = FMath::Max<int32>( NumCinematicMipLevels, 0 );
}

void UTexture::PostEditChangePropertyImpl(FPropertyChangedEvent& PropertyChangedEvent)
{
	FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	TRACE_CPUPROFILER_EVENT_SCOPE(UTexture_PostEditChangeProperty);

	Super::PostEditChangeProperty(PropertyChangedEvent);

	ON_SCOPE_EXIT
	{
		// PostEditChange is the last step in the import sequence (PreEditChange/PostEditImport/PostEditChange, called twice : see further details) so reset the import-related flags here:
		Build.bIsImporting = false;
		Build.bCustomPropertiesImported = false;
	};

	// When PostEditChange is called as part of the import process (PostEditImport has just been called), it may be called twice : once for the (sub-)object declaration, and once for the definition, the latter being 
	//  when ImportCustomProperties is called. Because texture bulk data is only being copied to in ImportCustomProperties, it's invalid to do anything the first time so we postpone it to the second call :
	if (Build.bIsImporting && !Build.bCustomPropertiesImported)
	{
		return;
	}

	// assume there was a change that needs a new lighting guid :
	SetLightingGuid();

	// Determine whether any property that requires recompression of the texture, or notification to Materials has changed.
	bool RequiresNotifyMaterials = false;
	bool DeferCompressionWasEnabled = false;
	bool bInvalidatesMaterialShaders = true;	// too conservative, but as to not change the current behavior

	FProperty* PropertyThatChanged = PropertyChangedEvent.Property;
	
	ValidateSettingsAfterImportOrEdit(&RequiresNotifyMaterials);

	if ( PropertyThatChanged == nullptr && RequiresNotifyMaterials )
	{
		// if RequiresNotifyMaterials was turned on by Validate
		// for a PostEditChange() with no Property
		// no need to Notify
		// @@ ?? what ? that doesn't seem right, if Validate changed VirtualStreaming you do need to notify
		RequiresNotifyMaterials = false;
	}

	if( PropertyThatChanged )
	{
		static const FName CompressionSettingsName = GET_MEMBER_NAME_CHECKED(UTexture, CompressionSettings);
		static const FName LODGroupName = GET_MEMBER_NAME_CHECKED(UTexture, LODGroup);
		static const FName DeferCompressionName = GET_MEMBER_NAME_CHECKED(FTextureBuildData, DeferCompression);
		static const FName SrgbName = GET_MEMBER_NAME_CHECKED(UTexture, SRGB);
		static const FName VirtualTextureStreamingName = GET_MEMBER_NAME_CHECKED(UTexture, VirtualTextureStreaming);
		static const FName FilterName = GET_MEMBER_NAME_CHECKED(UTexture, Filter);
#if WITH_EDITORONLY_DATA
		static const FName SourceColorSpaceName = GET_MEMBER_NAME_CHECKED(FTextureSourceColorSettings, ColorSpace);
		static const FName CompressionQualityName = GET_MEMBER_NAME_CHECKED(FTextureBuildData, CompressionQuality);
		static const FName OodleTextureSdkVersionName = GET_MEMBER_NAME_CHECKED(FTextureBuildData, OodleTextureSdkVersion);
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		static const FName CompositeTextureName = GET_MEMBER_NAME_CHECKED(FTextureBuildData, CompositeTexture);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif //WITH_EDITORONLY_DATA

		const FName PropertyName = PropertyThatChanged->GetFName();

		if ((PropertyName == CompressionSettingsName) ||
			(PropertyName == FilterName) ||
			(PropertyName == LODGroupName) ||
			(PropertyName == SrgbName))
		{
			RequiresNotifyMaterials = true;
			
			if (PropertyName == LODGroupName)
			{
				// should this be in Validate ? or only when switching to this LODGroup ? (allowing change after)
				if (LODGroup == TEXTUREGROUP_8BitData)
				{
					CompressionSettings = TC_VectorDisplacementmap;
					SRGB = false;
					Filter = TF_Default;
					Build.MipGenSettings = TMGS_FromTextureGroup;
				}
				else if (LODGroup == TEXTUREGROUP_16BitData)
				{
					CompressionSettings = TC_HDR;
					SRGB = false;
					Filter = TF_Default;
					Build.MipGenSettings = TMGS_FromTextureGroup;
				}
				else if ( (uint32)LODGroup >= (uint32)TEXTUREGROUP_MAX )
				{
					// "MAX" is actually the count and not a valid value
					// UE enum code is inconsistent about handling this, sometimes it treats TEXTUREGROUP_MAX as a settable value

					UE_LOGF(LogTexture, Warning, "LODGroup was invalid in uasset [%d vs num=%d], changled to 0.  Fix content and re-save : %ls", 
						(int)LODGroup,(int)TEXTUREGROUP_MAX,*GetPathName());
			
					LODGroup = (TextureGroup)0;
				}
			}
		}
		else if (PropertyName == DeferCompressionName)
		{
			DeferCompressionWasEnabled = Build.DeferCompression;
		}
#if WITH_EDITORONLY_DATA
		else if (PropertyName == SourceColorSpaceName)
		{
			Build.SourceColorSettings.UpdateColorSpaceChromaticities();
		}
		else if (PropertyName == CompressionQualityName)
		{
			RequiresNotifyMaterials = true;
			bInvalidatesMaterialShaders = false;
		}
		else if (PropertyName == VirtualTextureStreamingName)
		{
			RequiresNotifyMaterials = true;
		}
		else if (PropertyName == OodleTextureSdkVersionName)
		{
			// if you write "latest" in editor it becomes the number of the latest version
			static const FName NameLatest("latest");
			static const FName NameCurrent("current");
			if ( Build.OodleTextureSdkVersion == NameLatest || Build.OodleTextureSdkVersion == NameCurrent )
			{
				Build.OodleTextureSdkVersion = CachedGetLatestOodleSdkVersion();
			}
		}
		else if ( PropertyName == CompositeTextureName )
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			if (Build.CompositeTexture && Build.CompositeTexture->GetPartial<FTextureBuildData>().CompositeTexture == this)
			{
				UE_LOGF(LogTexture, Warning, "Cycle detected: Requested composite texture has this texture as its composite texture!");
				Build.CompositeTexture = nullptr;
			}
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
			Build.NotifyIfCompositeTextureChanged();
		}
#endif //WITH_EDITORONLY_DATA
	}

	// PostEditChange() with no property is called at load time , which goes in here
	if (!PropertyThatChanged)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UpdateDependentMaterials);

		// Update any material that uses this texture and must force a recompile of cache resource
		GetHost()->UpdateDependentMaterials(*this);
	}

	// If it's a render target, we always need to update the resource, to avoid an assert when rendering to it,
	// due to a mismatch between the render target and scene render.
	if ( (PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive) == 0 || GetTextureClass() == ETextureClass::RenderTarget )
	{
		// Update the texture resource. This will recache derived data if necessary
		// which may involve recompressing the texture.

		// Note for RenderTarget :
		// if PIE is running, this will cause the RenderTarget to refresh
		// if PIE is not running, this will change the RenderTarget to black
		// in some cases you must always do this even if PIE is not running (eg. if changing size or format)
		// but in other cases you could skip this UpdateResource to leave the existing rendertarget contents valid
		// -> not attempting to do that for now

		UpdateResource();
	}

	// Notify any loaded material instances if changed our compression format
	if (RequiresNotifyMaterials)
	{
		NotifyMaterials(bInvalidatesMaterialShaders ? ENotifyMaterialsEffectOnShaders::Default : ENotifyMaterialsEffectOnShaders::DoesNotInvalidate);
	}
		
#if WITH_EDITORONLY_DATA
	// any texture that is referencing this texture as CompositeTexture needs to be informed
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UpdateDependentTextures);

		for (UTexture* Texture : GetTexturesAffectedByTexture(*this))
		{
			Texture->PostEditChange();
		}
	}
#endif

	for (UAssetUserData* Datum : AssetUserData)
	{
		if (Datum != nullptr)
		{
			Datum->PostEditChangeOwner(PropertyChangedEvent);
		}
	}
}

void UTexture::PostInitPropertiesImpl()
{
	FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	// this was set in the constructor :
	// but it can be stomped from the archetype in duplication
	// re-set it now :
	//check( Source.Owner == this );
	Build.Source.SetOwner(this);

	if (!HasAnyFlags(RF_ClassDefaultObject | RF_NeedLoad))
	{
		// this is for textures that are not being loaded
		// eg. created from code, eg. lightmaps
		// we want them to go ahead and use the latest oodle sdk, since their content is new anyway
		UpdateOodleTextureSdkVersionToLatest();
	}
}

class FTextureDeterminismHelper : public UE::Cook::IDeterminismHelper
{
public:
	FTextureDeterminismHelper(UTexture* InTexture)
		: Texture(InTexture)
	{
	}

	virtual void ConstructDiagnostics(UE::Cook::IDeterminismConstructDiagnosticsContext& Context) override
	{
		FCbWriter Writer;
		if (UE::TextureBuildUtilities::TryWriteCookDeterminismDiagnostics(Writer, Texture, Context.GetTargetPlatform()))
		{
			Context.AddDiagnostic("UTexture", Writer.Save());
		}
	}

private:
	UTexture* Texture;
};

void UTexture::PreSaveImpl(FObjectPreSaveContext ObjectSaveContext)
{
	FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	bool bIsAutosaving = GetHost()->IsAutosaving();
	if (!bIsAutosaving && !ObjectSaveContext.IsProceduralSave())
	{
		GWarn->StatusUpdate(0, 0, FText::Format(NSLOCTEXT("UnrealEd", "SavingPackage_CompressingSourceArt", "Compressing source art for texture:  {0}"), FText::FromString(GetName())));
		Build.Source.Compress();
	}
	
	if (Build.DeferCompression)
	{
		GWarn->StatusUpdate( 0, 0, FText::Format( NSLOCTEXT("UnrealEd", "SavingPackage_CompressingTexture", "Compressing texture:  {0}"), FText::FromString(GetName()) ) );
		Build.DeferCompression = false;
		UpdateResource();
	}

	if (ObjectSaveContext.IsDeterminismDebug())
	{
		ObjectSaveContext.RegisterDeterminismHelper(new FTextureDeterminismHelper(this));
	}
}

bool UTexture::IsPossibleToStreamWhileSavingImpl(const UPackage* SavingPackage) const
{
	const FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	// bIsCookedForEditor is the package's PKG_FilterEditorOnly at load time, which a save batch does not change.
	const UPackage* Package = GetOutermost();
	if (Package != SavingPackage && !Package->bIsCookedForEditor && Build.MipGenSettings == TMGS_NoMipmaps)
	{
		return false;
	}
	return IsPossibleToStream();
}

void UTexture::GetDefaultFormatSettingsImpl(FTextureFormatSettings& OutSettings) const
{
	const FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	OutSettings.CompressionSettings = CompressionSettings;
	OutSettings.CompressionNone = Build.CompressionNone;
	OutSettings.CompressionNoAlpha = Build.CompressionNoAlpha;
	OutSettings.CompressionForceAlpha = Build.CompressionForceAlpha;
	OutSettings.CompressionYCoCg = CompressionYCoCg;
	OutSettings.SRGB = SRGB;
}

void UTexture::GetLayerFormatSettingsImpl(int32 LayerIndex, FTextureFormatSettings& OutSettings) const
{
	const FTextureBuildData& Build = GetPartial<FTextureBuildData>();
#if WITH_EDITORONLY_DATA
	check( Build.Source.Owner == this );
#endif

	check(LayerIndex >= 0);
	if (LayerIndex < Build.LayerFormatSettings.Num())
	{
		OutSettings = Build.LayerFormatSettings[LayerIndex];
	}
	else
	{
		GetDefaultFormatSettings(OutSettings);
	}
}

void UTexture::SetLayerFormatSettingsImpl(int32 LayerIndex, const FTextureFormatSettings& InSettings)
{
	FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	check(LayerIndex >= 0);
	if (LayerIndex == 0 && Build.LayerFormatSettings.Num() == 0)
	{
		// Apply layer0 settings directly to texture properties
		CompressionSettings = InSettings.CompressionSettings;
		Build.CompressionNone = InSettings.CompressionNone;
		Build.CompressionNoAlpha = InSettings.CompressionNoAlpha;
		Build.CompressionForceAlpha = InSettings.CompressionForceAlpha;
		CompressionYCoCg = InSettings.CompressionYCoCg;
		SRGB = InSettings.SRGB;
	}
	else
	{
		if (LayerIndex >= Build.LayerFormatSettings.Num())
		{
			FTextureFormatSettings DefaultSettings;
			GetDefaultFormatSettings(DefaultSettings);
			Build.LayerFormatSettings.Reserve(LayerIndex + 1);
			while (LayerIndex >= Build.LayerFormatSettings.Num())
			{
				Build.LayerFormatSettings.Add(DefaultSettings);
			}
		}
		Build.LayerFormatSettings[LayerIndex] = InSettings;

		// @todo Oodle : inconsistency in SetLayerFormatSettings(0) and possible bug?
		// should SetLayerFormatSettings(0,Settings) always set the base Texture properties?
		// if you call this when you have a LayerFormatSettings[] array, it does not
		// if you query via GetLayerFormatSettings(0) then these settings are seen
		//	but you just get them directly from the texture they are not!
	}
}

void UTexture::GetBuiltTextureSizeImpl(const ITargetPlatformSettings* TargetPlatformSettings, int32& SizeX, int32& SizeY, int32& SizeZ) const
{
	const FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	// TargetPlatformControls not currently used
	if ( Build.Source.IsValid() && TargetPlatformSettings )
	{
		FIntPoint SourceSize = Build.Source.GetLogicalSize();
		SizeX = SourceSize.X;
		SizeY = SourceSize.Y;
	
		SizeZ = Build.Source.GetNumSlices();
		if ( Build.Source.IsLongLatCubemap() )
		{
			SizeZ *= 6;
		}
	
		// Volumes mip down Z, other types don't
		ETextureClass TextureClass = GetTextureClass();
		bool bIsVolume = ( TextureClass == ETextureClass::Volume );
	
		UE::TextureBuildUtilities::GetPowerOfTwoTargetTextureSize(
			SizeX, SizeY, SizeZ,
			bIsVolume, Build.PowerOfTwoMode, Build.ResizeDuringBuildX, Build.ResizeDuringBuildY,
			SizeX, SizeY, SizeZ);

		if (Build.Source.IsLongLatCubemap())
		{
			SizeX = SizeY = UE::TextureBuildUtilities::ComputeLongLatCubemapExtents(SizeX, Build.MaxTextureSize);
		}

		//we need to really have the actual top mip size of output platformdata
		//	(hence the LODBias check below)
		// trying to reproduce here exactly what TextureCompressor + serialization will do = brittle

		if ( Build.MaxTextureSize != 0 )
		{
			while( SizeX > Build.MaxTextureSize || SizeY > Build.MaxTextureSize )
			{
				SizeX = FMath::Max(SizeX>>1,1);
				SizeY = FMath::Max(SizeY>>1,1);
				if ( bIsVolume )
				{
					SizeZ = FMath::Max(SizeZ>>1,1);
				}
			}
		}
	
		const bool bVirtualTextureStreaming = VirtualTextureStreaming && IsVirtualTexturingEnabled(TargetPlatformSettings);

		const UTextureLODSettings& LODSettings = UE::TargetPlatformQueries::GetLODSettings(*TargetPlatformSettings);
		const uint32 LODBiasNoCinematics = FMath::Max<int32>(LODSettings.CalculateLODBias(SizeX, SizeY, GetMinTextureSize(), GetMaxTextureSize(), LODGroup, LODBias, 0, Build.MipGenSettings, bVirtualTextureStreaming, IsStreamable()), 0);
		SizeX = FMath::Max<int32>(SizeX >> LODBiasNoCinematics, 1);
		SizeY = FMath::Max<int32>(SizeY >> LODBiasNoCinematics, 1);
		if ( bIsVolume )
		{
			SizeZ = FMath::Max<int32>(SizeZ >> LODBiasNoCinematics, 1);
		}
	}
}

FName UTexture::GetDefaultTextureFormatNameImpl(const ITargetPlatformSettings* TargetPlatformSettings, const ITargetPlatformControls* TargetPlatformControls, int32 LayerIndex, bool bSupportCompressedVolumeTexture, bool bSupportFilteredFloat32Textures) const
{
	const FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	FName TextureFormatName = NAME_None;

	// Supported texture format names.
	static FName NameDXT1("DXT1");
	static FName NameDXT5("DXT5");
	static FName NameDXT5n("DXT5n");
	static FName NameAutoDXT("AutoDXT");
	static FName NameBC4("BC4");
	static FName NameBC5("BC5");
	static FName NameBGRA8("BGRA8");
	static FName NameXGXR8("XGXR8");
	static FName NameG8("G8");
	static FName NameG16("G16");
	static FName NameVU8("VU8");
	static FName NameRGBA16F("RGBA16F");
	static FName NameRGBA32F("RGBA32F");
	static FName NameR16F("R16F");
	static FName NameR32F("R32F");
	static FName NameBC6H("BC6H");
	static FName NameBC7("BC7");
	static FName NameR5G6B5("R5G6B5");
	static FName NameA1RGB555("A1RGB555");
	

	check(TargetPlatformSettings);

	FTextureFormatSettings FormatSettings;
	GetLayerFormatSettings(LayerIndex, FormatSettings);

	const ETextureSourceFormat SourceFormat = Build.Source.GetFormat(LayerIndex);

	// output format is primarily determined from the CompressionSettings (TC)

	// see if compression needs to be forced off even if requested :
	bool bNoCompression = FormatSettings.CompressionNone				// Code wants the texture uncompressed.
		|| (TargetPlatformControls->HasEditorOnlyData() && Build.DeferCompression)	// The user wishes to defer compression, this is ok for the Editor only.
		|| (FormatSettings.CompressionSettings == TC_EditorIcon) // TC_EditorIcon is "UserInterface2D"
		|| (LODGroup == TEXTUREGROUP_ColorLookupTable)	// Textures in certain LOD groups should remain uncompressed.
		|| (LODGroup == TEXTUREGROUP_Bokeh)
		|| (LODGroup == TEXTUREGROUP_IESLightProfile)
		|| ((GetMaterialType() == MCT_VolumeTexture) && !bSupportCompressedVolumeTexture)
		|| FormatSettings.CompressionSettings == TC_EncodedReflectionCapture;

	if (!bNoCompression)
	{
		int32 SizeX,SizeY;
		GetBuiltTextureSize(TargetPlatformSettings,TargetPlatformControls,SizeX,SizeY);

	
		// Don't compress textures smaller than the DXT block size.
		// Also force uncompressed if size of top mip is not a multiple of 4
		// note that even if top mip is a multiple of 4, lower may not be
		// we can only choose compression if it's supported by all platforms/RHI's (else check TargetPlatform->SupportsFeature)
		// note: does not use the passed-in "BlockSize" parameter, hard coded to 4
		//	 that is correct because ASTC does not require block alignment, only DXTC does which is always a 4-size block
		if ( (SizeX < 4) || (SizeY < 4) || (SizeX % 4 != 0) || (SizeY % 4 != 0) )
		{
			bNoCompression = true;
		}
	}

	bool bUseDXT5NormalMap = false;

	FString UseDXT5NormalMapsString;

	if (TargetPlatformSettings->GetConfigSystem()->GetString(TEXT("SystemSettings"), TEXT("Compat.UseDXT5NormalMaps"), UseDXT5NormalMapsString, GEngineIni))
	{
		bUseDXT5NormalMap = FCString::ToBool(*UseDXT5NormalMapsString);
	}

	// Determine the pixel format of the (un/)compressed texture

	if (FormatSettings.CompressionSettings == TC_LQ)
	{
		bool bLQCompressionSupported = UE::TargetPlatformQueries::SupportsLQCompressionTextureFormat(*TargetPlatformControls);
		if(bLQCompressionSupported)
		{
			TextureFormatName = FormatSettings.CompressionNoAlpha ? NameR5G6B5 : NameA1RGB555;
		}
		else
		{
			TextureFormatName = FormatSettings.CompressionNoAlpha ? NameDXT1 : NameDXT5;
		}
	}
	else if (FormatSettings.CompressionSettings == TC_HDR)
	{
		TextureFormatName = NameRGBA16F;
	}
	else if (FormatSettings.CompressionSettings == TC_HDR_F32)
	{
		TextureFormatName = NameRGBA32F;
	}
	else if (FormatSettings.CompressionSettings == TC_Normalmap)
	{
		TextureFormatName = bUseDXT5NormalMap ? NameDXT5n : NameBC5;
	}
	else if (FormatSettings.CompressionSettings == TC_VectorDisplacementmap)
	{
		TextureFormatName = NameBGRA8;
	}
	else if (FormatSettings.CompressionSettings == TC_Grayscale || 
		FormatSettings.CompressionSettings == TC_Displacementmap)
	{
		// TC_Displacementmap and TC_Grayscale are almost identical
		//	EXCEPT Grayscale sets bReplicateRed (R -> RGB) and DisplacementMap sets bReplicateAlpha (A -> RGBA)
		//	Grayscale reads source R, Displacementmap reads source A
		
		// Grayscale is G8 output, unless source is specifically G16
		//	(eg. RGBA16 source still uses G8 output, not G16)
		if (SourceFormat == TSF_G16)
		{
			TextureFormatName = NameG16;
		}
		else
		{
			TextureFormatName = NameG8;
		}

		/*
		// @todo Oodle: consider alternatively, use G16 for all 16-bit and floating point sources
		if (SourceFormat == TSF_G8 || SourceFormat == TSF_BGRA8)
		{
			TextureFormatName = NameG8;
		}
		else
		{
			// 16 bit or float sources
			TextureFormatName = NameG16;
		}
		*/
	}
	else if ( FormatSettings.CompressionSettings == TC_Alpha)
	{
		TextureFormatName = NameBC4;
	}
	else if (FormatSettings.CompressionSettings == TC_DistanceFieldFont)
	{
		TextureFormatName = NameG8;
	}
	else if ( FormatSettings.CompressionSettings == TC_HDR_Compressed )
	{
		TextureFormatName = NameBC6H;
	}
	else if ( FormatSettings.CompressionSettings == TC_BC7 )
	{
		TextureFormatName = NameBC7;
	}
	else if (FormatSettings.CompressionSettings == TC_HalfFloat)
	{
		TextureFormatName = NameR16F;
	}
	else if (FormatSettings.CompressionSettings == TC_SingleFloat)
	{
		TextureFormatName = NameR32F;
	}
	else if ( FormatSettings.CompressionSettings == TC_Default ||
			FormatSettings.CompressionSettings == TC_Masks )
	{
		if (FormatSettings.CompressionNoAlpha)
		{
			// CompressionNoAlpha changes AutoDXT to DXT1 early
			//	this is unnecessary/redundant, I believe
			//  the later handling of AutoDXT would make this same mapping
			TextureFormatName = NameDXT1;
		}
		else
		{
			// CompressionForceAlpha is applied later, where the bHasAlpha/DetectAlpha check is done and AutoDXT is resolved
			// alternatively it could be mapped immediately to NameDXT5 here.

			TextureFormatName = NameAutoDXT;
		}
	}
	else
	{
		// un-handled CompressionSettings cases will have TextureFormatName == none and go into the bNoCompression branch below
		// alternatively, should TC_EditorIcon be an explicit branch rather than relying on bNoCompression?
		check( TextureFormatName == NAME_None );
	}

	bool bTextureFormatNameIsCompressed =
		(TextureFormatName == NameDXT1) ||
		(TextureFormatName == NameAutoDXT) ||
		(TextureFormatName == NameDXT5) ||
		(TextureFormatName == NameDXT5n) ||
		(TextureFormatName == NameBC4) ||
		(TextureFormatName == NameBC5) ||
		(TextureFormatName == NameBC6H) ||
		(TextureFormatName == NameBC7);
	
	// if !bTextureFormatNameIsCompressed , we already picked an uncompressed format from TC, leave it alone
	if ( (bNoCompression && bTextureFormatNameIsCompressed) || TextureFormatName == NAME_None )
	{
		// TC_EditorIcon & TC_EncodedReflectionCapture weren't handled in the CompressionSettings branches above
		//	so will have FormatName == None and come in here
		
		if (FormatSettings.CompressionSettings == TC_Normalmap && bUseDXT5NormalMap)
		{
			// move R to A like we do for DXT5 normal maps : (NameDXT5n)
			TextureFormatName = NameXGXR8;
		}
		else if (FormatSettings.CompressionSettings == TC_HDR_Compressed )
		{
			TextureFormatName = NameRGBA16F;
		}
		else if (HasHDRSource(LayerIndex))
		{
			// note that if user actually selected an HDR TC we do not come in here
			// @todo Oodle : consider removing HasHDRSource ; user did not pick an HDR TC output format
			TextureFormatName = NameRGBA16F;
		}
		else if (SourceFormat == TSF_G16 &&
			(FormatSettings.CompressionSettings == TC_Grayscale || FormatSettings.CompressionSettings == TC_Displacementmap) )
		{
			// we can only output one channel formats if TC tells the shader to replicate R to RGB
			//	see ShouldUseGreyScaleEditorVisualization and GetSamplerTypeForTexture
			TextureFormatName = NameG16;
		}
		else if (SourceFormat == TSF_G8 &&
			(FormatSettings.CompressionSettings == TC_Grayscale || FormatSettings.CompressionSettings == TC_Displacementmap) )
		{
			// we can only output one channel formats if TC tells the shader to replicate R to RGB
			//	see ShouldUseGreyScaleEditorVisualization and GetSamplerTypeForTexture
			TextureFormatName = NameG8;
		}
		else
		{
			// note CompressionNoAlpha no longer kills alpha if it's forced to uncompressed (eg. because size is not multiple of 4)
			TextureFormatName = NameBGRA8;
		}
	}

	// fix up stage :

	// Some PC GPUs don't support sRGB read from G8 textures (e.g. AMD DX10 cards on ShaderModel3.0)
	// This solution requires 4x more memory but a lot of PC HW emulate the format anyway
	// note: GrayscaleSRGB is off on all targetplatforms currently
	// someday: I think this could use G16 instead and be half the size
	//	 (that's doing the gamma->linear in the G8->G16 conversion)
	if ((TextureFormatName == NameG8) && FormatSettings.SRGB && !TargetPlatformSettings->SupportsFeature(ETargetPlatformFeatures::GrayscaleSRGB))
	{
		TextureFormatName = NameBGRA8;
	}
	
	// remap 32F to 16F if not supported :
	if ( !bSupportFilteredFloat32Textures &&
		( TextureFormatName == NameR32F || TextureFormatName == NameRGBA32F ) )
	{
		// Texture::Filter can be manually set to TF_Nearest , if it's Default it comes from LOD Group
		//   eg. Nearest for TEXTUREGROUP_ColorLookupTable and TEXTUREGROUP_Pixels2D
		const UTextureLODSettings& LODSettings = UE::TargetPlatformQueries::GetLODSettings(*TargetPlatformSettings);
		ETextureSamplerFilter SamplerFilter = LODSettings.GetSamplerFilter(this);

		if ( SamplerFilter != ETextureSamplerFilter::Point )
		{
			// non-Point filters require remap

			UE_LOGF(LogTexture, Display, "32 bit float texture changed to 16F because Filter is not Nearest and !bSupportFilteredFloat32Textures : %ls", *GetPathName());

			if (TextureFormatName == NameR32F)
			{
				TextureFormatName = NameR16F;
			}
			else 
			{
				check(TextureFormatName == NameRGBA32F);

				TextureFormatName = NameRGBA16F;
			}			
		}
	}

	// if we are using a placeholder texture, just DXT it with no alpha.
	if (Availability == ETextureAvailability::CPU)
	{
		TextureFormatName = NameDXT1;
	}

	return TextureFormatName;
}

void UTexture::GetPlatformTextureFormatNamesWithPrefixImpl(const ITargetPlatform* TargetPlatform, TArray<TArray<FName>>& OutFormats) const
{
	const FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	check( OutFormats.Num() == 0 );

	// does GetDefaultTextureFormatNamePerLayer then per-platform remaps , then (optionally) adds platform prefix
	//   (platform prefix implies tiling)
	UE::TargetPlatformQueries::GetTextureFormats(*TargetPlatform, this, OutFormats);

	// almost always == 1, except for Android_Multi, which makes an array of layer formats per variant
	// also OutFormats.Num() == 0 for server-only platforms
	
	// note : FinalizeVirtualTextureLayerFormat can do another set of remaps later; consider moving that here

	// now do optional Oodle prefix after platform remaps :

	bool bOodleTextureSdkVersionIsNone = Build.OodleTextureSdkVersion.IsNone();

	for( TArray<FName> & LayerFormats : OutFormats )
	{
		// conditional prefix only applies the prefix if the prefixed format is supported.
		//	eg. AutoDXT becomes OODLE_AutoDXT but ETC and RGBA8 do not change.
		// The Oodle prefixing & support test should always be last, and no more format remapping should be done after that point.

		for (int32 LayerIndex = 0; LayerIndex < LayerFormats.Num(); ++LayerIndex)
		{
			FName StartName = LayerFormats[LayerIndex];
	
			// can NOT just split name using underscore to get the Platform prefix and Format suffix
			//	because format names have underscores in them (ASTC_ and ETC2_)

			FName WithoutPlatformPrefixName = UE::TextureBuildUtilities::TextureFormatRemovePlatformPrefixFromName(StartName);
			FString WithoutPlatformPrefix = WithoutPlatformPrefixName.ToString();
			checkSlow( StartName.ToString().Find( WithoutPlatformPrefix ) != INDEX_NONE );

			FName ModifiedName = ConditionalGetPrefixedFormat(WithoutPlatformPrefixName, TargetPlatform, bOodleTextureSdkVersionIsNone);
			if ( WithoutPlatformPrefixName != ModifiedName )
			{
				// Got Oodle prefix, now put platform prefix back on :
			
				FString StartNameString = StartName.ToString();
				if ( WithoutPlatformPrefix.Len() < StartNameString.Len() )
				{
					FString PlatformPrefix = StartNameString.Left( StartNameString.Len() - WithoutPlatformPrefix.Len() );
					check( PlatformPrefix + WithoutPlatformPrefix == StartName );

					LayerFormats[LayerIndex] = FName( PlatformPrefix + ModifiedName.ToString() );
					// should now be like PLATFORM_PREFIX_FORMAT
				}
				else
				{
					LayerFormats[LayerIndex] = ModifiedName;
					// should now be like PREFIX_FORMAT
				}
			}
		}
	}

	// result should be :
	//	PLATFORM_PREFIX_FORMAT
	//  (platform and prefix both optional)
}

bool UTexture::ComputeTextureSourceChannelMinMaxImpl(FLinearColor& OutColorMin, FLinearColor& OutColorMax) const
{
	const FTextureBuildData& Build = GetPartial<FTextureBuildData>();
	if (Build.Source.HasLayerColorInfo())
	{
		TArray<FTextureSourceLayerColorInfo> LayerColorInfo;
		Build.Source.GetLayerColorInfo(LayerColorInfo);

		// This function only operates on layer 1. 
		OutColorMin = LayerColorInfo[0].ColorMin;
		OutColorMax = LayerColorInfo[0].ColorMax;
		return true;
	}
	else if (Build.Source.ComputeChannelLinearMinMax(0 /* layer index */, OutColorMin, OutColorMax))
	{
		return true;
	}

	UE_LOGF(LogTexture, Error, "ComputeTextureSourceChannelMinMax failed to GetMipImage. (%ls)", *GetName());
	return false;
}

#endif // WITH_EDITOR

#endif // WITH_EDITORONLY_DATA
