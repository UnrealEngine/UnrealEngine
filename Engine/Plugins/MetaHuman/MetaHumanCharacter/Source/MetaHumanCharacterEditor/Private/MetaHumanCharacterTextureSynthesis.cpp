// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterTextureSynthesis.h"

#include "Editor/EditorEngine.h"
#include "HAL/ConsoleManager.h"
#include "ImageCore.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "PixelFormat.h"
#include "Tasks/Task.h"
#include "TextureResource.h"
#include "UObject/NameTypes.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Logging/StructuredLog.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanFaceTextureSynthesizer.h"
#include "MetaHumanCharacterEditorSubsystem.h"


extern UNREALED_API UEditorEngine* GEditor;

namespace UE::MetaHuman
{
	static FAutoConsoleCommand ResetMetaHumanCharacterTextureSynthesis(
		TEXT("mh.TextureSynthesis.ResetModel"), TEXT("Reset Texture Synthesis by re-loading the model data"),
		FConsoleCommandDelegate::CreateStatic(
			[]()
			{
				if (UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>())
				{
					MetaHumanCharacterEditorSubsystem->ResetTextureSynthesis();
					UE_LOGFMT(LogMetaHumanCharacterEditor, Display, "Texture sythesis reset");
				}
				else
				{
					UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Failed to reset texture synthesis");
				}
			}
		)
	);

	// Texture Type to be used if a cached image is not available by the local model
	static constexpr ESynthesisedTextureType MapToCompatibleTextureType[] =
	{
		ESynthesisedTextureType::Basecolor,
		ESynthesisedTextureType::Basecolor,
		ESynthesisedTextureType::Basecolor,
		ESynthesisedTextureType::Basecolor,

		ESynthesisedTextureType::Normal,
		ESynthesisedTextureType::Normal,
		ESynthesisedTextureType::Normal,
		ESynthesisedTextureType::Normal,

		ESynthesisedTextureType::Cavity,
	};
	static_assert(UE_ARRAY_COUNT(MapToCompatibleTextureType) == static_cast<int32>(ESynthesisedTextureType::Count));

