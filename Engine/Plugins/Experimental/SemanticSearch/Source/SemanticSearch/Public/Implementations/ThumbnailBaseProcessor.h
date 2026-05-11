// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IAssetProcessor.h"

#include "Serialization/MemoryHasher.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
struct FAssetData;

namespace UE::SemanticSearch
{

/**
 * Reusable base class for asset processors that operate via on-disk thumbnails.
 */
class SEMANTICSEARCH_API FThumbnailBaseAssetProcessor : public IAssetProcessor
{
public:

	/** Bump this to invalidate previously cached derived data. */
	virtual FGuid GetProcessorGuid() const override;

	virtual void GenerateCaptionRequest(const TSharedRef<const FAssetData>& InAsset, bool bCanDisruptUser, DerivedData::FRequestOwner& RequestOwner, FOnRequestComplete OnRequestComplete) const override;
};

}
