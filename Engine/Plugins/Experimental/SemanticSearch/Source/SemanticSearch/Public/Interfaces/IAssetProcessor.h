// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringFwd.h"
#include "Interfaces/IEmbeddingProvider.h"
#include "Serialization/MemoryHasher.h"
#include "Templates/Function.h"

class UClass;
struct FAssetData;


namespace UE::DerivedData
{
	class FRequestOwner;
}

namespace UE::SemanticSearch
{
struct FCaptionRequest;

using FOnRequestComplete = TUniqueFunction<void(bool HasGeneratedCationRequest, FCaptionRequest&& CaptionRequest, FString&& ErrorMessage)>;

class IAssetProcessor
{
public:
	virtual UClass& GetSupportedClass() const = 0;
	virtual bool SupportDerivedClasses() const = 0;

	virtual void GenerateAssetHash(const FAssetData& Asset, FMemoryHasherBlake3& InHasher) const = 0;
	virtual FStringView GetAssetProcessorName() const = 0;

	virtual bool GenerateCaptionRequest(const TSharedRef<const FAssetData>& InAsset, bool bCanDisruptUser, DerivedData::FRequestOwner& RequestOwner, FOnRequestComplete OnRequestComplete) const = 0;

	virtual ~IAssetProcessor() = default;
};

}