	static UTexture2D* CreateTexture(int32 InSizeX, int32 InSizeY, ESynthesisedTextureType InType, EPixelFormat InPixelFormat)
	{
		// Sanity check
		check(InSizeX >= 0 && (InSizeX == InSizeY));

		// Order should match the one in ESynthesisedTextureType
		static constexpr TextureCompressionSettings TextureTypeToCompressionSettings[] =
		{
			TC_Default,		// Basecolor
			TC_Default,
			TC_Default,
			TC_Default,

			TC_Normalmap,	// Normal
			TC_Normalmap,
			TC_Normalmap,
			TC_Normalmap,

			TC_Default		// Cavity
		};

		static constexpr TextureGroup TextureTypeToTextureGroup[] =
		{
			TEXTUREGROUP_Character,				// Basecolor
			TEXTUREGROUP_Character,
			TEXTUREGROUP_Character,
			TEXTUREGROUP_Character,

			TEXTUREGROUP_CharacterNormalMap,	// Normal
			TEXTUREGROUP_CharacterNormalMap,
			TEXTUREGROUP_CharacterNormalMap,
			TEXTUREGROUP_CharacterNormalMap,

			TEXTUREGROUP_CharacterSpecular		// Cavity
		};

		static_assert(UE_ARRAY_COUNT(TextureTypeToCompressionSettings) == static_cast<int32>(ESynthesisedTextureType::Count));
		static_assert(UE_ARRAY_COUNT(TextureTypeToTextureGroup) == static_cast<int32>(ESynthesisedTextureType::Count));

		const bool bIsAlbedoTexture = InType < ESynthesisedTextureType::Normal;

		// Create a sensible unique name for the texture to allow easy identification when debugging
		const FString TextureName = StaticEnum<ESynthesisedTextureType>()->GetAuthoredNameStringByValue((int64) InType);
		const FString CandidateName = FString::Format(TEXT("T_Face_{0}"), { TextureName });
		const FName AssetName = MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), FName{ CandidateName }, EUniqueObjectNameOptions::GloballyUnique);

		// Create texture
		UTexture2D* Texture = UTexture2D::CreateTransient(InSizeX, InSizeY, InPixelFormat, AssetName);
		if (Texture)
		{
			// Textures properties as expected by the face material

			// Set its properties
			Texture->CompressionSettings = TextureTypeToCompressionSettings[static_cast<int32>(InType)];
			Texture->AlphaCoverageThresholds.W = 1.0f;

			// Disable MIPs for albedo
			Texture->MipGenSettings = bIsAlbedoTexture ? TMGS_NoMipmaps : TMGS_FromTextureGroup;

			// Set texture to the "Character" texture group (rather than the default "World")
			Texture->LODGroup = TextureTypeToTextureGroup[static_cast<int32>(InType)];

			// Set sRGB for albedo textures
			Texture->SRGB = bIsAlbedoTexture;
		}

		return Texture;
	}

	static bool CheckMatchingImageAndTextureSize(const FImageView& InImage, TNotNull<const UTexture2D*> InTexture2D)
	{
		if (const FTexturePlatformData* TexturePlatformData = InTexture2D->GetPlatformData())
		{
			const FPixelFormatInfo& FormatInfo = GPixelFormats[InTexture2D->GetPixelFormat()];

			return	InImage.SizeX == TexturePlatformData->Mips[0].SizeX ||
					InImage.SizeY == TexturePlatformData->Mips[0].SizeY ||
					InImage.GetBytesPerPixel() == FormatInfo.BlockBytes;
		}

		return false;
	}

	static void CopySynthesizedDataToTexture2D(TConstArrayView<uint8> InSynthesizedRawData, UTexture2D* InOutTexture2D)
	{
		check(InOutTexture2D);
		check(!InSynthesizedRawData.IsEmpty());

		// TODO: Legacy code, revisit to check what still makes sense

		// Get Texture2DData
		const int32 MipLevel = 0;
		FTexture2DMipMap& Mip = InOutTexture2D->GetPlatformData()->Mips[MipLevel];
		uint8* Texture2DData = (uint8*)Mip.BulkData.Lock(LOCK_READ_WRITE);
		if (!Texture2DData
			|| Mip.BulkData.GetBulkDataSize() != InSynthesizedRawData.Num())
		{
			ensure(false);
			return;
		}

		// Copy the data into the final UTexture2D
		FMemory::Memcpy(Texture2DData, InSynthesizedRawData.GetData(), InSynthesizedRawData.Num());

		// Unlock source data
		Mip.BulkData.Unlock();

		// Refresh rendering thread
		InOutTexture2D->UpdateResource();
	}

	static FMetaHumanFaceTextureSynthesizer::FTextureSynthesisParams SkinPropertiesToSynthesizerParams(const FMetaHumanCharacterSkinProperties& SkinProperties, int32 MaxHFIndex)
	{
		return FMetaHumanFaceTextureSynthesizer::FTextureSynthesisParams{
			.SkinUVFromUI = FVector2f{ SkinProperties.U, SkinProperties.V },
			.HighFrequencyIndex = static_cast<int32>(SkinProperties.Texture * (MaxHFIndex - 1)),
			.MapType = FMetaHumanFaceTextureSynthesizer::EMapType::Base
		};
	}

	static TArray<ESynthesisedTextureType> GetSupportedTextureTypes(const FMetaHumanFaceTextureSynthesizer& InFaceTextureSynthesizer)
	{
		// Ensure that ESynthesisedTextureType and FMetaHumanFaceTextureSynthesizer::EMapType are in sync
		static_assert(static_cast<int32>(ESynthesisedTextureType::Basecolor) == 0);
		static_assert(static_cast<int32>(ESynthesisedTextureType::Normal) == static_cast<int32>(FMetaHumanFaceTextureSynthesizer::EMapType::Animated2) + 1);

		const int32 BaseNormalIndex = static_cast<int32>(ESynthesisedTextureType::Normal);
		TArray<ESynthesisedTextureType> OutTextureTypes{};

		const TArray<FMetaHumanFaceTextureSynthesizer::EMapType> SupportedAlbedoTypes = InFaceTextureSynthesizer.GetSupportedAlbedoMapTypes();
		for (FMetaHumanFaceTextureSynthesizer::EMapType MapType : SupportedAlbedoTypes)
		{
			const int32 MapIndex = static_cast<int32>(MapType);
			OutTextureTypes.Add(static_cast<ESynthesisedTextureType>(MapIndex));
		}

		const TArray<FMetaHumanFaceTextureSynthesizer::EMapType> SupportedNormalTypes = InFaceTextureSynthesizer.GetSupportedNormalMapTypes();
		for (FMetaHumanFaceTextureSynthesizer::EMapType MapType : SupportedNormalTypes)
		{
			const int32 MapIndex = static_cast<int32>(MapType);
			OutTextureTypes.Add(static_cast<ESynthesisedTextureType>(BaseNormalIndex + MapIndex));
		}

		// Cavity should always be supported
		OutTextureTypes.Add(ESynthesisedTextureType::Cavity);

		return OutTextureTypes;
	}
} // namespace UE::MetaHuman

