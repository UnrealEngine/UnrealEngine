// Copyright Epic Games, Inc. All Rights Reserved.

#include "UsdPregenWrappers/StoragePluginRegistry.h"

#include "UsdPregenWrappers/IStorageInterface.h"
#include "UsdPregenWrappers/StorageInterfaceAdapter.h"

#include "USDMemory.h"

#if USE_USD_SDK
#include "UsdPregen/storageInterface.h"
#include "UsdPregen/storagePluginRegistry.h"
#endif	  // #if USE_USD_SDK

namespace UE::UsdPregen
{
#if USE_USD_SDK
	FStoragePluginRegistry::FStoragePluginRegistry(PREGEN_NS::StoragePluginRegistry* InRegistry)
		: PregenRegistry(InRegistry)
	{
	}

	FStoragePluginRegistry::operator PREGEN_NS::StoragePluginRegistry* ()
	{
		return PregenRegistry;
	}

	FStoragePluginRegistry::operator const PREGEN_NS::StoragePluginRegistry* () const
	{
		return PregenRegistry;
	}
#endif	  // #if USE_USD_SDK

	// static
	FStoragePluginRegistry FStoragePluginRegistry::GetInstance()
	{
#if USE_USD_SDK
		FScopedUsdAllocs UsdAllocs;
		return FStoragePluginRegistry{ &PREGEN_NS::StoragePluginRegistry::GetInstance() };
#else
		return FStoragePluginRegistry{};
#endif	  // #if USE_USD_SDK
	}

	bool FStoragePluginRegistry::RegisterFactory(
		const FString& Name,
		FCreateStorageInterfaceFunction Factory
	)
	{
#if USE_USD_SDK
		if (!PregenRegistry)
		{
			return false;
		}

		FScopedUsdAllocs UsdAllocs;

		TSharedRef<FCreateStorageInterfaceFunction, ESPMode::ThreadSafe> SharedFactory =
			MakeShared<FCreateStorageInterfaceFunction, ESPMode::ThreadSafe>(MoveTemp(Factory));

		return PregenRegistry->RegisterFactory(
			TCHAR_TO_UTF8(*Name),
			[SharedFactory]() -> PREGEN_NS::StorageInterface*
			{
				const TSharedRef<IStorageInterface, ESPMode::ThreadSafe> StorageInterface = (*SharedFactory)();
				FScopedUsdAllocs UsdAllocs;
				return new FStorageInterfaceAdapter{ StorageInterface };
			}
		);
#else
		return false;
#endif	  // #if USE_USD_SDK
	}

	FStorageInterface FStoragePluginRegistry::Create(const FString& Name) const
	{
#if USE_USD_SDK
		if (!PregenRegistry)
		{
			return FStorageInterface{};
		}

		FScopedUsdAllocs UsdAllocs;
		return FStorageInterface{ PregenRegistry->Create(TCHAR_TO_UTF8(*Name)) };
#else
		return FStorageInterface{};
#endif	  // #if USE_USD_SDK
	}
}	 // namespace UE::UsdPregen