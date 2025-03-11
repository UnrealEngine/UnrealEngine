// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MetasoundFrontendDocument.h"
#include "MetasoundNodeInterface.h"
#include "Misc/CoreDefines.h"
#include "UObject/NoExportTypes.h"
#include "UObject/TopLevelAssetPath.h"


struct FMetaSoundAssetKey;

namespace Metasound::Frontend
{
	// Forward Declarations
	using FAssetKey = FMetaSoundAssetKey;

	/** FNodeClassInfo contains a minimal set of information needed to find and query node classes. */
	struct METASOUNDFRONTEND_API FNodeClassInfo
	{
		// ClassName of the given class
		FMetasoundFrontendClassName ClassName;

		// The type of this node class
		EMetasoundFrontendClassType Type = EMetasoundFrontendClassType::Invalid;

		UE_DEPRECATED(5.6, "Data now characterized in asset class data")
		FGuid AssetClassID;

		UE_DEPRECATED(5.6, "Data now characterized in asset class data")
		FTopLevelAssetPath AssetPath;

		// Version of the registered class
		FMetasoundFrontendVersionNumber Version;

#if WITH_EDITORONLY_DATA
		UE_DEPRECATED(5.6, "Data now characterized in asset class data ('Inputs')")
		TSet<FName> InputTypes;

		UE_DEPRECATED(5.6, "Type data no longer required by class info ('Outputs')")
		TSet<FName> OutputTypes;

		UE_DEPRECATED(5.6, "Preset data no longer required by class info")
		bool bIsPreset;
#endif // WITH_EDITORONLY_DATA

		FNodeClassInfo();

		// Constructor used to generate NodeClassInfo from a class' Metadata.
		// (Does not cache AssetPath and thus may not support loading asset
		// should the class originate from one).
		FNodeClassInfo(const FMetasoundFrontendClassMetadata& InMetadata);

		// Constructor used to generate NodeClassInfo from a graph class
		FNodeClassInfo(const FMetasoundFrontendGraphClass& InClass);

		UE_DEPRECATED(5.6, "Asset data no longer contained on NodeClassInfo, see AssetClass Info")
		FNodeClassInfo(const FMetasoundFrontendGraphClass& InClass, const FTopLevelAssetPath& InAssetPath);

		FNodeClassInfo(const FNodeClassInfo& Other);
		FNodeClassInfo(FNodeClassInfo&& Other);

		FNodeClassInfo& operator=(const FNodeClassInfo& Other);
		FNodeClassInfo& operator=(FNodeClassInfo&& Other);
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
