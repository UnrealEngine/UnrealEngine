// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MetasoundAssetKey.h"
#include "UObject/Object.h"

#include "MetasoundAssetReferenceTagCollection.generated.h"


// Minimal Json-serializable array of references. Helper struct for asset tag serialization.
USTRUCT()
struct FMetaSoundAssetReferenceTagCollection
{
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TArray<FMetaSoundAssetKey> AssetKeys;
#endif // WITH_EDITORONLY_DATA
};