void FMetaHumanCharacterTextureSynthesis::InitFaceTextureSynthesizer(FMetaHumanFaceTextureSynthesizer& OutFaceTextureSynthesizer)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FMetaHumanCharacterTextureSynthesis::InitFaceTextureSynthesizer");
	
	// First try to initialize the face synthesizer with the model path from the plugin Settings 
	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);
	const FString TextureSynthesisModelPath = Settings->TextureSynthesisModelDir.Path;
 
	if (!TextureSynthesisModelPath.IsEmpty())
	{
		// Assume it is a valid model directory
		if (FPaths::DirectoryExists(TextureSynthesisModelPath) && OutFaceTextureSynthesizer.Init(TextureSynthesisModelPath, Settings->TextureSynthesisThreadCount))
		{
			return;
		}
		else
		{
			UE_LOGFMT(LogMetaHumanCharacterEditor, Warning, "Failed to initialize texture synthesis model from: {TextureSynthesisModelPath}, will try to load the default models", TextureSynthesisModelPath);
		}
	}

	// Try to load the test model from the Plugin Content
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME);
	// Paths to find model data in order of priority
	const FString DefaultModelPaths[] =
	{
		Plugin->GetContentDir() + TEXT("/Optional/TextureSynthesis/HT-J_sl-sRGB_res-1024_nchr-154_sig-10_uint-8-8_NOANIM"),
		Plugin->GetContentDir() + TEXT("/TextureSynthesis/Models/HT-154_sl-sRGB_res-128_nchr-003_sig-10_uint-8-8")
	};

	bool bIsModelLoaded = false;
	for (const FString& ModelPath : DefaultModelPaths)
	{
		if (OutFaceTextureSynthesizer.Init(ModelPath, Settings->TextureSynthesisThreadCount))
		{
			bIsModelLoaded = true;
			break;
		}
	}

	if (!bIsModelLoaded)
	{
		UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Failed to initialize texture synthesis with default models, skin editing will be disabled");
	}
}

