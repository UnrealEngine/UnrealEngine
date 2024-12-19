// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MetasoundFrontendDocument.h"
#include "MetasoundNodeInterface.h"
#include "Misc/CoreDefines.h"
#include "UObject/NoExportTypes.h"
#include "UObject/TopLevelAssetPath.h"


namespace Metasound::Frontend
{
	// Forward Declarations
	struct FAssetKey;

	/** FNodeClassInfo contains a minimal set of information needed to find and query node classes. */
	struct METASOUNDFRONTEND_API FNodeClassInfo
	{
		// ClassName of the given class
		FMetasoundFrontendClassName ClassName;

		// The type of this node class
		EMetasoundFrontendClassType Type = EMetasoundFrontendClassType::Invalid;

		// The ID used for the Asset Classes. If zero, class is natively defined.
		FGuid AssetClassID;

		// Path to asset containing graph if external type and references asset class.
		FTopLevelAssetPath AssetPath;

		// Version of the registered class
		FMetasoundFrontendVersionNumber Version;

#if WITH_EDITORONLY_DATA
		// Types of class inputs
		TSet<FName> InputTypes;

		// Types of class outputs
		TSet<FName> OutputTypes;

		// Whether or not class is preset
		bool bIsPreset = false;
#endif // WITH_EDITORONLY_DATA

		FNodeClassInfo() = default;

		// Constructor used to generate NodeClassInfo from a class' Metadata.
		// (Does not cache AssetPath and thus may not support loading asset
		// should the class originate from one).
		FNodeClassInfo(const FMetasoundFrontendClassMetadata& InMetadata);

		// Constructor used to generate NodeClassInfo from an asset
		FNodeClassInfo(const FMetasoundFrontendGraphClass& InClass, const FTopLevelAssetPath& InAssetPath);
	};

	struct METASOUNDFRONTEND_API FNodeClassRegistryKey
	{
		EMetasoundFrontendClassType Type = EMetasoundFrontendClassType::Invalid;
		FMetasoundFrontendClassName ClassName;
		FMetasoundFrontendVersionNumber Version;

		FNodeClassRegistryKey() = default;
		FNodeClassRegistryKey(EMetasoundFrontendClassType InType, const FMetasoundFrontendClassName& InClassName, int32 InMajorVersion, int32 InMinorVersion);
		FNodeClassRegistryKey(EMetasoundFrontendClassType InType, const FMetasoundFrontendClassName& InClassName, const FMetasoundFrontendVersionNumber& InVersion);
		FNodeClassRegistryKey(const FNodeClassMetadata& InNodeMetadata);
		FNodeClassRegistryKey(const FMetasoundFrontendClassMetadata& InNodeMetadata);
		FNodeClassRegistryKey(const FMetasoundFrontendGraphClass& InGraphClass);
		FNodeClassRegistryKey(const FNodeClassInfo& InClassInfo);
		FNodeClassRegistryKey(const FAssetKey& AssetKey);

		FORCEINLINE friend bool operator==(const FNodeClassRegistryKey& InLHS, const FNodeClassRegistryKey& InRHS)
		{
			return (InLHS.Type == InRHS.Type) && (InLHS.ClassName == InRHS.ClassName) && (InLHS.Version == InRHS.Version);
		}

		FORCEINLINE friend bool operator<(const FNodeClassRegistryKey& InLHS, const FNodeClassRegistryKey& InRHS)
		{
			if (static_cast<uint8>(InLHS.Type) == static_cast<uint8>(InRHS.Type))
			{
				if (InLHS.ClassName == InRHS.ClassName)
				{
					return InLHS.Version < InRHS.Version;
				}

				return InLHS.ClassName < InRHS.ClassName;
			}

			return static_cast<uint8>(InLHS.Type) < static_cast<uint8>(InRHS.Type);
		}

		friend FORCEINLINE uint32 GetTypeHash(const FNodeClassRegistryKey& InKey)
		{
			const int32 Hash = HashCombineFast(static_cast<uint32>(InKey.Type), GetTypeHash(InKey.ClassName));
			return HashCombineFast(Hash, GetTypeHash(InKey.Version));
		}

		// Returns invalid (default constructed) key
		static const FNodeClassRegistryKey& GetInvalid();

		// Returns whether or not instance is valid or not
		bool IsValid() const;

		// Resets the key back to an invalid default state
		void Reset();

		// Returns string representation of key
		FString ToString() const;

		// Convenience function to convert to a string representation of the given key with a scope header (primarily for tracing).
		FString ToString(const FString& InScopeHeader) const;

		// Parses string representation of key into registry key.  For debug and deserialization use only.
		// Returns true if parsed successfully.
		static bool Parse(const FString& InKeyString, FNodeClassRegistryKey& OutKey);
	};
	using FNodeRegistryKey = FNodeClassRegistryKey;

	struct METASOUNDFRONTEND_API FGraphClassRegistryKey
	{
		FNodeClassRegistryKey NodeKey;
		FTopLevelAssetPath AssetPath;

		FString ToString() const;

		// Convenience function to convert to a string representation of the given key with a scope header (primarily for tracing).
		FString ToString(const FString& InScopeHeader) const;

		bool IsValid() const;

		FORCEINLINE friend bool operator==(const FGraphClassRegistryKey& InLHS, const FGraphClassRegistryKey& InRHS)
		{
			return (InLHS.NodeKey == InRHS.NodeKey) && (InLHS.AssetPath == InRHS.AssetPath);
		}

		friend FORCEINLINE uint32 GetTypeHash(const FGraphClassRegistryKey& InKey)
		{
			const int32 Hash = HashCombineFast(GetTypeHash(InKey.NodeKey), GetTypeHash(InKey.AssetPath));
			return Hash;
		}
	};
	using FGraphRegistryKey = FGraphClassRegistryKey;
} // namespace Metasound::Frontend
