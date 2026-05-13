// Copyright Epic Games, Inc. All Rights Reserved.

#include "Implementations/ThumbnailBaseProcessor.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "ImageCore.h"
#include "Misc/Guid.h"
#include "Misc/ObjectThumbnail.inl"
#include "Misc/PackageName.h"
#include "ObjectTools.h"

namespace UE::SemanticSearch
{

FGuid FThumbnailBaseAssetProcessor::GetProcessorGuid() const
{
	return FGuid(0x47702F04, 0x21B445B6, 0x96DE9103, 0xC16D689E);
}

bool LoadPackageThumbnail(const FAssetData& AssetData, FAssetMedia& OutMedia, FString& OutError)
{
	FString PackagePath;
	if (!FPackageName::DoesPackageExist(AssetData.PackageName.ToString(), &PackagePath))
	{
		return false;
	}

	const FName ObjectFullName = *AssetData.GetFullName();
	TSet<FName> ObjectsFullName;
	ObjectsFullName.Add(ObjectFullName);

	FThumbnailMap ThumbnailMap;
	// Don't use the cache to avoid pollution. Consider revisiting this?
	if (!ThumbnailTools::LoadThumbnailsFromPackageDirectly(PackagePath, ObjectsFullName, ThumbnailMap, PackagePath))
	{
		return false;
	}

	FObjectThumbnail* Thumbnail = ThumbnailMap.Find(ObjectFullName);
	if (!Thumbnail)
	{
		return false;
	}

	// Convert the format from BGRA8 to RGBA8 inplace
	Thumbnail->DecompressImageData();
	if (!ensure(Thumbnail->GetImage().Format == ERawImageFormat::BGRA8))
	{
		OutError = TEXT("Thumbnail was using an unexpected data format.");
		return false;
	}
	TArrayView<uint8> UncompressedImage = Thumbnail->AccessImageData();
	for (int32 PixelIndex = 0; PixelIndex < UncompressedImage.Num(); PixelIndex += 4)
	{
		constexpr int32 RedOffsetInBGRA8 = 2;
		Swap(UncompressedImage[PixelIndex], UncompressedImage[PixelIndex + RedOffsetInBGRA8]);
	}
	Thumbnail->CompressImageData();
	Thumbnail->AccessImageData().Empty();

	FThumbnailCompressionInterface* Compressor = Thumbnail->GetCompressor();
	if (!Compressor)
	{
		OutError = TEXT("Thumbnail compressor is null");
		return false;
	}

	OutMedia.MimeType = Compressor->GetMimeType();
	OutMedia.Data     = MoveTemp(Thumbnail->AccessCompressedImageData());
	return true;
}

void FThumbnailBaseAssetProcessor::GenerateCaptionRequest(const TSharedRef<const FAssetData>& InAsset, bool bCanDisruptUser, DerivedData::FRequestOwner& RequestOwner, FOnRequestComplete OnRequestComplete) const
{
	if (IsEngineExitRequested())
	{
		OnRequestComplete(false, FCaptionRequest(), FString(), EAssetIndexFailureReason::None);
		return;
	}

	FAssetMedia Media;
	FString Error;
	if (!LoadPackageThumbnail(*InAsset, Media, Error))
	{
		OnRequestComplete(false, FCaptionRequest(),
			Error.IsEmpty() ? FString(TEXT("Couldn't fetch an on-disk thumbnail for the asset")) : Error,
			EAssetIndexFailureReason::PreProcessor);
		return;
	}

	FCaptionRequest CaptionRequest;
	CaptionRequest.AssetMedia.Add(MoveTemp(Media));
	CaptionRequest.AssetPath = InAsset->GetObjectPathString();
	CaptionRequest.AssetType = InAsset->AssetClassPath.ToString();
	CaptionRequest.Metadata  = GetMetadata(InAsset);
	OnRequestComplete(true, MoveTemp(CaptionRequest), FString(), EAssetIndexFailureReason::None);
}

}
