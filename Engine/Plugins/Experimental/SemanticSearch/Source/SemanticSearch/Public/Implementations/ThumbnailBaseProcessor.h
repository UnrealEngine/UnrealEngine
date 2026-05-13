// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IAssetProcessor.h"
#include "Interfaces/IEmbeddingProvider.h"

#include "Serialization/MemoryHasher.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
struct FAssetData;

namespace UE::SemanticSearch
{

/**
 * Loads the on-disk package thumbnail for AssetData and converts it to an FAssetMedia
 * (compressed BGRA->RGBA, MIME type from the thumbnail's compressor). Used both by
 * FThumbnailBaseAssetProcessor::GenerateCaptionRequest and by external callers
 * (e.g. CaptureVisualsCommand for the thumbnail chain in the orbit pipeline).
 */
SEMANTICSEARCH_API bool LoadPackageThumbnail(const FAssetData& AssetData, FAssetMedia& OutMedia, FString& OutError);

/**
 * Reusable base class for asset processors that operate via on-disk thumbnails.
 */
class FThumbnailBaseAssetProcessor : public IAssetProcessor
{
public:

	/** Bump this to invalidate previously cached derived data. */
	SEMANTICSEARCH_API virtual FGuid GetProcessorGuid() const override;

	SEMANTICSEARCH_API virtual void GenerateCaptionRequest(const TSharedRef<const FAssetData>& InAsset, bool bCanDisruptUser, DerivedData::FRequestOwner& RequestOwner, FOnRequestComplete OnRequestComplete) const override;
};

}
