// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IAssetProcessor.h"

namespace UE::SemanticSearch::Private
{
class FTextureProcessor : public IAssetProcessor
{
public:
	// Must be created on the game thread
	FTextureProcessor();

	// Thread safe
	virtual UClass& GetSupportedClass()  const override;
	virtual bool SupportDerivedClasses() const override;
	virtual bool GenerateAssetHash(const FAssetData& Asset, FMemoryHasherBlake3& InHasher) const override;
	virtual void GenerateCaptionRequest(const TSharedRef<const FAssetData>& InAsset, bool bCanDisruptUser, DerivedData::FRequestOwner& RequestOwner, FOnRequestComplete OnRequestComplete) const override;

private:
	// Cache the display value as those are not thread safe
	TMap<FString, FString> MetaDataValueStringToDisplayString;

	};
}

