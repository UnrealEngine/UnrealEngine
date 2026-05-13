// Copyright Epic Games, Inc. All Rights Reserved.

#include "UsdPregenWrappers/StorageInterfaceAdapter.h"

#include "UsdPregenWrappers/ExtAssetDefinition.h"
#include "UsdPregenWrappers/Manifest.h"
#include "UsdPregenWrappers/ManifestTypes.h"
#include "UsdPregenWrappers/Target.h"

#include "USDMemory.h"

#if USE_USD_SDK
#include "UsdPregen/extAssetDefinition.h"
#include "UsdPregen/manifest.h"
#include "UsdPregen/manifestTypes.h"
#include "UsdPregen/storageInterface.h"
#endif	  // #if USE_USD_SDK

namespace UE::UsdPregen
{
#if USE_USD_SDK
	FStorageInterfaceAdapter::FStorageInterfaceAdapter(
		const TSharedRef<IStorageInterface, ESPMode::ThreadSafe>& InStorageInterface
	)
		: StorageInterface(InStorageInterface)
	{
	}

	FStorageInterfaceAdapter::~FStorageInterfaceAdapter() = default;

	PREGEN_NS::ManifestLoadResult FStorageInterfaceAdapter::LoadManifestPayload(
		const PREGEN_NS::TargetUid& TargetUid
	)
	{
		return StorageInterface->LoadManifestPayload(FTargetUid{ TargetUid });
	}

	PREGEN_NS::ManifestSaveResult FStorageInterfaceAdapter::StoreManifestPayload(
		const PREGEN_NS::TargetUid& TargetUid,
		const PREGEN_NS::ManifestPayload& Payload
	)
	{
		return StorageInterface->StoreManifestPayload(
			FTargetUid{ TargetUid },
			FManifestPayload{ Payload }
		);
	}

	PREGEN_NS::ManifestSaveResult FStorageInterfaceAdapter::PersistManifestPayload(
		const PREGEN_NS::TargetUid& TargetUid
	)
	{
		return StorageInterface->PersistManifestPayload(FTargetUid{ TargetUid });
	}

	PREGEN_NS::ManifestPayload FStorageInterfaceAdapter::SerializeManifest(
		const PREGEN_NS::Manifest& Manifest
	)
	{
		return StorageInterface->SerializeManifest(FManifest{ Manifest });
	}

	PREGEN_NS::Manifest FStorageInterfaceAdapter::DeserializeManifestPayload(
		const PREGEN_NS::ManifestPayload& Payload
	)
	{
		FManifest Result;
		{
			FScopedUnrealAllocs UnrealAllocs;
			Result = StorageInterface->DeserializeManifestPayload(FManifestPayload{ Payload });
		}

		{
			FScopedUsdAllocs UsdAllocs;
			return static_cast<PREGEN_NS::Manifest>(Result);
		}
	}

	std::string FStorageInterfaceAdapter::GetNameForUAsset(
		const PREGEN_NS::TargetUid& TargetUid,
		const std::vector<const PREGEN_NS::ExtAssetDefinition*>& Definitions,
		const std::string& AssetType
	)
	{
		FString Result;
		{
			FScopedUnrealAllocs UnrealAllocs;

			TArray<FExtAssetDefinition> WrappedDefinitions;
			WrappedDefinitions.Reserve(static_cast<int32>(Definitions.size()));

			for (const PREGEN_NS::ExtAssetDefinition* Definition : Definitions)
			{
				WrappedDefinitions.Add(FExtAssetDefinition{ Definition });
			}

			Result = StorageInterface->GetNameForUAsset(
				FTargetUid{ TargetUid },
				WrappedDefinitions,
				UTF8_TO_TCHAR(AssetType.c_str())
			);
		}

		{
			FScopedUsdAllocs UsdAllocs;
			return TCHAR_TO_UTF8(*Result);
		}
	}

	std::string FStorageInterfaceAdapter::GetPackageSubPathForUAsset(
		const PREGEN_NS::TargetUid& TargetUid,
		const std::vector<const PREGEN_NS::ExtAssetDefinition*>& Definitions,
		const std::string& AssetType
	)
	{
		FString Result;
		{
			FScopedUnrealAllocs UnrealAllocs;

			TArray<FExtAssetDefinition> WrappedDefinitions;
			WrappedDefinitions.Reserve(static_cast<int32>(Definitions.size()));

			for (const PREGEN_NS::ExtAssetDefinition* Definition : Definitions)
			{
				WrappedDefinitions.Add(FExtAssetDefinition{ Definition });
			}

			Result = StorageInterface->GetPackageSubPathForUAsset(
				FTargetUid{ TargetUid },
				WrappedDefinitions,
				UTF8_TO_TCHAR(AssetType.c_str())
			);
		}

		{
			FScopedUsdAllocs UsdAllocs;
			return TCHAR_TO_UTF8(*Result);
		}
	}

	std::string FStorageInterfaceAdapter::GetPathForManifest(
		const PREGEN_NS::TargetUid& TargetUid
	)
	{
		FString Result;
		{
			FScopedUnrealAllocs UnrealAllocs;
			Result = StorageInterface->GetPathForManifest(FTargetUid{ TargetUid });
		}

		{
			FScopedUsdAllocs UsdAllocs;
			return TCHAR_TO_UTF8(*Result);
		}
	}

	PREGEN_NS::StorageInterfaceRefPtr MakeStorageInterfaceAdapter(
		const TSharedRef<IStorageInterface, ESPMode::ThreadSafe>& InStorageInterface
	)
	{
		FScopedUsdAllocs UsdAllocs;
		return PREGEN_NS::StorageInterfaceRefPtr{ new FStorageInterfaceAdapter{ InStorageInterface } };
	}
#endif	  // #if USE_USD_SDK
}	 // namespace UE::UsdPregen
