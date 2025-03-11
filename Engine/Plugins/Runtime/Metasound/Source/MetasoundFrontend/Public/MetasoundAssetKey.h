// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundVertex.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MetasoundAssetKey.generated.h"


USTRUCT()
struct METASOUNDFRONTEND_API FMetaSoundAssetKey
{
	GENERATED_BODY()

	UPROPERTY()
	FMetasoundFrontendClassName ClassName;

	UPROPERTY()
	FMetasoundFrontendVersionNumber Version;

	FMetaSoundAssetKey() = default;
	FMetaSoundAssetKey(const FMetasoundFrontendClassName& InClassName, const FMetasoundFrontendVersionNumber& InVersion);
	FMetaSoundAssetKey(const Metasound::Frontend::FNodeClassRegistryKey& RegKey);
	FMetaSoundAssetKey(const FMetasoundFrontendClassMetadata& InMetadata);

	FORCEINLINE friend bool operator==(const FMetaSoundAssetKey& InLHS, const FMetaSoundAssetKey& InRHS)
	{
		return (InLHS.ClassName == InRHS.ClassName) && (InLHS.Version == InRHS.Version);
	}

	FORCEINLINE friend bool operator<(const FMetaSoundAssetKey& InLHS, const FMetaSoundAssetKey& InRHS)
	{
		if (InLHS.ClassName == InRHS.ClassName)
		{
			return InLHS.Version < InRHS.Version;
		}

		return InLHS.ClassName < InRHS.ClassName;
	}

	friend FORCEINLINE uint32 GetTypeHash(const FMetaSoundAssetKey& InKey)
	{
		return HashCombineFast(GetTypeHash(InKey.ClassName), GetTypeHash(InKey.Version));
	}

	// Returns invalid asset key.
	static const FMetaSoundAssetKey& GetInvalid();

	// Returns whether or not key is valid.
	bool IsValid() const;

	// Returns whether or not ClassType is supported by asset/asset key.
	static bool IsValidType(EMetasoundFrontendClassType ClassType);

	// Returns string representation of asset key.
	FString ToString() const;
};

namespace Metasound::Frontend
{
	// Struct moved to global namespace and made a USTRUCT. This alias is here for back compat.
	using FAssetKey = FMetaSoundAssetKey;
} // namespace Metasound::Frontend