void FMetaHumanCharacterTextureSynthesis::InitSynthesizedFaceData(const FMetaHumanFaceTextureSynthesizer& InFaceTextureSynthesizer,
																  const TMap<ESynthesisedTextureType, FMetaHumanCharacterTextureInfo>& InTextureInfo,
																  TMap<ESynthesisedTextureType, TObjectPtr<UTexture2D>>& OutSynthesizedFaceTextures,
																  TMap<ESynthesisedTextureType, FImage>& OutSynthesizedFaceImages)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FMetaHumanCharacterTextureSynthesis::InitSynthesizedFaceData");

	if (OutSynthesizedFaceTextures.IsEmpty())
	{
		if (InTextureInfo.IsEmpty())
		{
			FMetaHumanCharacterTextureSynthesis::CreateSynthesizedFaceTextures(InFaceTextureSynthesizer.GetTextureSizeX(), OutSynthesizedFaceTextures);
		}
		else
		{
			// Synthesized Face Textures need to match the ones expected by the preview material, so always create one for all types
			for (ESynthesisedTextureType TextureType : TEnumRange<ESynthesisedTextureType>())
			{
				// Get a compatible texture type if there is no info for this texture
				const ESynthesisedTextureType MatchedTextureType = InTextureInfo.Contains(TextureType) ? TextureType : UE::MetaHuman::MapToCompatibleTextureType[static_cast<int32>(TextureType)];

				// Get the texture size
				int32 TextureSizeX = InFaceTextureSynthesizer.GetTextureSizeX();
				int32 TextureSizeY = InFaceTextureSynthesizer.GetTextureSizeY();
				if (const FMetaHumanCharacterTextureInfo* TextureInfo = InTextureInfo.Find(MatchedTextureType))
				{
					TextureSizeX = TextureInfo->SizeX;
					TextureSizeY = TextureInfo->SizeY;
				}
				else
				{
					const FString TextureTypeName = StaticEnum<ESynthesisedTextureType>()->GetAuthoredNameStringByIndex(static_cast<int64>(TextureType));
					UE_LOGFMT(LogMetaHumanCharacterEditor, Warning, "No compatible texture info for {TextureTypeName}, using the default size", *TextureTypeName);
				}

				OutSynthesizedFaceTextures.FindOrAdd(TextureType) = CreateFaceTexture(TextureType, TextureSizeX, TextureSizeY);
			}
		}
	}

	if (OutSynthesizedFaceImages.IsEmpty())
	{
		if (InTextureInfo.IsEmpty())
		{
			// Create cached images for all types of maps that the local model supports
			const TArray<ESynthesisedTextureType> SupportedTextureTypes = UE::MetaHuman::GetSupportedTextureTypes(InFaceTextureSynthesizer);
			for (ESynthesisedTextureType TextureType : SupportedTextureTypes)
			{
				FImage& NewSynthesizedFaceTexture = OutSynthesizedFaceImages.Add(TextureType);
				NewSynthesizedFaceTexture.Init(InFaceTextureSynthesizer.GetTextureSizeX(), 
												InFaceTextureSynthesizer.GetTextureSizeY(), 
												InFaceTextureSynthesizer.GetTextureFormat(), 
												InFaceTextureSynthesizer.GetTextureColorSpace());
			}
		}
		else
		{
			for (const TPair<ESynthesisedTextureType, FMetaHumanCharacterTextureInfo>& TextureInfoPair : InTextureInfo)
			{
				const FMetaHumanCharacterTextureInfo& TextureInfo = TextureInfoPair.Value;

				OutSynthesizedFaceImages.Add(TextureInfoPair.Key, TextureInfo.GetBlankImage());
			}
		}
	}
}

UTexture2D* FMetaHumanCharacterTextureSynthesis::CreateFaceTexture(ESynthesisedTextureType InTextureType, int32 InSizeX, int32 InSizeY)
{
	return UE::MetaHuman::CreateTexture(InSizeX, InSizeY, InTextureType, PF_B8G8R8A8);
}

void FMetaHumanCharacterTextureSynthesis::CreateSynthesizedFaceTextures(int32 InResolution,
	TMap<ESynthesisedTextureType, TObjectPtr<UTexture2D>>& OutSynthesizedFaceTextures)
{
	for (ESynthesisedTextureType TextureType : TEnumRange<ESynthesisedTextureType>())
	{
		OutSynthesizedFaceTextures.Emplace(TextureType, CreateFaceTexture(TextureType, InResolution, InResolution));
	}
}

bool FMetaHumanCharacterTextureSynthesis::AreTexturesAndImagesSuitableForSynthesis(
	const FMetaHumanFaceTextureSynthesizer& InFaceTextureSynthesizer,
	const TMap<ESynthesisedTextureType, TObjectPtr<UTexture2D>>& InSynthesizedFaceTextures,
	const TMap<ESynthesisedTextureType, FImage>& InSynthesizedFaceImages)
{
	for (ESynthesisedTextureType TextureType : TEnumRange<ESynthesisedTextureType>())
	{
		const TObjectPtr<UTexture2D>* TexturePtr = InSynthesizedFaceTextures.Find(TextureType);
		if (!TexturePtr)
		{
			// Expected to find a texture of this type
			return false;
		}

		const TObjectPtr<UTexture2D> Texture = *TexturePtr;

		if (Texture && (Texture->GetSizeX() != InFaceTextureSynthesizer.GetTextureSizeX()
			|| Texture->GetSizeY() != InFaceTextureSynthesizer.GetTextureSizeY()))
		{
			// TODO: Check texture is of the correct type for completeness
			return false;
		}
	}

	for (const TPair<ESynthesisedTextureType, FImage>& Kvp : InSynthesizedFaceImages)
	{
		const FImage& Image = Kvp.Value;
		if (Image.SizeX != InFaceTextureSynthesizer.GetTextureSizeX()
			|| Image.SizeY != InFaceTextureSynthesizer.GetTextureSizeY()
			|| Image.Format != InFaceTextureSynthesizer.GetTextureFormat()
			|| Image.GammaSpace != InFaceTextureSynthesizer.GetTextureColorSpace())
		{
			return false;
		}
	}

	return true;
}

