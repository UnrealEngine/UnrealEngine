// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Implementations/GraphAssetProcessorBase.h"

namespace UE::SemanticSearch::Private
{

class FPCGGraphProcessor : public FGraphAssetProcessorBase
{
public:
	constexpr virtual FStringView GetProcessSubBucketName() const override
	{
		return TEXTVIEW("FPCGGraphProcessor");
	}

	// Thread safe
	virtual UClass& GetSupportedClass() const override;
	virtual bool SupportDerivedClasses() const override;

	virtual TSharedPtr<FJsonObject> GetGraphJson(const TSharedRef<const FAssetData>& InAsset) const override;
	virtual TSharedPtr<FJsonObject> GetMetadata(const TSharedRef<const FAssetData>& InAsset) const override;
};

}
