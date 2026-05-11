// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IAssetProcessor.h"

namespace UE::SemanticSearch::Private
{

class FDataAssetProcessor : public IAssetProcessor
{
public:
	constexpr virtual FStringView GetProcessSubBucketName() const override
	{
		return TEXTVIEW("FDataAssetProcessor");
	}

	// Thread safe
	virtual UClass& GetSupportedClass() const override;
	virtual bool SupportDerivedClasses() const override;
	virtual FGuid GetProcessorGuid() const override;
	virtual void GenerateCaptionRequest(const TSharedRef<const FAssetData>& InAsset, bool bCanDisruptUser, DerivedData::FRequestOwner& RequestOwner, FOnRequestComplete OnRequestComplete) const override;

	virtual TSharedPtr<FJsonObject> GetMetadata(const TSharedRef<const FAssetData>& InAsset) const override;
};

}