FMetaHumanFaceTextureSynthesizer::FTextureSynthesisParams FMetaHumanCharacterTextureSynthesis::SkinPropertiesToSynthesizerParams(const FMetaHumanCharacterSkinProperties& InSkinProperties, const FMetaHumanFaceTextureSynthesizer& InFaceTextureSynthesizer)
{
	return UE::MetaHuman::SkinPropertiesToSynthesizerParams(InSkinProperties, InFaceTextureSynthesizer.GetMaxHighFrequencyIndex());
}

bool FMetaHumanCharacterTextureSynthesis::SynthesizeFaceTextures(const FMetaHumanCharacterSkinProperties& InSkinProperties, const FMetaHumanFaceTextureSynthesizer& InFaceTextureSynthesizer, TMap<ESynthesisedTextureType, FImage>& OutCachedImages)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FMetaHumanCharacterTextureSynthesis::SynthesizeFaceTextures");

	FMetaHumanFaceTextureSynthesizer::FTextureSynthesisParams Params = UE::MetaHuman::SkinPropertiesToSynthesizerParams(InSkinProperties, InFaceTextureSynthesizer.GetMaxHighFrequencyIndex());

	// Synthesize albedo maps
	for (ESynthesisedTextureType TextureType :
		{
			ESynthesisedTextureType::Basecolor,
			ESynthesisedTextureType::Basecolor_Animated_CM1,
			ESynthesisedTextureType::Basecolor_Animated_CM2,
			ESynthesisedTextureType::Basecolor_Animated_CM3,
		})
	{
		Params.MapType = static_cast<FMetaHumanFaceTextureSynthesizer::EMapType>(TextureType);

		if (OutCachedImages.Contains(TextureType))
		{
			if (!InFaceTextureSynthesizer.SynthesizeAlbedo(Params, OutCachedImages[TextureType]))
			{
				const FString TextureTypeName = StaticEnum<ESynthesisedTextureType>()->GetAuthoredNameStringByIndex(static_cast<int64>(TextureType));
				UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Failed to synthesize albedo map: {AlbedoMapTypeName}", *TextureTypeName);
				return false;
			}
		}
	}

	return true;
}

bool FMetaHumanCharacterTextureSynthesis::SynthesizeFaceAlbedoWithHFMap(ESynthesisedTextureType InTextureType, const FMetaHumanCharacterSkinProperties& InSkinProperties, 
	const FMetaHumanFaceTextureSynthesizer& InFaceTextureSynthesizer, const TStaticArray<TArray<uint8>, 4>& InHFMaps, FImageView OutImage)
{
	const int32 TextureIndex = static_cast<int32>(InTextureType);
	
	if (InTextureType >= ESynthesisedTextureType::Normal)
	{
		const FString TextureTypeName = StaticEnum<ESynthesisedTextureType>()->GetAuthoredNameStringByIndex(static_cast<int64>(TextureIndex));
		UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Invalid texture type [{TextureTypeName}] passed to SynthesizeFaceAlbedoWithHFMap, only base color types are supported", *TextureTypeName);
		return false;
	}

	FMetaHumanFaceTextureSynthesizer::FTextureSynthesisParams Params = UE::MetaHuman::SkinPropertiesToSynthesizerParams(InSkinProperties, InFaceTextureSynthesizer.GetMaxHighFrequencyIndex());
	Params.MapType = static_cast<FMetaHumanFaceTextureSynthesizer::EMapType>(TextureIndex);

	if (!InFaceTextureSynthesizer.SynthesizeAlbedoWithHF(Params, InHFMaps, OutImage))
	{
		const FString TextureTypeName = StaticEnum<ESynthesisedTextureType>()->GetAuthoredNameStringByIndex(static_cast<int64>(TextureIndex));
		UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Failed to synthesize albedo map: {TextureTypeName}", *TextureTypeName);
		return false;
	}

	return true;
}

