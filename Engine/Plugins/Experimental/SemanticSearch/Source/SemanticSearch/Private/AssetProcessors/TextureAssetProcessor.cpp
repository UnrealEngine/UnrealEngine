// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetProcessors/TextureAssetProcessor.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/Texture.h"
#include "Engine/TextureDefines.h"
#include "ImageCore.h"
#include "Misc/ObjectThumbnail.inl"
#include "Misc/PackageName.h"
#include "ObjectTools.h"
#include "Serialization/MemoryHasher.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"
#include "UObject/ReflectedTypeAccessors.h"

namespace UE::SemanticSearch::Private
{
UClass& FTextureProcessor::GetSupportedClass() const
{
	return *UTexture::StaticClass();
}

bool FTextureProcessor::SupportDerivedClasses() const
{
	return true;
}

bool FTextureProcessor::GenerateAssetHash(const FAssetData& Asset, FMemoryHasherBlake3& InHasher) const
{
	static FGuid TextureProcessorDerivedDataGuid(TEXT("FF41B729-F7E6-408D-A164-55BF969100D8"));

	if (Asset.HasAnyPackageFlags(PKG_Cooked))
	{
		return false;
	}

	FAssetPackageData AssetPackageData;
	if (IAssetRegistry::GetChecked().TryGetAssetPackageData(Asset.PackageName, AssetPackageData) != AssetRegistry::EExists::Exists)
	{
		return false;
	}

	InHasher << TextureProcessorDerivedDataGuid;

	FName PackageName(Asset.PackageName);
	InHasher << PackageName;

	FName AssetName(Asset.AssetName);
	InHasher << AssetName;

	// Just use the save hash for now
	FIoHash PackageHash = AssetPackageData.GetPackageSavedHash();
	InHasher << PackageHash;

	return true;
}

void FTextureProcessor::GenerateCaptionRequest(const TSharedRef<const FAssetData>& InAsset, bool bCanDisruptUser, DerivedData::FRequestOwner& RequestOwner, FOnRequestComplete OnRequestComplete) const
{
	FString PackagePath;
	if (FPackageName::DoesPackageExist(InAsset->PackageName.ToString(), &PackagePath))
	{
		TSet<FName> ObjectsFullName;
		FName ObjectFullName = *InAsset->GetFullName();
		ObjectsFullName.Add(ObjectFullName);

		FThumbnailMap ThumbnailMap;
		// Don't use the cache to avoid pollution. Consider revisiting this?
		if (ThumbnailTools::LoadThumbnailsFromPackageDirectly(PackagePath, ObjectsFullName, ThumbnailMap, PackagePath))
		{
			if (FObjectThumbnail* Thumbnail = ThumbnailMap.Find(ObjectFullName))
			{
				FCaptionRequest CaptionRequest;

				// Convert the format from BGRA8 to RGBA8 inplace;
				Thumbnail->DecompressImageData();
				if (!ensure(Thumbnail->GetImage().Format == ERawImageFormat::BGRA8))
				{
					OnRequestComplete(false, FCaptionRequest(), FString(TEXT("Thumbnail was using an unexpected data format.")));
					return;
				}
				TArrayView<uint8> UncompressedImage = Thumbnail->AccessImageData();
				for (int32 PixelIndex = 0; PixelIndex < UncompressedImage.Num(); PixelIndex += 4)
				{
					constexpr int32 RedOffsetInBGRA8 = 2;
					Swap(UncompressedImage[PixelIndex], UncompressedImage[PixelIndex + RedOffsetInBGRA8]);
				}
				Thumbnail->CompressImageData();
				Thumbnail->AccessImageData().Empty();


				FAssetMedia Media;
				Media.MimeType = Thumbnail->GetCompressor()->GetMimeType();
				Media.Data = MoveTemp(Thumbnail->AccessCompressedImageData());
				CaptionRequest.AssetMedia.Add(MoveTemp(Media));

				CaptionRequest.AssetPath = InAsset->GetObjectPathString();
				CaptionRequest.AssetType = InAsset->AssetClassPath.ToString();

				// Meta data
				CaptionRequest.Metadata = MakeShared<FJsonObject>();
				FString Value;

				auto SetMetadata = [&CaptionRequest, &InAsset, &Value](FName AssetDataTag, FStringView CaptionMetadataKey)
				{
					if (InAsset->GetTagValue(AssetDataTag, Value))
					{
						CaptionRequest.Metadata->SetStringField(FString(CaptionMetadataKey), MoveTemp(Value));
					}
				};

				auto SetMetadataWithDisplayString = [this, &CaptionRequest, &InAsset, &Value](FName AssetDataTag, FStringView CaptionMetadataKey)
				{
					if (InAsset->GetTagValue(AssetDataTag, Value))
					{
						const FString* DisplayValue = MetaDataValueStringToDisplayString.Find(Value);
						CaptionRequest.Metadata->SetStringField(FString(CaptionMetadataKey), DisplayValue ? *DisplayValue : MoveTemp(Value));
					}
				};

				static const FName DimensionsTag(TEXT("Dimensions"));
				SetMetadata(DimensionsTag, TEXTVIEW("Dimensions"));

				static const FName MaxTextureSizeTag(TEXT("MaxTextureSize"));
				if (InAsset->GetTagValue(MaxTextureSizeTag, Value) && Value != TEXTVIEW("0"))
				{
					CaptionRequest.Metadata->SetStringField(FString(TEXTVIEW("MaxTextureSize")), MoveTemp(Value));
				}

				static const FName WrappingX(TEXT("AddressX"));
				SetMetadataWithDisplayString(WrappingX, TEXTVIEW("X-axis Tiling Method"));

				static const FName WrappingY(TEXT("AddressY"));
				SetMetadataWithDisplayString(WrappingY, TEXTVIEW("Y-axis Tiling Method"));

				// Texture arrays
				static const FName WrappingZ(TEXT("AddressZ"));
				SetMetadataWithDisplayString(WrappingZ, TEXTVIEW("Z-axis Tiling Method"));

				// Volume texture
				static const FName WrappingMode(TEXT("AddressMode"));
				SetMetadataWithDisplayString(WrappingMode, TEXTVIEW("Tiling Method"));

				static const FName CompressionSettings(TEXT("CompressionSettings"));
				SetMetadataWithDisplayString(CompressionSettings, TEXTVIEW("Compression Settings"));

				static const FName SRGBTag(TEXT("SRGB"));
				SetMetadata(SRGBTag, TEXTVIEW("sRGB"));

				static const FName VirtualTextureStreamingTag(TEXT("VirtualTextureStreaming"));
				SetMetadata(VirtualTextureStreamingTag, TEXTVIEW("Virtual Texture Streaming"));


				OnRequestComplete(true, MoveTemp(CaptionRequest), FString());
				return;
			}
		}
	}

	OnRequestComplete(false, FCaptionRequest(), FString(TEXT("Couldn't fetch an on-disk thumbnail for the asset")));
}

FTextureProcessor::FTextureProcessor()
{
	// Reflection data is not thread safe in editor
	check(IsInGameThread());

	auto PopulateFromEnum = [this](const UEnum* Enum)
	{
		for (int32 Index = 0; Index < Enum->NumEnums() - 1; ++Index)
		{
			FString Key = Enum->GetNameStringByIndex(Index);

			// We don't want the user localization in our metadata
			FString DisplayValue = Enum->GetDisplayNameTextByIndex(Index).BuildSourceString();
			MetaDataValueStringToDisplayString.Add(MoveTemp(Key), MoveTemp(DisplayValue));
		}
	};

	PopulateFromEnum(StaticEnum<TextureAddress>());
	PopulateFromEnum(StaticEnum<TextureCompressionSettings>());
}

}