bool FMetaHumanCharacterTextureSynthesis::SelectFaceTextures(const FMetaHumanCharacterSkinProperties& InSkinProperties, const FMetaHumanFaceTextureSynthesizer& InFaceTextureSynthesizer, TMap<ESynthesisedTextureType, FImage>& OutCachedImages)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FMetaHumanCharacterTextureSynthesis::SelectFaceTextures");
	
	FMetaHumanFaceTextureSynthesizer::FTextureSynthesisParams Params = UE::MetaHuman::SkinPropertiesToSynthesizerParams(InSkinProperties, InFaceTextureSynthesizer.GetMaxHighFrequencyIndex());
	const int32 BaseNormalIndex = static_cast<int32>(ESynthesisedTextureType::Normal);

	// Select normal maps
	for (ESynthesisedTextureType TextureType :
		{
			ESynthesisedTextureType::Normal,
			ESynthesisedTextureType::Normal_Animated_WM1,
			ESynthesisedTextureType::Normal_Animated_WM2,
			ESynthesisedTextureType::Normal_Animated_WM3,
		})
	{
		Params.MapType = static_cast<FMetaHumanFaceTextureSynthesizer::EMapType>(static_cast<int32>(TextureType) - BaseNormalIndex);

		if (OutCachedImages.Contains(TextureType))
		{
			if (!InFaceTextureSynthesizer.SelectNormal(Params, OutCachedImages[TextureType]))
			{
				const FString TextureTypeName = StaticEnum<ESynthesisedTextureType>()->GetAuthoredNameStringByIndex(static_cast<int64>(TextureType));
				UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Failed to select normal map: {NormalMapTypeName}", *TextureTypeName);
				return false;
			}
		}
	}

	// Select the cavity map
	if (OutCachedImages.Contains(ESynthesisedTextureType::Cavity))
	{
		if (!InFaceTextureSynthesizer.SelectCavity(Params.HighFrequencyIndex, OutCachedImages[ESynthesisedTextureType::Cavity]))
		{
			UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Failed to select cavity map");
			return false;
		}
	}

	return true;
}

void FMetaHumanCharacterTextureSynthesis::UpdateFaceTexture(TConstArrayView<uint8> InRawData, TNotNull<UTexture2D*> InOutTexture)
{
	UE::MetaHuman::CopySynthesizedDataToTexture2D(InRawData, InOutTexture);
}

bool FMetaHumanCharacterTextureSynthesis::UpdateFaceTextures(const TMap<ESynthesisedTextureType, FImage>& InCachedImages, TMap<ESynthesisedTextureType, TObjectPtr<UTexture2D>>& OutSynthesizedFaceTextures)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FMetaHumanCharacterTextureSynthesis::UpdateFaceTextures");
	
	if (OutSynthesizedFaceTextures.Num() != static_cast<int32>(ESynthesisedTextureType::Count))
	{
		UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Invalid synthesized data sizes: cached images {InCachedImages.Num}, textures {OutSynthesizedFaceTextures.Num}", InCachedImages.Num(), OutSynthesizedFaceTextures.Num());
		return false;
	}

	// Iterate through all textures and assign the best available cached image
	for (ESynthesisedTextureType TextureType : TEnumRange<ESynthesisedTextureType>())
	{
		const ESynthesisedTextureType CachedImageTextureType = InCachedImages.Contains(TextureType) ? TextureType : UE::MetaHuman::MapToCompatibleTextureType[static_cast<int32>(TextureType)];

		if (!InCachedImages.Contains(CachedImageTextureType))
		{
			const FString TextureTypeName = StaticEnum<ESynthesisedTextureType>()->GetAuthoredNameStringByIndex(static_cast<int64>(TextureType));
			UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "No compatible cached image for {TextureTypeName}", *TextureTypeName);
			return false;
		}

		check(OutSynthesizedFaceTextures.Contains(TextureType));
		if (!UE::MetaHuman::CheckMatchingImageAndTextureSize(InCachedImages[CachedImageTextureType], OutSynthesizedFaceTextures[TextureType]))
		{
			const FString TextureTypeName = StaticEnum<ESynthesisedTextureType>()->GetAuthoredNameStringByIndex(static_cast<int64>(TextureType));
			UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Mismatch between synthesized albedo texture and generated image for {TextureTypeName}", *TextureTypeName);
			return false;
		}
		UpdateFaceTexture(InCachedImages[CachedImageTextureType].RawData, OutSynthesizedFaceTextures[TextureType]);
	}

	return true;
}
